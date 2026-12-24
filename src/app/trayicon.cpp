// SPDX-License-Identifier: GPL-3.0-or-later
#include "trayicon.h"

#include "agent.h"
#include "setuptool.h"
#include "vtoken_ipc.h"

#include <KLocalizedString>
#include <KStatusNotifierItem>
#include <KWindowSystem>

#include <QEvent>
#include <QMenu>

namespace vtoken {

TrayIcon::TrayIcon(const Agent &agent, const SetupTool &setup, QObject *parent)
    : QObject(parent)
    , m_agent(agent)
    , m_setup(setup)
    , m_item(new KStatusNotifierItem(QStringLiteral("vtoken"), this))
{
    auto *menu = new QMenu;
    menu->installEventFilter(this); // to hear about a change of the language

    const auto add = [&](const char *name, const char *icon, void (TrayIcon::*request)()) {
        QAction *action = menu->addAction(QIcon::fromTheme(QLatin1StringView(icon)), QString());
        action->setObjectName(QLatin1StringView(name));
        connect(action, &QAction::triggered, this, request);
        return action;
    };
    m_state = menu->addAction(QString());
    m_state->setObjectName(QStringLiteral("state"));
    m_state->setEnabled(false);
    menu->addSeparator();
    m_signIn = add("signIn", "go-next", &TrayIcon::signInRequested);
    m_signOut = add("signOut", "system-log-out", &TrayIcon::signOutRequested);
    menu->addSeparator();
    m_signPdf = add("signPdf", "document-sign", &TrayIcon::signPdfRequested);
    m_connectBrowsers = add("connectBrowsers", "applications-internet", &TrayIcon::connectBrowsersRequested);
    m_autostart = menu->addAction(QString());
    m_autostart->setObjectName(QStringLiteral("autostart"));
    m_autostart->setCheckable(true);
    connect(m_autostart, &QAction::triggered, this, &TrayIcon::autostartRequested);
    menu->addSeparator();
    m_manual = add("manual", "help-contents", &TrayIcon::manualRequested);
    m_about = add("about", "help-about", &TrayIcon::aboutRequested);
    menu->addSeparator();
    m_exit = add("exit", "application-exit", &TrayIcon::exitRequested);

    m_item->setCategory(KStatusNotifierItem::ApplicationStatus);
    m_item->setTitle(QStringLiteral(VTK_TOKEN_LABEL));
    m_item->setToolTipTitle(QStringLiteral(VTK_TOKEN_LABEL));
    m_item->setToolTipIconByName(QStringLiteral("vtoken"));
    m_item->setAttentionIconByName(QStringLiteral("vtoken-attention-symbolic"));
    m_item->setStandardActionsEnabled(false); // its "Quit" would not ask about signing out
    m_item->setContextMenu(menu);
    m_item->setIsMenu(true); // a left click opens the menu, too
    // Plasma 5 does not know that and tells us about the click. We can only open the menu
    // on X11, because Wayland does not let a program show one without a window.
    connect(m_item, &KStatusNotifierItem::activateRequested, this, [this, menu](bool, const QPoint &position) {
        if (KWindowSystem::isPlatformX11())
            menu->popup(position);
        else
            Q_EMIT windowRequested();
    });

    connect(&m_agent, &Agent::loginChanged, this, &TrayIcon::updateEverything);
    connect(&m_agent, &Agent::promptChanged, this, &TrayIcon::updateEverything);
    connect(&m_agent, &Agent::certificatesChanged, this, &TrayIcon::updateEverything);
    connect(&m_setup, &SetupTool::changed, this, &TrayIcon::updateEverything);
    updateEverything();
}

void TrayIcon::updateEverything()
{
    const LoginState login = m_agent.login();
    const QList<Certificate> certificates = m_agent.certificates();
    const bool isSignedIn = login.phase == LoginState::Phase::SignedIn;

    QString state = i18nc("@info:status", "Not signed in");
    if (isSignedIn && certificates.isEmpty())
        state = i18nc("@info:status", "Signed in");
    else if (isSignedIn)
        state = i18nc("@info:status %1 is a person", "Signed in as %1", certificates.first().subjectName);

    // In menus and tool tips "&" and "<" have a meaning, but a name is just a name.
    m_state->setText(QString(state).replace(QLatin1Char('&'), QLatin1StringView("&&")));
    m_item->setToolTipSubTitle(state.toHtmlEscaped());
    m_item->setIconByName(isSignedIn ? QStringLiteral("vtoken-symbolic") : QStringLiteral("vtoken-off-symbolic"));
    const bool somebodyWaits = m_agent.prompt().has_value() || !login.requester.isEmpty();
    m_item->setStatus(somebodyWaits ? KStatusNotifierItem::NeedsAttention : KStatusNotifierItem::Active);

    m_signIn->setText(i18nc("@action:inmenu", "Sign in…"));
    m_signIn->setVisible(!isSignedIn);
    m_signOut->setText(i18nc("@action:inmenu", "Sign out"));
    // Certificates are remembered when a session ends; this forgets them.
    m_signOut->setVisible(isSignedIn || !certificates.isEmpty());
    m_signPdf->setText(i18nc("@action:inmenu", "Sign a PDF…"));
    m_connectBrowsers->setText(i18nc("@action:inmenu", "Connect browsers…"));
    m_autostart->setText(i18nc("@option:check in the tray menu", "Start at login"));
    m_autostart->setChecked(m_setup.status() && m_setup.status()->autostart);
    m_manual->setText(i18nc("@action:inmenu", "User manual"));
    m_about->setText(i18nc("@action:inmenu", "About"));
    m_exit->setText(i18nc("@action:inmenu", "Exit"));
}

bool TrayIcon::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::LanguageChange)
        updateEverything();
    return QObject::eventFilter(watched, event);
}

} // namespace vtoken
