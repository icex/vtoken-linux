// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "state.h"

#include <QTimer>
#include <QWidget>

class QLabel;
class QPushButton;

namespace vtoken {

class BusyDots;
class PrimaryButton;
class Tile;

/// Covers the sign-in window while a sign-in is under way. While the user has
/// to approve it in the browser, it says how.
class BusyOverlay : public QWidget
{
    Q_OBJECT

public:
    explicit BusyOverlay(QWidget *parent);

    /// Appears, changes or goes away, whatever fits the state.
    void showState(const LoginState &state);

    /// Whether the overlay has something to say in this phase.
    static bool isBusy(LoginState::Phase phase);

Q_SIGNALS:
    void openPageAgainRequested();
    void cancelRequested();

protected:
    void changeEvent(QEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    void updateTexts();
    void updateRemainingTime();

    LoginState m_state;
    QTimer m_clock;

    BusyDots *m_dots;
    Tile *m_card;
    QLabel *m_title;
    QLabel *m_explanation;
    QLabel *m_userCode;
    BusyDots *m_cardDots;
    QLabel *m_remaining;
    PrimaryButton *m_openPageAgain;
    QPushButton *m_cancel;
};

} // namespace vtoken
