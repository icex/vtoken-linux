// SPDX-License-Identifier: GPL-3.0-or-later
#include "signaturejob.h"

#include "log.h"
#include "problemname.h"
#include "signdata.h"

#include <algorithm>

namespace vtoken {

using Method = CodePrompt::Method;
using Phase = CodePrompt::Phase;

namespace {

constexpr int maxTries = 3;
constexpr qsizetype minCodeLength = 4;

/// Authenticators show codes with a space in the middle, and people copy that.
Secret codeFrom(const QString &typed)
{
    QByteArray code;
    code.reserve(typed.size()); // growing would leave pieces of it behind
    for (const QChar c : typed) {
        if (!c.isSpace())
            code += c.toLatin1();
    }
    return Secret(code);
}

bool looksLikeCode(const QByteArray &code)
{
    return code.size() >= minCodeLength && std::ranges::all_of(code, [](char c) { return c >= '0' && c <= '9'; });
}

/// Without one-time passwords the code may well be the same every time.
bool isOneTime(Method method)
{
    return method == Method::Authenticator || method == Method::Email || method == Method::Sms;
}

/// Finds out what webSIGN has sent instead of the signature that was asked for.
/// This should not happen. If it does, the log is all there is to understand it.
Problem mismatchIn(const QByteArray &signature, const wire::SignRequest &request, const Token &token)
{
    for (const Token::Entry &entry : token.entries()) {
        if (entry.kind != VTK_CERT_USER || !madeByKeyOf(entry.certificate, signature, request))
            continue;
        const bool isRightKey = entry.certificate.id == request.keyId;
        qCWarning(lcCore, "Certificate %s was asked for, and the signature was made with that of %s%s",
                  request.keyId.first(4).toHex().constData(), entry.certificate.shortId().constData(),
                  isRightKey ? ", but over something else or with another salt length" : "");
        return isRightKey ? Problem::ServerError : Problem::CertificateMismatch;
    }
    const Token::Entry *key = token.findKey(request.keyId);
    if (key && signature.size() == key->certificate.modulus.size())
        qCWarning(lcCore, "The signature was made with the key of none of the certificates");
    else
        qCWarning(lcCore, "This is no signature but %lld bytes: %s", qlonglong(signature.size()),
                  qUtf8Printable(loggable(signature)));
    return Problem::ServerError;
}

} // namespace

SignatureJob::SignatureJob(const CodePrompt &prompt, const wire::SignRequest &request, const Token &token,
                           WebSign &webSign, Secret &usedCode, const CoreOptions &options)
    : m_prompt(prompt)
    , m_request(request)
    , m_token(token)
    , m_webSign(webSign)
    , m_usedCode(usedCode)
    , m_options(options)
{
    m_prompt.attemptsLeft = maxTries;
    m_patience.setSingleShot(true);
    connect(&m_patience, &QTimer::timeout, this, [this] { fail(Problem::TimedOut); });
}

void SignatureJob::start()
{
    openSession();
}

void SignatureJob::openSession()
{
    m_session = std::make_unique<Session>();
    m_webSign.createSession(m_session.get(), [this](const auto &reply) {
        if (!isGood(reply))
            return;
        m_session->id = reply.value;
        upload();
    });
}

void SignatureJob::upload()
{
    m_webSign.upload(m_session->id, m_request, m_session.get(), [this](const auto &reply) {
        if (!isGood(reply))
            return;
        m_session->file = reply.value;
        sign();
    });
}

void SignatureJob::sign()
{
    m_webSign.sign(m_session->id, m_request, m_session.get(), [this](const auto &reply) {
        if (isGood(reply))
            askForCode();
    });
}

void SignatureJob::askForCode()
{
    m_webSign.signingParams(m_session->id, m_session.get(), [this](const auto &reply) {
        if (!isGood(reply))
            return;
        m_prompt.method = reply.value.method;
        m_prompt.destination = reply.value.phoneNumber;
        m_prompt.canResend = m_prompt.method == Method::Email || m_prompt.method == Method::Sms;
        restartClock();
        // There is a problem if the last code made this new session necessary.
        enterCode(m_prompt.problem, m_prompt.explanation);
    });
}

void SignatureJob::restartClock()
{
    m_codeDeadline.setRemainingTime(m_options.codeEntry);
    // An authenticator shows by itself how long its codes are good for.
    if (m_prompt.canResend)
        m_prompt.codeExpiresAt = QDateTime::currentDateTimeUtc().addMSecs(m_options.codeEntry.count());
}

void SignatureJob::enterCode(Problem problem, const QString &explanation)
{
    m_patience.start(int(m_codeDeadline.remainingTime()));
    setPhase(Phase::EnterCode, problem, explanation);
}

void SignatureJob::submitCode(const QString &typed)
{
    if (m_prompt.phase != Phase::EnterCode)
        return;
    Secret code = codeFrom(typed);
    if (!looksLikeCode(code.bytes()))
        return enterCode(Problem::WrongCode);
    if (m_options.refuseUsedCode && isOneTime(m_prompt.method) && code.bytes() == m_usedCode.bytes())
        return enterCode(Problem::CodeAlreadyUsed);

    m_code = std::move(code);
    m_patience.stop();
    m_webSign.authorize(m_session->id, m_code, m_session.get(), [this](const auto &reply) { judge(reply); });
    setPhase(Phase::Checking);
}

void SignatureJob::judge(const Reply<WebSign::Verdict> &reply)
{
    Secret code = std::move(m_code);
    const bool sessionWasFresh = std::exchange(m_session->isFresh, false);
    if (!reply)
        return judgeError(reply, sessionWasFresh);
    switch (reply.value) {
    case WebSign::Verdict::Accepted:
        m_usedCode = std::move(code);
        return download();
    case WebSign::Verdict::WrongCode:
        return refuseCode(Problem::WrongCode);
    case WebSign::Verdict::NoMoreTries:
        m_session.reset();
        return refuseCode(Problem::WrongCode);
    case WebSign::Verdict::NotChecked:
        return refuseCode(Problem::ServerError, reply.explanation);
    case WebSign::Verdict::Hopeless:
        return fail(Problem::ServerError, reply.explanation);
    }
}

/// webSIGN's web app expects "wrong code" in an ordinary answer, so an error is
/// probably about something else. If another try may help, the user gets it.
void SignatureJob::judgeError(const Reply<WebSign::Verdict> &reply, bool sessionWasFresh)
{
    if (isFinal(reply))
        return;
    switch (reply.status) {
    case 400: // the only one that could still be about the code
        m_session.reset();
        return refuseCode(Problem::WrongCode);
    case 403:
        return fail(reply.problem, reply.explanation);
    case 424: // a service behind webSIGN has failed
    case 429: // too much is going on
        return refuseCode(reply.problem, reply.explanation);
    default:
        // The session may be gone, or not allow a second try.
        if (reply.status / 100 != 4 && (reply.status == 0 || sessionWasFresh))
            return fail(reply.problem, reply.explanation);
        m_session.reset();
        refuseCode(reply.problem, reply.explanation);
    }
}

/// Lets the user try again, in a new session if there is none.
void SignatureJob::refuseCode(Problem problem, const QString &explanation)
{
    --m_prompt.attemptsLeft;
    qCInfo(lcCore, "%d tries left", m_prompt.attemptsLeft);
    if (m_prompt.attemptsLeft == 0)
        return fail(problem, explanation);
    if (m_session)
        return enterCode(problem, explanation);
    openSession();
    setPhase(Phase::Preparing, problem, explanation);
}

void SignatureJob::resendCode()
{
    if (m_prompt.phase != Phase::EnterCode || !m_prompt.canResend)
        return;
    m_webSign.resendCode(m_session->id, m_session.get(), [this](const auto &reply) {
        if (isFinal(reply))
            return;
        m_prompt.canResend = true;
        if (reply)
            restartClock();
        if (m_prompt.phase == Phase::EnterCode)
            enterCode(reply ? Problem::None : Problem::ResendFailed, reply.explanation);
        else
            Q_EMIT promptChanged(); // meanwhile a code is being checked
    });
    m_prompt.canResend = false;
    Q_EMIT promptChanged();
}

void SignatureJob::download()
{
    m_webSign.download(m_session->file, m_session.get(), [this](const auto &reply) {
        if (isGood(reply))
            check(reply);
    });
}

void SignatureJob::check(const Reply<QByteArray> &signature)
{
    const Token::Entry *entry = m_token.findKey(m_request.keyId);
    if (entry && verifies(signature.value, m_request, entry->certificate)) {
        Q_EMIT succeeded(signature.value);
        return;
    }
    fail(mismatchIn(signature.value, m_request, m_token), signature.explanation);
}

void SignatureJob::fail(Problem problem, const QString &explanation)
{
    qCWarning(lcCore, "The signature failed: %s", problemName(problem));
    m_session.reset();
    m_patience.stop();
    m_code = {};
    m_prompt.canResend = false;
    setPhase(Phase::Failed, problem, explanation);
    Q_EMIT failed();
}

void SignatureJob::setPhase(Phase phase, Problem problem, const QString &explanation)
{
    m_prompt.phase = phase;
    m_prompt.problem = problem;
    m_prompt.explanation = explanation;
    Q_EMIT promptChanged();
}

/// Whether webSIGN refuses to talk to us at all. Then this job has ended.
template<typename T>
bool SignatureJob::isFinal(const Reply<T> &reply)
{
    if (reply.isUnauthorized()) {
        m_session.reset();
        m_patience.stop();
        Q_EMIT unauthorized();
        return true;
    }
    if (reply.problem == Problem::UpdateRequired) {
        fail(reply.problem);
        return true;
    }
    return false;
}

/// For the steps that have to work: if this one did not, the job has ended.
template<typename T>
bool SignatureJob::isGood(const Reply<T> &reply)
{
    if (reply)
        return true;
    if (!isFinal(reply))
        fail(reply.problem, reply.explanation);
    return false;
}

} // namespace vtoken
