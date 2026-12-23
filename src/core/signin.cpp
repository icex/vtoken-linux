// SPDX-License-Identifier: GPL-3.0-or-later
#include "signin.h"

#include "log.h"
#include "problemname.h"
#include "settings.h"
#include "wallet.h"

#include <QTimer>

#include <utility>

namespace vtoken {

using Phase = LoginState::Phase;

SignIn::SignIn(Settings &settings, WebSign &webSign, Wallet &wallet, const CoreOptions &options)
    : m_settings(settings)
    , m_webSign(webSign)
    , m_wallet(wallet)
    , m_options(options)
{
}

void SignIn::start()
{
    if (m_attempt || m_state.phase == Phase::SignedIn)
        return;
    qCInfo(lcCore, "Sign-in started");
    m_attempt = std::make_unique<QObject>();
    setPhase(Phase::Connecting);
    m_webSign.loadConfiguration(m_settings.rootUrl(), m_attempt.get(), [this](const auto &reply) {
        if (!reply)
            return fail(reply.problem, reply.explanation);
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
        invite(m_settings.clientId());
    });
}

void SignIn::invite(const QString &clientId)
{
    m_webSign.invite(clientId, m_attempt.get(), [this, clientId](const auto &reply) {
        if (reply)
            return waitForApproval(reply.value);
        if (clientId.isEmpty() || reply.status == 0 || reply.problem == Problem::UpdateRequired)
            return fail(reply.problem, reply.explanation);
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
            return fail(reply.problem, reply.explanation);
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

    const QUrl root = decision.root.isEmpty() ? m_settings.rootUrl() : decision.root;
    m_webSign.loadConfiguration(root, m_attempt.get(), [this](const auto &reply) {
        if (!reply)
            return fail(reply.problem, reply.explanation);
        m_webSign.setConfiguration(reply.value);
        loadCertificates();
    });
}

void SignIn::loadCertificates()
{
    m_webSign.loadCertificates(m_attempt.get(), [this](const auto &reply) {
        if (!reply)
            return fail(reply.problem, reply.explanation);
        m_wallet.replace(reply.value, [this] {
            if (m_wallet.token().isEmpty())
                return fail(Problem::NoCertificate);
            qCInfo(lcCore, "Signed in");
            m_attempt.reset();
            setPhase(Phase::SignedIn);
            Q_EMIT succeeded();
        });
    });
}

void SignIn::cancel()
{
    if (m_state.phase == Phase::SignedIn || m_state.phase == Phase::Idle)
        return;
    qCInfo(lcCore, "Sign-in cancelled");
    stop();
    setPhase(Phase::Idle);
}

void SignIn::end()
{
    if (m_state.phase == Phase::SignedIn)
        setPhase(Phase::Idle);
    else if (m_state.phase == Phase::LoadingCertificates)
        fail(Problem::SignInFailed);
}

void SignIn::requireUpdate()
{
    m_state.update.need = UpdateNotice::Need::Required;
    Q_EMIT changed();
}

void SignIn::fail(Problem problem, const QString &explanation)
{
    qCWarning(lcCore, "Sign-in failed: %s", problemName(problem));
    stop();
    if (problem == Problem::UpdateRequired)
        m_state.update.need = UpdateNotice::Need::Required;
    setPhase(Phase::Failed, problem, explanation);
}

void SignIn::stop()
{
    if (m_state.phase == Phase::LoadingCertificates)
        m_wallet.cancelReplace();
    m_attempt.reset();
    m_webSign.dropAccessToken();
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
