// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "coreoptions.h"
#include "state.h"
#include "websign.h"

#include <QObject>

#include <memory>

namespace vtoken {

class Settings;
class Wallet;

/// Gets an access token and the certificates that go with it; see "Sign-in" in
/// docs/design.md.
class SignIn : public QObject
{
    Q_OBJECT

public:
    SignIn(Settings &settings, WebSign &webSign, Wallet &wallet, const CoreOptions &options);

    /// Without the requester, which is not known here.
    const LoginState &state() const { return m_state; }

    /// Does nothing while signed in or on the way there.
    void start();
    /// Stops on the way, or forgets that the last attempt failed.
    void cancel();
    /// The access token is no longer valid.
    void end();
    /// webSIGN refused us as too old, during a signature.
    void requireUpdate();

Q_SIGNALS:
    void changed();
    /// To be opened in the browser.
    void approvalPageReady(const QUrl &page);
    void succeeded();

private:
    void checkVersion();
    void invite(const QString &clientId);
    void waitForApproval(const WebSign::Invitation &invitation);
    void pollLater();
    void poll();
    void finish(const WebSign::Decision &decision);
    void loadCertificates();
    void fail(Problem problem, const QString &explanation = {});
    void stop();
    void setPhase(LoginState::Phase phase, Problem problem = Problem::None, const QString &explanation = {});
    void setState(LoginState state);

    Settings &m_settings;
    WebSign &m_webSign;
    Wallet &m_wallet;
    const CoreOptions m_options;

    LoginState m_state;
    CoreOptions::Duration m_pollInterval = {};
    /// Context of everything that is under way. Deleting it stops all of it.
    std::unique_ptr<QObject> m_attempt;
};

} // namespace vtoken
