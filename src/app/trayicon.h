// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QObject>

class KStatusNotifierItem;
class QAction;
class QMenu;

namespace vtoken {

class Agent;
class SetupTool;

/// The icon in the system tray and its menu. Shows the agent's state; what the
/// user picks from the menu is left to others.
class TrayIcon : public QObject
{
    Q_OBJECT

public:
    TrayIcon(const Agent &agent, const SetupTool &setup, QObject *parent = nullptr);

Q_SIGNALS:
    void windowRequested();
    void signInRequested();
    void signOutRequested();
    void signPdfRequested();
    void connectBrowsersRequested();
    void autostartRequested(bool on);
    void manualRequested();
    void aboutRequested();
    void exitRequested();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    void updateEverything();

    const Agent &m_agent;
    const SetupTool &m_setup;
    KStatusNotifierItem *m_item;
    QAction *m_state;
    QAction *m_signIn;
    QAction *m_signOut;
    QAction *m_signPdf;
    QAction *m_connectBrowsers;
    QAction *m_autostart;
    QAction *m_manual;
    QAction *m_about;
    QAction *m_exit;
};

} // namespace vtoken
