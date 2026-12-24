// SPDX-License-Identifier: GPL-3.0-or-later
#include "userinterface.h"

#include "aboutwindow.h"
#include "agent.h"
#include "browsersdialog.h"
#include "busyoverlay.h"
#include "codewindow.h"
#include "dialogs.h"
#include "links.h"
#include "loginwindow.h"
#include "openpage.h"
#include "paths.h"
#include "programname.h"
#include "straykeyguard.h"
#include "tofront.h"
#include "trayicon.h"

#include <KGuiItem>
#include <KLocalizedString>
#include <KMessageDialog>
#include <KNotification>

#include <QCoreApplication>
#include <QProcess>
#include <QTimer>

#include <chrono>
#include <utility>

namespace vtoken {

UserInterface::UserInterface(Agent &agent, const QString &logFile, QObject *parent)
    : QObject(parent)
    , m_agent(agent)
    , m_logFile(logFile)
    , m_loginWindow(std::make_unique<LoginWindow>(m_agent, m_setup))
    , m_codeWindow(std::make_unique<CodeWindow>(m_agent))
    , m_tray(std::make_unique<TrayIcon>(m_agent, m_setup))
    , m_loginGuard(new StrayKeyGuard(m_loginWindow.get()))
    , m_loginPhase(m_agent.login().phase)
{
    connect(&m_agent, &Agent::loginChanged, this, &UserInterface::followLogin);
    connect(&m_agent, &Agent::signInNeeded, this, &UserInterface::callForSignIn);
    connect(&m_agent, &Agent::openUrlRequested, this, &openPage);
    connect(&m_agent, &Agent::sessionNotRemoved, this, [this] {
        notify(QStringLiteral("problem"), i18nc("@title of a notification", "Problem with the sign-out"),
               i18nc("@info notification", "The password store of your desktop has not deleted your sign-in. vTOKEN "
                                           "tries again when it starts the next time."));
    });

    connect(m_loginWindow.get(), &LoginWindow::connectBrowsersRequested, this, &UserInterface::showBrowsers);

    connect(m_tray.get(), &TrayIcon::windowRequested, this, &UserInterface::showLoginWindow);
    connect(m_tray.get(), &TrayIcon::signInRequested, this, &UserInterface::showLoginWindow);
    connect(m_tray.get(), &TrayIcon::signOutRequested, &m_agent, &Agent::signOut);
    connect(m_tray.get(), &TrayIcon::signPdfRequested, this, [this] { signPdf({}); });
    connect(m_tray.get(), &TrayIcon::connectBrowsersRequested, this, &UserInterface::showBrowsers);
    connect(m_tray.get(), &TrayIcon::autostartRequested, &m_setup, &SetupTool::setAutostart);
    connect(m_tray.get(), &TrayIcon::manualRequested, this, [] { openPage(links::manual()); });
    connect(m_tray.get(), &TrayIcon::aboutRequested, this, &UserInterface::showAbout);
    connect(m_tray.get(), &TrayIcon::exitRequested, this, &UserInterface::askToExit);

    connect(&m_setup, &SetupTool::failed, this, [](SetupTool::Command command, const QString &message) {
        if (command == SetupTool::Command::Autostart) // the others are shown where the browsers are
            showError(message);
    });
    m_setup.updateCopies();
    m_setup.refresh();
}

UserInterface::~UserInterface()
{
    delete m_browsers;
    delete m_about;
    delete m_exitQuestion;
}

void UserInterface::run(const Command &command)
{
    switch (command.action) {
    case Command::Action::ShowWindow:
        showLoginWindow();
        break;
    case Command::Action::StayInBackground:
        break;
    case Command::Action::SignIn:
        showLoginWindow();
        if (m_loginPhase == LoginState::Phase::Idle || m_loginPhase == LoginState::Phase::Failed)
            m_agent.signIn();
        break;
    case Command::Action::SignPdf:
        signPdf(command.file);
        break;
    case Command::Action::ConnectBrowsers:
        showBrowsers();
        break;
    }
}

void UserInterface::showLoginWindow()
{
    // Whoever has minimized the popup looks for it here, as it is not in the
    // menu. On Wayland an app does not learn that a window is minimized.
    if (m_codeWindow->isVisible() && m_agent.login().phase == LoginState::Phase::SignedIn)
        return bringToFront(m_codeWindow.get(), Stay::OnTop);
    m_setup.refresh();
    bringToFront(m_loginWindow.get(), Stay::Ordinary);
}

void UserInterface::showBrowsers()
{
    if (!m_browsers) {
        m_browsers = new BrowsersDialog(m_setup);
        m_browsers->setAttribute(Qt::WA_DeleteOnClose);
    }
    bringToFront(m_browsers, Stay::Ordinary);
}

void UserInterface::showAbout()
{
    if (!m_about) {
        m_about = new AboutWindow(m_logFile);
        m_about->setAttribute(Qt::WA_DeleteOnClose);
    }
    bringToFront(m_about, Stay::Ordinary);
}

void UserInterface::signPdf(const QString &file)
{
    const QString program = paths::program(QStringLiteral("vtoken-sign"));
    if (!QProcess::startDetached(program, file.isEmpty() ? QStringList() : QStringList{file})) {
        showError(i18nc("@info %1 is the path of a program", "The program for signing PDFs cannot be started. Please "
                                                             "install vTOKEN again. (%1)", program));
    }
}

void UserInterface::askToExit()
{
    if (m_agent.login().phase != LoginState::Phase::SignedIn) {
        QCoreApplication::exit();
        return;
    }
    if (!m_exitQuestion) {
        m_exitQuestion = new KMessageDialog(
            KMessageDialog::QuestionTwoActionsCancel,
            i18nc("@info", "Do you want to sign out of webSIGN before vTOKEN exits? If you do not, vTOKEN remembers "
                           "your sign-in for the next time."));
        m_exitQuestion->setObjectName(QStringLiteral("exitQuestion"));
        m_exitQuestion->setAttribute(Qt::WA_DeleteOnClose);
        m_exitQuestion->setCaption(i18nc("@title:window", "Exit vTOKEN"));
        m_exitQuestion->setIcon({}); // the usual one for questions; without this there is none
        m_exitQuestion->setButtons(
            KGuiItem(i18nc("@action:button without signing out", "Just exit"), QStringLiteral("application-exit")),
            KGuiItem(i18nc("@action:button", "Sign out and exit"), QStringLiteral("system-log-out")),
            KGuiItem(i18nc("@action:button", "Cancel"), QStringLiteral("dialog-cancel")));
        connect(m_exitQuestion, &QDialog::finished, this, [this](int button) {
            if (button == KMessageDialog::PrimaryAction)
                QCoreApplication::exit();
            else if (button == KMessageDialog::SecondaryAction)
                exitAfterSignOut();
        });
    }
    bringToFront(m_exitQuestion, Stay::OnTop); // or it would be hidden behind the popup, but get the keys
}

void UserInterface::exitAfterSignOut()
{
    m_agent.signOut();
    // Signing out opens a page in the browser. On Wayland that is only sent on
    // its way here and takes a few more turns of the event loop.
    QTimer::singleShot(std::chrono::seconds(1), this, [] { QCoreApplication::exit(); });
}

void UserInterface::followLogin()
{
    const LoginState state = m_agent.login();
    const bool isSomebodyWaiting = !state.requester.isEmpty() || !m_loginWindow->turnedAway().isEmpty();
    if (m_signInCall && (!isSomebodyWaiting || BusyOverlay::isBusy(state.phase)))
        m_signInCall->close(); // the program has given up, or the user has reacted

    if (std::exchange(m_loginPhase, state.phase) == state.phase)
        return;

    if (state.phase == LoginState::Phase::SignedIn) {
        const QString program = m_loginWindow->turnedAway();
        m_loginWindow->setTurnedAway({}); // a window that is closed already would not do that now
        m_loginWindow->close();
        notify(QStringLiteral("ready"), i18nc("@title of a notification", "Token connected"),
               program.isEmpty() ? i18nc("@info notification", "The virtual token was connected automatically.")
                                 : i18nc("@info notification, %1 is a browser",
                                         "The virtual token is connected. Now go back to %1 and reload the page.",
                                         program));
    } else if (state.phase == LoginState::Phase::Failed && !m_loginWindow->isActiveWindow()) {
        notify(QStringLiteral("problem"), i18nc("@title of a notification", "Problem with the sign-in"),
               LoginWindow::problemText(state));
    }
}

void UserInterface::callForSignIn(const QString &requester, bool mustRetry, bool isFileName)
{
    const QString program = programName(requester, isFileName);
    if (mustRetry)
        m_loginWindow->setTurnedAway(program);
    // Nothing may cover the browser in which the user is signing in just now.
    const bool isBusy = BusyOverlay::isBusy(m_agent.login().phase);
    if (isBusy && m_loginWindow->isVisible())
        return;
    if (!isBusy) {
        m_setup.refresh();
        bringToFront(m_loginWindow.get(), Stay::Ordinary);
        m_loginGuard->restart();
    }
    if (m_signInCall)
        m_signInCall->close();
    m_signInCall = notify(QStringLiteral("signInNeeded"), i18nc("@title of a notification", "Sign-in needed"),
                          i18nc("@info notification, %1 is a program",
                                "%1 needs your certificate. Please sign in to webSIGN.", program));
    KNotificationAction *open = m_signInCall->addDefaultAction(i18nc("@action:button", "Sign in"));
    connect(open, &KNotificationAction::activated, this, &UserInterface::showLoginWindow);
}

KNotification *UserInterface::notify(const QString &event, const QString &title, const QString &text)
{
    // Goes away with the app at the latest; a click on it could do nothing after that.
    auto *notification = new KNotification(event, KNotification::CloseOnTimeout, this);
    notification->setTitle(title);
    notification->setText(text.toHtmlEscaped()); // names of programs must not be taken for markup
    notification->setIconName(QStringLiteral("vtoken"));
    // Later, so that the caller can still add to it.
    QMetaObject::invokeMethod(notification, &KNotification::sendEvent, Qt::QueuedConnection);
    return notification;
}

} // namespace vtoken
