// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "coreagent.h"
#include "mockserver.h"
#include "moduleclient.h"
#include "sessionstore.h"

#include <QObject>

#include <memory>
#include <utility>

namespace vtoken {

/// Stands in for the password store of the desktop. It is still there when the
/// app starts again.
struct FakeKeychain {
    QByteArray session;
    bool isLocked = false; ///< it answers when that is over
    bool isStubborn = false; ///< it does not remove anything
    int saves = 0;

    std::unique_ptr<SessionStore> store();
};

/// The core, and a record of what it tells the user interface.
class TestApp : public QObject
{
    Q_OBJECT

public:
    /// Polls more often than the real thing.
    static CoreOptions quickOptions();

    /// Without a keychain the session ends with the app.
    explicit TestApp(const CoreOptions &options = quickOptions(), FakeKeychain *keychain = nullptr);

    CoreAgent &agent() { return *m_agent; }
    /// As when the app exits.
    void quit() { m_agent.reset(); }

    /// Signs in at the mock server and returns when that is done.
    bool signIn(MockServer &server);

    LoginState::Phase loginPhase() const { return m_agent->login().phase; }
    /// The current prompt, or an empty one.
    CodePrompt prompt() const { return m_agent->prompt().value_or(CodePrompt()); }
    /// Whether a code can be entered now.
    bool asksForCode() const;
    void enter(const char *code) { m_agent->submitCode(prompt().id, QLatin1StringView(code)); }

    // In the order in which it happened.
    QList<LoginState> logins;
    QList<CodePrompt> prompts;
    QList<QUrl> openedUrls;
    QList<std::pair<QString, bool>> signInCalls; ///< requester, mustRetry
    QList<std::pair<QString, QString>> deliveries; ///< requester, document

private:
    FakeKeychain m_ownKeychain;
    std::unique_ptr<CoreAgent> m_agent;
};

/// A request that can be signed with this certificate, for a SHA-256 hash.
ModuleClient::SignRequest pkcs1Request(const QByteArray &keyId, const QByteArray &document = {});
ModuleClient::SignRequest pssRequest(const QByteArray &keyId);

} // namespace vtoken
