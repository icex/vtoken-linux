// SPDX-License-Identifier: GPL-3.0-or-later
#include "signingqueue.h"

#include "caller.h"
#include "displaytext.h"
#include "log.h"
#include "signdata.h"
#include "wallet.h"

#include <utility>

namespace vtoken {

namespace {

/// Besides the one that is served.
constexpr qsizetype maxWaiting = 8;

} // namespace

SigningQueue::SigningQueue(WebSign &webSign, const Wallet &wallet, const CoreOptions &options)
    : m_webSign(webSign)
    , m_wallet(wallet)
    , m_options(options)
    , m_rateLimit(options)
{
    m_signInPatience.setSingleShot(true);
    m_signInPatience.setInterval(options.signInWait);
    connect(&m_signInPatience, &QTimer::timeout, this, [this] {
        answerAll(VTK_ERR_LOGIN_REQUIRED, "nobody has signed in");
        Q_EMIT waitingForSignInChanged();
    });
}

SigningQueue::~SigningQueue()
{
    answerAll(VTK_ERR_CANCELLED, "vTOKEN exits");
}

bool SigningQueue::asksTooOften(const Caller &caller)
{
    // Whether the user refuses or the program hangs up: webSIGN may have sent a code by
    // SMS, and a window has come to the front.
    const int excess = m_rateLimit.excess(caller.program());
    if (excess == 1) // and not each time, or the log would soon have nothing else
        qCWarning(lcCore, "%s, process %d: asks too often, so its requests are refused for up to a minute",
                  qUtf8Printable(caller.requester().name), int(caller.pid()));
    return excess > 0;
}

void SigningQueue::add(Caller *caller, const wire::SignRequest &content)
{
    const Request request = {.number = ++m_lastNumber,
                             .caller = caller,
                             .content = content,
                             .requester = caller->requester(),
                             .program = caller->program(),
                             .arrivedAt = QDateTime::currentDateTimeUtc()};
    qCInfo(lcCore,
           "Request %llu by %s, process %d: certificate %s, mechanism %u, hash %u, MGF hash %u, salt %u, %lld bytes",
           request.number, qUtf8Printable(request.requester.name), int(caller->pid()),
           content.keyId.first(4).toHex().constData(), content.mechanism, content.hash, content.mgfHash,
           content.saltLength, qlonglong(content.data.size()));

    if (m_wallet.token().isEmpty())
        return answer(request, VTK_ERR_NO_TOKEN, "there are no certificates");
    const Token::Entry *key = m_wallet.token().findKey(content.keyId);
    if (!key)
        return answer(request, VTK_ERR_UNKNOWN_KEY, "there is no such certificate");
    if (!isSignable(content, key->certificate))
        return answer(request, VTK_ERR_BAD_DATA, "this cannot be signed");
    if (!m_refused.value(request.program).hasExpired())
        return answer(request, VTK_ERR_CANCELLED, "the user has just refused this program");
    if (m_requests.size() > maxWaiting)
        return answer(request, VTK_ERR_BUSY, "too many are waiting");

    connect(caller, &Caller::hungUp, this, [this, caller] { drop(caller); });
    if (m_session == Session::None)
        return waitForSignIn(request);
    m_requests.append(request);
    serveNext();
    Q_EMIT promptChanged(); // at least the number of those waiting
}

std::optional<CodePrompt> SigningQueue::prompt() const
{
    if (!m_job)
        return {};
    CodePrompt prompt = m_job->prompt();
    prompt.waiting = int(m_requests.size()) - (isServing() ? 1 : 0);
    return prompt;
}

Requester SigningQueue::waitingForSignIn() const
{
    return m_session != Session::None || m_requests.isEmpty() ? Requester() : m_requests.first().requester;
}

// --- the popup --------------------------------------------------------------

void SigningQueue::submitCode(quint64 promptId, const QString &code)
{
    if (isCurrent(promptId))
        m_job->submitCode(code);
}

void SigningQueue::resendCode(quint64 promptId)
{
    if (isCurrent(promptId))
        m_job->resendCode();
}

void SigningQueue::cancelPrompt(quint64 promptId)
{
    if (!isCurrent(promptId))
        return;
    const bool wasServing = isServing();
    m_job.reset();
    if (wasServing)
        refuseProgram(m_requests.first());
    Q_EMIT promptChanged();
    serveNext();
}

/// Refuses all that the program of this request waits for. A browser is refused
/// for the next few seconds as well, because it tries again by itself, and that
/// would bring the popup straight back. Other programs ask again only when the
/// user tells them to.
void SigningQueue::refuseProgram(const Request &request)
{
    const QString program = request.program;
    m_refused.removeIf([](const auto &entry) { return entry.value().hasExpired(); });
    if (request.requester.isBrowser)
        m_refused.insert(program, QDeadlineTimer(m_options.refusalEcho));
    answerIf([&program](const Request &other) { return other.program == program; }, VTK_ERR_CANCELLED,
             "refused by the user");
}

// --- one after the other ----------------------------------------------------

void SigningQueue::serveNext()
{
    while (m_session == Session::Open && !isServing() && !m_requests.isEmpty()) {
        // It was there when the request came, but that may have been before
        // the sign-in.
        const Request request = m_requests.first();
        if (const Token::Entry *key = m_wallet.token().findKey(request.content.keyId)) {
            startJob(request, *key);
        } else {
            m_requests.removeFirst();
            answer(request, VTK_ERR_UNKNOWN_KEY, "there is no such certificate any more");
        }
    }
}

void SigningQueue::startJob(const Request &request, const Token::Entry &key)
{
    CodePrompt prompt;
    prompt.id = ++m_lastPromptId;
    prompt.requester = request.requester.name;
    prompt.requesterIsFileName = request.requester.isFileName;
    prompt.requesterIcon = request.requester.icon;
    prompt.requesterIsBrowser = request.requester.isBrowser;
    prompt.requesterStandsStill = request.requester.isFirefoxFamily;
    if (request.requester.isSigningPage)
        prompt.document = displayText(request.content.document);
    prompt.certificate = key.label;
    prompt.startedAt = request.arrivedAt;

    qCInfo(lcCore, "Request %llu: it is its turn", request.number);
    m_job = std::make_unique<SignatureJob>(prompt, request.content, m_wallet.token(), m_webSign, m_usedCode, m_options);
    connect(m_job.get(), &SignatureJob::promptChanged, this, [this] {
        if (m_job->prompt().phase == CodePrompt::Phase::EnterCode) {
            m_sessionWorked = true;
            m_lastSessionFailed = false;
        }
        Q_EMIT promptChanged();
    });
    connect(m_job.get(), &SignatureJob::succeeded, this, &SigningQueue::deliver);
    connect(m_job.get(), &SignatureJob::failed, this, &SigningQueue::giveUp);
    connect(m_job.get(), &SignatureJob::unauthorized, this, &SigningQueue::unauthorized);
    m_job->start();
    Q_EMIT promptChanged();
}

void SigningQueue::deliver(const QByteArray &signature)
{
    const std::unique_ptr<SignatureJob> job = std::move(m_job);
    const Request request = m_requests.takeFirst();
    m_rateLimit.reset(request.program);
    answer(request, VTK_OK, "signed", wire::Writer().blob(signature).payload());
    Q_EMIT delivered(job->prompt().requester, job->prompt().document);
    Q_EMIT promptChanged();
    serveNext();
}

void SigningQueue::giveUp()
{
    if (m_job->prompt().problem == Problem::UpdateRequired)
        Q_EMIT updateRequired();
    answer(m_requests.takeFirst(), VTK_ERR_FAILED, "not signed");
    serveNext();
}

/// The program has hung up.
void SigningQueue::drop(Caller *caller)
{
    const bool isServed = isServing() && m_requests.first().caller == caller;
    m_requests.removeIf([caller](const Request &request) {
        if (request.caller != caller)
            return false;
        qCInfo(lcCore, "Request %llu: the program has hung up", request.number);
        return true;
    });
    if (isServed)
        m_job.reset();
    Q_EMIT promptChanged();
    Q_EMIT waitingForSignInChanged();
    serveNext();
}

// --- sessions ---------------------------------------------------------------

void SigningQueue::awaitSession()
{
    // Those who have been told to sign in are not told again if this fails.
    if (m_requests.isEmpty())
        m_session = Session::Awaited;
}

void SigningQueue::beginSession()
{
    m_session = Session::Open;
    m_sessionWorked = false;
    m_rateLimit.resetAll(); // Firefox has probably tried ten times before the user was done
    m_signInPatience.stop();
    Q_EMIT waitingForSignInChanged();
    serveNext();
}

void SigningQueue::endSession()
{
    if (std::exchange(m_session, Session::None) == Session::None)
        return;
    if (isServing()) {
        // Firefox does not wait but asks anew, so it is not known as interrupted.
        const bool isSecondFailure = !m_sessionWorked && m_lastSessionFailed;
        m_lastSessionFailed = !m_sessionWorked;
        if (m_requests.first().wasInterrupted || isSecondFailure) {
            // There has been a new session, and that did not help.
            m_job->fail(Problem::ServerError);
        } else {
            m_requests.first().wasInterrupted = true;
            m_job.reset();
            Q_EMIT promptChanged();
        }
    }
    const QList<Request> interrupted = std::exchange(m_requests, {});
    for (const Request &request : interrupted)
        waitForSignIn(request);
}

void SigningQueue::waitForSignIn(const Request &request)
{
    if (request.requester.isFirefoxFamily) {
        // While it waits it cannot show the page on which the user signs in.
        answer(request, VTK_ERR_LOGIN_REQUIRED, "the user has to sign in first");
        Q_EMIT signInNeeded(request.requester.name, true, request.requester.isFileName);
        return;
    }
    qCInfo(lcCore, "Request %llu: waits for a sign-in", request.number);
    m_requests.append(request);
    m_signInPatience.start();
    Q_EMIT waitingForSignInChanged();
    Q_EMIT signInNeeded(request.requester.name, false, request.requester.isFileName);
}

void SigningQueue::refuseSignIn()
{
    if (m_session != Session::None)
        return;
    while (!m_requests.isEmpty())
        refuseProgram(m_requests.first());
    Q_EMIT waitingForSignInChanged();
}

void SigningQueue::clear()
{
    m_session = Session::None;
    m_job.reset();
    m_usedCode = {};
    answerAll(VTK_ERR_NO_TOKEN, "the user has signed out");
    Q_EMIT promptChanged();
    Q_EMIT waitingForSignInChanged();
}

// --- answers ----------------------------------------------------------------

void SigningQueue::answer(const Request &request, vtk_status status, const char *reason, const QByteArray &payload)
{
    qCInfo(lcCore, "Request %llu: %s", request.number, reason);
    request.caller->answer(status, payload);
}

template<typename Condition>
void SigningQueue::answerIf(Condition condition, vtk_status status, const char *reason)
{
    m_requests.removeIf([&](const Request &request) {
        if (!condition(request))
            return false;
        answer(request, status, reason);
        return true;
    });
}

void SigningQueue::answerAll(vtk_status status, const char *reason)
{
    answerIf([](const Request &) { return true; }, status, reason);
}

} // namespace vtoken
