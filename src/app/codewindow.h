// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "state.h"

#include <QDialog>
#include <QTimer>

class QLabel;
class QStackedWidget;

namespace vtoken {

class Agent;
class BusyDots;
class CodeField;
class IconView;
class LinkButton;
class PrimaryButton;
class SignalLabel;
class StrayKeyGuard;
class Tile;

/// The popup that asks for the 2FA code each time a program wants to use the
/// certificate. It appears, follows the agent's current prompt through its
/// phases, and goes away with it.
class CodeWindow : public QDialog
{
    Q_OBJECT

public:
    explicit CodeWindow(Agent &agent, QWidget *parent = nullptr);

public Q_SLOTS:
    /// Refuses the request, or dismisses the message about its failure. Esc and
    /// closing the window arrive here. The window stays until the agent has
    /// taken the prompt away, because another request may take its place.
    void reject() override;

protected:
    void changeEvent(QEvent *event) override;

private:
    QWidget *createHeader();
    QWidget *createPreparingPage();
    QWidget *createCodePage();
    QWidget *createFailedPage();
    QWidget *createLateNotice();

    void followAgent();
    void updateTexts();
    void updateOkButton();
    void updateClock();
    void updateColors();
    void submit();
    void resend();

    Agent &m_agent;
    CodePrompt m_prompt;     ///< as shown now; its id is 0 while there is none
    bool m_codeSent = false; ///< the field still shows the code that was sent last
    QTimer m_clock;
    StrayKeyGuard *m_guard;

    IconView *m_requesterIcon;
    QLabel *m_requesterText;
    QLabel *m_certificateText;
    QLabel *m_waitingText;

    QStackedWidget *m_pages;
    QWidget *m_preparingPage;
    QLabel *m_preparingText;
    BusyDots *m_preparingDots;

    QWidget *m_codePage;
    QLabel *m_instructionText;
    QWidget *m_countdownRow;
    IconView *m_countdownIcon;
    QLabel *m_countdownText;
    CodeField *m_codeField;
    BusyDots *m_checkingDots;
    SignalLabel *m_problemText;
    PrimaryButton *m_okButton;
    LinkButton *m_resendButton;

    QWidget *m_failedPage;
    IconView *m_failureIcon;
    QLabel *m_failureText;
    SignalLabel *m_retryText;
    PrimaryButton *m_closeButton;

    SignalLabel *m_standstillText;
    LinkButton *m_refuseButton;
    Tile *m_lateNotice;
    QLabel *m_lateText;
};

} // namespace vtoken
