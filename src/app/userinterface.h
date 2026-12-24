// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "commandline.h"
#include "setuptool.h"
#include "state.h"

#include <QObject>
#include <QPointer>

#include <memory>

class KMessageDialog;
class KNotification;

namespace vtoken {

class AboutWindow;
class Agent;
class BrowsersDialog;
class CodeWindow;
class LoginWindow;
class StrayKeyGuard;
class TrayIcon;

/// Everything the user sees: owns the windows and the tray icon, and shows
/// them when the agent or the user asks for them.
class UserInterface : public QObject
{
    Q_OBJECT

public:
    UserInterface(Agent &agent, const QString &logFile, QObject *parent = nullptr);
    ~UserInterface() override;

    /// Does what this or a later start of vtoken asks for.
    void run(const Command &command);

private:
    void showLoginWindow();
    void showBrowsers();
    void showAbout();
    void signPdf(const QString &file);
    void askToExit();
    void exitAfterSignOut();

    void followLogin();
    void callForSignIn(const QString &requester, bool mustRetry, bool isFileName);
    KNotification *notify(const QString &event, const QString &title, const QString &text);

    Agent &m_agent;
    QString m_logFile;
    SetupTool m_setup;
    std::unique_ptr<LoginWindow> m_loginWindow;
    std::unique_ptr<CodeWindow> m_codeWindow;
    std::unique_ptr<TrayIcon> m_tray;
    StrayKeyGuard *m_loginGuard;
    LoginState::Phase m_loginPhase;

    QPointer<BrowsersDialog> m_browsers;
    QPointer<AboutWindow> m_about;
    QPointer<KMessageDialog> m_exitQuestion;
    QPointer<KNotification> m_signInCall;
};

} // namespace vtoken
