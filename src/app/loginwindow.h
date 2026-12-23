// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "state.h"

#include <QWidget>

#include <optional>

class QComboBox;
class QLabel;
class QPushButton;
class QStackedWidget;

namespace vtoken {

class Agent;
class BusyOverlay;
class IconView;
class LinkButton;
class PrimaryButton;
class SetupTool;
class SignalLabel;
class Tile;

/// The window for signing in, laid out like the original's. It always shows
/// the agent's current state.
class LoginWindow : public QWidget
{
    Q_OBJECT

public:
    LoginWindow(Agent &agent, const SetupTool &setup, QWidget *parent = nullptr);

    /// Names the program that has been turned away because nobody was signed
    /// in, and that the user has to go back to. It is forgotten when the window
    /// closes.
    void setTurnedAway(const QString &program);
    QString turnedAway() const { return m_turnedAway; }

    /// What went wrong with a sign-in, and what to do about it.
    static QString problemText(const LoginState &state);

Q_SIGNALS:
    void connectBrowsersRequested();

protected:
    void changeEvent(QEvent *event) override;
    void closeEvent(QCloseEvent *event) override;
    void resizeEvent(QResizeEvent *event) override;

private:
    QWidget *createSignInPage();
    QWidget *createSignedInPage();
    QWidget *createContent();
    QWidget *createPanel();

    void updateEverything();
    void updateIntroduction(const LoginState &state);
    void updateSignedInPage();
    void updatePanel(const UpdateNotice &update);

    Agent &m_agent;
    const SetupTool &m_setup;
    QString m_turnedAway;
    std::optional<LoginState::Phase> m_shownPhase;

    QWidget *m_content;
    QComboBox *m_language;
    QLabel *m_description;
    Tile *m_request;
    QLabel *m_requestText;
    QStackedWidget *m_pages;
    QWidget *m_signInPage;
    PrimaryButton *m_signIn;
    SignalLabel *m_problem;
    QLabel *m_instructions;
    QWidget *m_signedInPage;
    QLabel *m_holder;
    QLabel *m_validity;
    QPushButton *m_signOut;
    LinkButton *m_manual;
    Tile *m_panel;
    QLabel *m_panelText;
    PrimaryButton *m_panelButton;
    BusyOverlay *m_overlay;
};

} // namespace vtoken
