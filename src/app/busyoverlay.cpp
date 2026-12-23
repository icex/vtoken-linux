// SPDX-License-Identifier: GPL-3.0-or-later
#include "busyoverlay.h"

#include "countdown.h"
#include "widgets.h"

#include <KLocalizedString>

#include <QEvent>
#include <QFontDatabase>
#include <QHBoxLayout>
#include <QPainter>
#include <QVBoxLayout>

namespace vtoken {

BusyOverlay::BusyOverlay(QWidget *parent)
    : QWidget(parent)
    , m_dots(new BusyDots(60, this))
    , m_card(new Tile(Tile::Shape::Box, KColorScheme::NormalBackground, this))
    , m_title(new QLabel(m_card))
    , m_explanation(new QLabel(m_card))
    , m_userCode(new QLabel(m_card))
    , m_cardDots(new BusyDots(20, m_card))
    , m_remaining(new SignalLabel(KColorScheme::InactiveText, m_card))
    , m_openPageAgain(new PrimaryButton({160, 40}, 14, m_card))
    , m_cancel(new QPushButton(m_card))
{
    m_userCode->setObjectName(QStringLiteral("userCode"));
    m_openPageAgain->setObjectName(QStringLiteral("openPageAgainButton"));
    m_cancel->setObjectName(QStringLiteral("cancelSignInButton"));

    QPalette onDark;
    onDark.setColor(QPalette::WindowText, Qt::white);
    m_dots->setPalette(onDark);

    setTextSize(m_title, 16, QFont::DemiBold);
    setTextSize(m_explanation, 14);
    setTextSize(m_remaining, 13);
    for (QLabel *label : {m_title, m_explanation}) {
        label->setAlignment(Qt::AlignCenter);
        label->setWordWrap(true);
    }

    QFont codeFont = QFontDatabase::systemFont(QFontDatabase::FixedFont);
    codeFont.setPixelSize(24);
    codeFont.setWeight(QFont::Medium);
    m_userCode->setFont(codeFont);
    m_userCode->setAlignment(Qt::AlignCenter);
    m_userCode->setTextFormat(Qt::PlainText);
    m_userCode->setTextInteractionFlags(Qt::TextSelectableByMouse);

    setTextSize(m_cancel, 14);
    m_cancel->setMinimumHeight(40);
    m_openPageAgain->setAutoDefault(true);
    m_cancel->setAutoDefault(true);

    auto *remaining = new QHBoxLayout;
    remaining->setSpacing(8);
    remaining->addStretch();
    remaining->addWidget(m_cardDots);
    remaining->addWidget(m_remaining);
    remaining->addStretch();
    auto *buttons = new QHBoxLayout;
    buttons->setSpacing(8);
    buttons->addStretch();
    buttons->addWidget(m_openPageAgain);
    buttons->addWidget(m_cancel);
    buttons->addStretch();

    m_card->setFixedWidth(400);
    auto *card = new QVBoxLayout(m_card);
    card->setContentsMargins(24, 24, 24, 24);
    card->setSpacing(12);
    card->addWidget(m_title);
    card->addWidget(m_explanation);
    card->addWidget(m_userCode);
    card->addLayout(remaining);
    card->addSpacing(4);
    card->addLayout(buttons);

    auto *layout = new QVBoxLayout(this);
    layout->addStretch();
    layout->addWidget(m_dots, 0, Qt::AlignHCenter);
    layout->addLayout(inTheMiddle(m_card));
    layout->addStretch();

    connect(m_openPageAgain, &QPushButton::clicked, this, &BusyOverlay::openPageAgainRequested);
    connect(m_cancel, &QPushButton::clicked, this, &BusyOverlay::cancelRequested);
    m_clock.setInterval(Countdown::Refresh);
    connect(&m_clock, &QTimer::timeout, this, &BusyOverlay::updateRemainingTime);

    updateTexts();
    hide();
}

bool BusyOverlay::isBusy(LoginState::Phase phase)
{
    switch (phase) {
    case LoginState::Phase::Connecting:
    case LoginState::Phase::WaitingForApproval:
    case LoginState::Phase::LoadingCertificates:
        return true;
    case LoginState::Phase::Idle:
    case LoginState::Phase::SignedIn:
    case LoginState::Phase::Failed:
        return false;
    }
    Q_UNREACHABLE_RETURN(false);
}

void BusyOverlay::showState(const LoginState &state)
{
    const bool wasWaiting = !m_card->isHidden();
    const bool isWaiting = state.phase == LoginState::Phase::WaitingForApproval;
    m_state = state;
    m_userCode->setText(state.userCode);
    updateRemainingTime();
    m_card->setVisible(isWaiting);
    m_dots->setVisible(!isWaiting);
    setVisible(isBusy(state.phase));

    if (isWaiting && !wasWaiting) {
        m_clock.start();
        m_openPageAgain->setFocus();
    } else if (!isWaiting) {
        m_clock.stop();
    }
}

void BusyOverlay::changeEvent(QEvent *event)
{
    QWidget::changeEvent(event);
    if (event->type() == QEvent::LanguageChange)
        updateTexts();
}

void BusyOverlay::updateTexts()
{
    m_title->setText(i18nc("@info", "Approve the sign-in in your browser"));
    m_explanation->setText(i18nc("@info", "A webSIGN page has opened there. Sign in, and allow access if the page "
                                          "shows this code:"));
    m_openPageAgain->setText(i18nc("@action:button", "Open the page again"));
    m_cancel->setText(i18nc("@action:button", "Cancel"));
    for (BusyDots *dots : {m_dots, m_cardDots})
        dots->setAccessibleName(i18nc("@info accessible name of an animation", "In progress"));
    updateRemainingTime();
}

void BusyOverlay::updateRemainingTime()
{
    m_remaining->setVisible(m_state.expiresAt.isValid());
    m_remaining->setText(i18nc("@info %1 is minutes and seconds, such as 04:59", "You have %1 left to do this.",
                               Countdown::text(m_state.expiresAt)));
}

void BusyOverlay::paintEvent(QPaintEvent *)
{
    QPainter(this).fillRect(rect(), QColor(0, 0, 0, 159));
}

} // namespace vtoken
