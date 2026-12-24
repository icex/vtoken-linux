// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "coreoptions.h"
#include "state.h"
#include "websign.h"

#include <QObject>
#include <QTimer>

#include <memory>

namespace vtoken {

class SessionStore;
class Settings;
class Wallet;

/// Gets an access token and the certificates that go with it, and finds out when
/// webSIGN does not accept the token any more; see "Sign-in" in docs/design.md.
class SignIn : public QObject
{
    Q_OBJECT

public:
    SignIn(Settings &settings, WebSign &webSign, Wallet &wallet, SessionStore &store, const CoreOptions &options);

    /// Without the requester, which is not known here.
    const LoginState &state() const { return m_state; }

    /// The user wants to sign in. Does nothing while signed in or on the way there.
    /// Takes the browser only if there is no earlier session that still works.
    void start();
    /// Goes on with the earlier session, if there is one. Nobody has asked for
    /// this, so it does not say what is wrong if it fails, but tries again later.
    void resume();
    /// Stops on the way, or forgets that the last attempt failed.
    void cancel();
    /// There is no session any more, or there must not be one.
    void end();
    /// webSIGN refused us as too old, during a signature.
    void requireUpdate();

Q_SIGNALS:
    void changed();
    /// To be opened in the browser.
    void approvalPageReady(const QUrl &page);
    void succeeded();
    /// webSIGN is being asked whether it still accepts the earlier session. That
    /// ends in succeeded() or notResumed().
    void resuming();
    void notResumed();
    /// webSIGN does not accept the access token any more. The receiver has to
    /// call end().
    void refused();

private:
    void begin();
    void connectToServer();
    void checkVersion();
    void invite(const QString &clientId);
    void waitForApproval(const WebSign::Invitation &invitation);
    void pollLater();
    void poll();
    void finish(const WebSign::Decision &decision);
    void loadCertificates();
    void askAgain();
    void askWhetherAccepted(bool isRefreshed);
    template<typename T>
    void fail(const Reply<T> &reply);
    void fail(Problem problem, const QString &explanation = {}, int status = 200);
    void stop();
    void stopResuming();
    void setPhase(LoginState::Phase phase, Problem problem = Problem::None, const QString &explanation = {});
    void setState(LoginState state);

    Settings &m_settings;
    WebSign &m_webSign;
    Wallet &m_wallet;
    SessionStore &m_store;
    const CoreOptions m_options;

    LoginState m_state;
    CoreOptions::Duration m_pollInterval = {};
    /// Context of everything that is under way. Deleting it stops all of it.
    std::unique_ptr<QObject> m_attempt;
    bool m_isWanted = false;   ///< the user waits for this attempt
    bool m_isResuming = false; ///< it is about the earlier session
    QTimer m_nextQuestion;     ///< to webSIGN, whether it accepts the session
};

} // namespace vtoken
