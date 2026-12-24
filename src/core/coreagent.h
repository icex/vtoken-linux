// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "agent.h"
#include "coreoptions.h"
#include "sessionstore.h"
#include "settings.h"
#include "signin.h"
#include "signingqueue.h"
#include "socketserver.h"
#include "visitors.h"
#include "wallet.h"
#include "websign.h"

#include <memory>
#include <vector>

namespace vtoken {

/// Puts the parts of the core together. Only here does one part learn what
/// happened in another.
///
/// The interface's signals arrive from the event loop, when everything has
/// settled, so their slots can call any function. The one exception is the
/// logout page, see signOut().
class CoreAgent : public Agent
{
    Q_OBJECT

public:
    explicit CoreAgent(std::unique_ptr<SessionStore> store, const CoreOptions &options = {},
                       QObject *parent = nullptr);

    bool start(QString *error) override;

    LoginState login() const override;
    std::optional<CodePrompt> prompt() const override;
    QList<Certificate> certificates() const override;

    void signIn() override;
    void cancelSignIn() override;
    void signOut() override;

    void submitCode(quint64 promptId, const QString &code) override;
    void resendCode(quint64 promptId) override;
    void cancelPrompt(quint64 promptId) override;

private:
    void handle(Caller *caller, quint16 type, const QByteArray &payload);
    void serve(SocketServer &socket);
    void listenForSnaps();
    void keepSession();
    void endSession();

    const CoreOptions m_options;
    // Destroyed from the last to the first, so each may use those before it.
    Settings m_settings;
    const std::unique_ptr<SessionStore> m_store;
    WebSign m_webSign;
    Wallet m_wallet;
    SignIn m_signIn;
    SocketServer m_socket;
    std::vector<std::unique_ptr<SocketServer>> m_snapSockets;
    SigningQueue m_queue;
    Visitors m_visitors;
    std::unique_ptr<QObject> m_logout; ///< while we look up where the logout page is
};

} // namespace vtoken
