// SPDX-License-Identifier: GPL-3.0-or-later
#include "signin.h"

#include "log.h"
#include "problemname.h"
#include "sessionstore.h"
#include "settings.h"
#include "wallet.h"

#include <utility>

namespace vtoken {

using Phase = LoginState::Phase;

SignIn::SignIn(Settings &settings, WebSign &webSign, Wallet &wallet, SessionStore &store, const CoreOptions &options)
    : m_settings(settings)
    , m_webSign(webSign)
    , m_wallet(wallet)
    , m_store(store)
    , m_options(options)
{
    m_nextQuestion.setSingleShot(true);
    connect(&m_nextQuestion, &QTimer::timeout, this,
            [this] { m_state.phase == Phase::SignedIn ? askAgain() : resume(); });
}

void SignIn::start()
{
    if (m_state.phase == Phase::SignedIn)
        return;
    m_isWanted = true;
    if (!m_attempt) {
        qCInfo(lcCore, "Sign-in started");
        begin();
    }
    if (m_state.phase == Phase::Idle || m_state.phase == Phase::Failed) {
        // The password store has not answered yet. The user may have to unlock
        // it first, but it must not keep anybody from signing in.
        setPhase(Phase::Connecting);
        QTimer::singleShot(m_options.storeUnlock, m_attempt.get(), [this] { connectToServer(); });
    }
}

void SignIn::resume()
{
    if (m_attempt || m_state.phase == Phase::SignedIn || (!m_webSign.hasAccessToken() && m_store.isEmpty()))
        return;
    m_isWanted = false;
    begin();
}

void SignIn::begin()
{
    m_attempt = std::make_unique<QObject>();
    if (m_webSign.hasAccessToken() || m_store.isEmpty())
        return connectToServer();
    m_store.load(m_attempt.get(), [this](const Secret &session) {
        m_webSign.setSession(session);
        connectToServer();
    });
}

void SignIn::connectToServer()
{
    m_isResuming = m_webSign.hasAccessToken();
    if (!m_isResuming && !m_isWanted)
        return m_attempt.reset(); // the store has nothing for us
    m_attempt = std::make_unique<QObject>(); // from now on nobody waits for the store
    setPhase(Phase::Connecting);
    if (m_isResuming) {
        qCInfo(lcCore, "Going on with the earlier session");
        Q_EMIT resuming();
    }
    m_webSign.loadConfiguration(m_attempt.get(), [this](const auto &reply) {
        if (!reply)
            return fail(reply);
        m_webSign.setConfiguration(reply.value);
        checkVersion();
    });
}

void SignIn::checkVersion()
{
    m_webSign.checkVersion(m_attempt.get(), [this](const auto &reply) {
        // This is for the user to know. If we are too old, or if the server is
        // in trouble, the next calls will fail, so it does not matter here.
        if (reply)
            m_state.update = reply.value;
        if (m_isResuming) // nobody knows how soon that session is over
            m_webSign.refresh(m_attempt.get(), [this](bool) { loadCertificates(); });
        else
            invite(m_settings.clientId());
    });
}

void SignIn::invite(const QString &clientId)
{
    m_webSign.invite(clientId, m_attempt.get(), [this, clientId](const auto &reply) {
        if (reply)
            return waitForApproval(reply.value);
        if (clientId.isEmpty() || reply.status == 0 || reply.problem == Problem::UpdateRequired)
            return fail(reply);
        // An account that no longer exists would otherwise lock the user out,
        // and who knows which error that is.
        qCWarning(lcCore, "No sign-in with the remembered account, trying without it");
        invite({});
    });
}

void SignIn::waitForApproval(const WebSign::Invitation &invitation)
{
    qCInfo(lcCore, "Waiting %lld seconds for approval in the browser", qlonglong(invitation.lifetime.count()));
    QTimer::singleShot(invitation.lifetime, m_attempt.get(), [this] {
        qCInfo(lcCore, "Nobody approved the sign-in in time");
        fail(Problem::SignInFailed);
    });
    m_pollInterval = invitation.pollInterval.value_or(m_options.pollInterval);
    pollLater();

    LoginState state;
    state.phase = Phase::WaitingForApproval;
    state.userCode = invitation.userCode;
    state.approvalUrl = invitation.page;
    state.expiresAt = QDateTime::currentDateTimeUtc().addSecs(invitation.lifetime.count());
    setState(state);
    Q_EMIT approvalPageReady(invitation.page);
}

void SignIn::pollLater()
{
    QTimer::singleShot(m_pollInterval, m_attempt.get(), [this] { poll(); });
}

void SignIn::poll()
{
    m_webSign.poll(m_attempt.get(), [this](const auto &reply) {
        if (reply && reply.value.state == WebSign::Decision::Approved)
            return finish(reply.value);
        // The network may come back while the user is still busy approving.
        if (!reply && reply.problem != Problem::NoConnection)
            return fail(reply);
        if (reply.value.state == WebSign::Decision::SlowDown)
            m_pollInterval += m_options.pollInterval;
        pollLater();
    });
}

void SignIn::finish(const WebSign::Decision &decision)
{
    qCInfo(lcCore, "The sign-in was approved");
    // Without the timer that would end the wait for the approval.
    m_attempt = std::make_unique<QObject>();
    setPhase(Phase::LoadingCertificates);
    if (!decision.clientId.isEmpty())
        m_settings.setClientId(decision.clientId);

    // The access token may be for another server.
    m_webSign.loadConfiguration(m_attempt.get(), [this](const auto &reply) {
        if (!reply)
            return fail(reply);
        m_webSign.setConfiguration(reply.value);
        loadCertificates();
    });
}

void SignIn::loadCertificates()
{
    setPhase(Phase::LoadingCertificates);
    m_webSign.loadCertificates(m_attempt.get(), [this](const auto &reply) {
        if (!reply)
            return fail(reply);
        m_wallet.replace(reply.value, [this] {
            if (m_wallet.token().isEmpty())
                return fail(Problem::NoCertificate);
            qCInfo(lcCore, "Signed in");
            m_attempt.reset();
            m_isResuming = false;
            setPhase(Phase::SignedIn);
            m_nextQuestion.start(m_options.sessionCheck);
            Q_EMIT succeeded();
        });
    });
}

/// Renews the session before it is over. If that is not possible, we would otherwise
/// find out that it is over only when a program needs a signature.
void SignIn::askAgain()
{
    m_attempt = std::make_unique<QObject>();
    m_webSign.refresh(m_attempt.get(), [this](bool isAnswered) { askWhetherAccepted(isAnswered); });
}

void SignIn::askWhetherAccepted(bool isRefreshed)
{
    m_webSign.loadCertificates(m_attempt.get(), [this, isRefreshed](const auto &reply) {
        m_attempt.reset();
        if (reply.isUnauthorized()) {
            qCInfo(lcCore, "webSIGN does not accept the session any more");
            Q_EMIT refused();
            return;
        }
        const bool isDone = isRefreshed && !mayPass(reply.status);
        m_nextQuestion.start(isDone ? m_options.sessionCheck : m_options.sessionRetry);
    });
}

void SignIn::cancel()
{
    if (m_state.phase == Phase::SignedIn || m_state.phase == Phase::Idle)
        return;
    qCInfo(lcCore, "Sign-in cancelled");
    if (m_attempt && !m_isResuming)
        m_webSign.dropTokens(); // which the user has just approved, but does not want any more
    end();
}

void SignIn::end()
{
    stop();
    if (m_state.phase != Phase::Idle)
        setPhase(Phase::Idle);
    stopResuming();
}

void SignIn::requireUpdate()
{
    m_state.update.need = UpdateNotice::Need::Required;
    Q_EMIT changed();
}

template<typename T>
void SignIn::fail(const Reply<T> &reply)
{
    fail(reply.problem, reply.explanation, reply.status);
}

void SignIn::fail(Problem problem, const QString &explanation, int status)
{
    qCWarning(lcCore, "Sign-in failed: %s", problemName(problem));
    stop();
    if (problem == Problem::UpdateRequired)
        m_state.update.need = UpdateNotice::Need::Required;

    // It takes a session to get the certificates. If webSIGN does not refuse it,
    // it may still be good, but nobody who wants to sign in must depend on that.
    const bool isRefused = isUnauthorized(status) || problem == Problem::NoCertificate;
    if (m_state.phase == Phase::LoadingCertificates && (isRefused || m_isWanted) && problem != Problem::NoConnection)
        m_webSign.dropTokens();

    if (!m_isWanted) {
        if (m_webSign.hasAccessToken())
            m_nextQuestion.start(mayPass(status) ? m_options.sessionRetry : m_options.sessionCheck);
        setPhase(Phase::Idle);
    } else if (m_isResuming && !m_webSign.hasAccessToken()) {
        stopResuming();
        connectToServer(); // this time with the browser
    } else {
        setPhase(Phase::Failed, problem, explanation);
    }
    stopResuming();
}

void SignIn::stop()
{
    if (m_state.phase == Phase::LoadingCertificates)
        m_wallet.cancelReplace();
    m_attempt.reset();
    m_nextQuestion.stop();
}

/// Not before the phase says so, because somebody may now ask the user to sign in.
void SignIn::stopResuming()
{
    if (std::exchange(m_isResuming, false))
        Q_EMIT notResumed();
}

void SignIn::setPhase(Phase phase, Problem problem, const QString &explanation)
{
    LoginState state;
    state.phase = phase;
    state.problem = problem;
    state.explanation = explanation;
    setState(state);
}

/// Replaces everything except the update notice.
void SignIn::setState(LoginState state)
{
    state.update = m_state.update;
    m_state = std::move(state);
    Q_EMIT changed();
}

} // namespace vtoken
