// SPDX-License-Identifier: GPL-3.0-or-later
#include "coreagent.h"

#include "keychainstore.h"
#include "log.h"
#include "paths.h"
#include "snaps.h"

namespace vtoken {

CoreAgent::CoreAgent(std::unique_ptr<SessionStore> store, const CoreOptions &options, QObject *parent)
    : Agent(parent)
    , m_options(options)
    , m_store(std::move(store))
    , m_webSign(m_settings, options)
    , m_wallet(options)
    , m_signIn(m_settings, m_webSign, m_wallet, *m_store, options)
    , m_socket(options)
    , m_queue(m_webSign, m_wallet, options)
    , m_visitors(options)
{
    serve(m_socket);
    connect(&m_webSign, &WebSign::sessionChanged, this, &CoreAgent::keepSession);
    connect(&m_signIn, &SignIn::resuming, &m_queue, &SigningQueue::awaitSession);
    connect(&m_signIn, &SignIn::notResumed, &m_queue, &SigningQueue::endSession);
    connect(&m_signIn, &SignIn::succeeded, &m_queue, &SigningQueue::beginSession);
    connect(&m_signIn, &SignIn::refused, this, &CoreAgent::endSession);
    connect(&m_queue, &SigningQueue::unauthorized, this, &CoreAgent::endSession);
    connect(&m_queue, &SigningQueue::updateRequired, &m_signIn, &SignIn::requireUpdate);

    connect(&m_signIn, &SignIn::changed, this, &Agent::loginChanged, Qt::QueuedConnection);
    connect(&m_signIn, &SignIn::approvalPageReady, this, &Agent::openUrlRequested, Qt::QueuedConnection);
    connect(&m_wallet, &Wallet::changed, this, &Agent::certificatesChanged, Qt::QueuedConnection);
    connect(&m_queue, &SigningQueue::promptChanged, this, &Agent::promptChanged, Qt::QueuedConnection);
    connect(&m_queue, &SigningQueue::waitingForSignInChanged, this, &Agent::loginChanged, Qt::QueuedConnection);
    connect(&m_queue, &SigningQueue::signInNeeded, this, &Agent::signInNeeded, Qt::QueuedConnection);
    connect(&m_queue, &SigningQueue::delivered, this, &Agent::signatureDelivered, Qt::QueuedConnection);
}

bool CoreAgent::start(QString *error)
{
    if (!m_socket.listen(paths::socketPath(), error))
        return false;
    if (snaps::areInUse())
        listenForSnaps();
    m_wallet.load();
    m_signIn.resume();
    return true;
}

void CoreAgent::serve(SocketServer &socket)
{
    connect(&socket, &SocketServer::requested, this, &CoreAgent::handle);
}

/// Before anybody has connected them, or the app would have to be told of it.
void CoreAgent::listenForSnaps()
{
    for (const snaps::Snap &snap : snaps::browsers) {
        auto socket = std::make_unique<SocketServer>(m_options, &snap);
        QString error;
        if (socket->listen(snaps::socketPath(snap), &error)) {
            serve(*socket);
            m_snapSockets.push_back(std::move(socket));
        } else {
            qCWarning(lcCore, "%s from Snap cannot use the certificates: %s", snap.browser, qUtf8Printable(error));
        }
    }
}

LoginState CoreAgent::login() const
{
    LoginState state = m_signIn.state();
    const Requester requester = m_queue.waitingForSignIn();
    state.requester = requester.name;
    state.requesterIsFileName = requester.isFileName;
    return state;
}

std::optional<CodePrompt> CoreAgent::prompt() const
{
    return m_queue.prompt();
}

QList<Certificate> CoreAgent::certificates() const
{
    QList<Certificate> certificates;
    for (const Token::Entry &entry : m_wallet.token().entries()) {
        const X509Certificate &x509 = entry.certificate;
        if (entry.kind == VTK_CERT_USER) {
            certificates.append({x509.id, x509.der, entry.label, x509.subjectName, x509.issuerName, x509.notBefore,
                                 x509.notAfter});
        }
    }
    return certificates;
}

void CoreAgent::signIn()
{
    m_logout.reset(); // the page would end the new session
    m_signIn.start();
}

void CoreAgent::cancelSignIn()
{
    m_signIn.cancel();
    m_queue.refuseSignIn();
}

void CoreAgent::signOut()
{
    qCInfo(lcCore, "Signing out");
    const QString clientId = m_settings.clientId();
    m_queue.clear();
    m_signIn.end();
    m_webSign.forgetSession();
    m_store->remove([this] { Q_EMIT sessionNotRemoved(); }); // even if we have not been able to look into it
    m_settings.setClientId({});
    m_wallet.clear();

    // Immediately, because the app may be about to exit.
    if (const auto &configuration = m_webSign.configuration()) {
        Q_EMIT openUrlRequested(WebSign::logoutPage(*configuration, clientId));
        return;
    }
    // Nobody has signed in since the app started, but the browser may still
    // remember an earlier time.
    m_logout = std::make_unique<QObject>();
    m_webSign.loadConfiguration(m_logout.get(), [this, clientId](const auto &reply) {
        if (reply)
            Q_EMIT openUrlRequested(WebSign::logoutPage(reply.value, clientId));
    });
}

void CoreAgent::submitCode(quint64 promptId, const QString &code)
{
    m_queue.submitCode(promptId, code);
}

void CoreAgent::resendCode(quint64 promptId)
{
    m_queue.resendCode(promptId);
}

void CoreAgent::cancelPrompt(quint64 promptId)
{
    m_queue.cancelPrompt(promptId);
}

void CoreAgent::keepSession()
{
    if (m_webSign.hasAccessToken())
        m_store->save(m_webSign.session());
    else
        m_store->remove({});
}

void CoreAgent::endSession()
{
    m_webSign.dropTokens();
    m_signIn.end();
    m_queue.endSession();
}

void CoreAgent::handle(Caller *caller, quint16 type, const QByteArray &payload)
{
    const Token &token = m_wallet.token();
    if (type == VTK_STATUS && payload.isEmpty()) {
        m_visitors.hasAsked(ProcessId::of(caller->pid()), caller->snap());
        caller->answer(VTK_OK, wire::Writer().number(!token.isEmpty()).number(token.generation()).payload());
    } else if (type == VTK_LIST && payload.isEmpty()) {
        m_visitors.hasRead(ProcessId::of(caller->pid()), token, caller->snap());
        caller->answer(token.isEmpty() ? VTK_ERR_NO_TOKEN : VTK_OK, token.listing());
    } else if (const auto request = wire::parseSignRequest(payload); request && type == VTK_SIGN) {
        if (m_queue.asksTooOften(*caller))
            return caller->answer(VTK_ERR_BUSY);
        m_signIn.resume(); // if there was no connection the last time
        m_queue.add(caller, *request);
    } else {
        const QString what = QStringLiteral("type %1 with %2 bytes does not make sense").arg(type).arg(payload.size());
        caller->refuse(qUtf8Printable(what));
    }
}

Agent *createAgent(QObject *parent)
{
    return new CoreAgent(std::make_unique<KeychainStore>(), {}, parent);
}

} // namespace vtoken
