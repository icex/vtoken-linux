// SPDX-License-Identifier: GPL-3.0-or-later
#include "widgets.h"

#include <KColorUtils>

#include <QEvent>
#include <QHBoxLayout>
#include <QKeyEvent>
#include <QPainter>
#include <QStyleOptionButton>

#include <cmath>
#include <numbers>

namespace vtoken {

namespace {

constexpr qreal CornerRadius = 5;

/// How the current style wants "&" in a button's text to be drawn.
int mnemonicFlag(const QPushButton *button, const QStyleOptionButton &option)
{
    return button->style()->styleHint(QStyle::SH_UnderlineShortcut, &option, button) ? Qt::TextShowMnemonic
                                                                                      : Qt::TextHideMnemonic;
}

/// Whether to show the focus: only to somebody who is using the keyboard.
bool showsFocus(const QStyleOptionButton &option)
{
    return (option.state & QStyle::State_HasFocus) && (option.state & QStyle::State_KeyboardFocusChange);
}

} // namespace

void setTextSize(QWidget *widget, int pixels, QFont::Weight weight)
{
    QFont font; // carries only what is set here, so the rest follows the desktop
    font.setPixelSize(pixels);
    font.setWeight(weight);
    widget->setFont(font);
}

QHBoxLayout *inTheMiddle(QWidget *widget)
{
    auto *row = new QHBoxLayout;
    row->addStretch();
    row->addWidget(widget);
    row->addStretch();
    return row;
}

PrimaryButton::PrimaryButton(QSize leastSize, int textPixels, QWidget *parent)
    : QPushButton(parent)
    , m_leastSize(leastSize)
{
    setTextSize(this, textPixels);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setAttribute(Qt::WA_Hover); // repaint when the mouse enters and leaves
}

QSize PrimaryButton::sizeHint() const
{
    const QSize text = fontMetrics().size(Qt::TextShowMnemonic, this->text());
    return (text + QSize(32, 16)).expandedTo(m_leastSize);
}

void PrimaryButton::paintEvent(QPaintEvent *)
{
    QStyleOptionButton option;
    initStyleOption(&option);

    QColor color(0x00, 0x7F, 0xFF);
    QColor textColor(Qt::white);
    if (testAttribute(Qt::WA_ForceDisabled)) { // not when only the window around it is disabled for a moment
        color = QColor(0xBF, 0xBF, 0xBF);
        if (palette().color(QPalette::Window).lightness() < 128) { // where that grey would outshine everything else
            color = QColor(0x46, 0x49, 0x4C);
            textColor = QColor(0x9A, 0x9C, 0x9E);
        }
    } else if (option.state & (QStyle::State_MouseOver | QStyle::State_Sunken)) {
        color = QColor(0x00, 0x3F, 0xBF);
    }

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.setBrush(color);
    painter.drawRoundedRect(rect(), CornerRadius, CornerRadius);
    if (showsFocus(option)) {
        painter.setPen(QPen(Qt::white, 1));
        painter.setBrush(Qt::NoBrush);
        painter.drawRoundedRect(QRectF(rect()).adjusted(3.5, 3.5, -3.5, -3.5), CornerRadius - 2, CornerRadius - 2);
    }
    painter.setPen(textColor);
    painter.drawText(rect(), Qt::AlignCenter | mnemonicFlag(this, option), text());
}

LinkButton::LinkButton(int textPixels, QWidget *parent)
    : QPushButton(parent)
{
    setTextSize(this, textPixels);
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setCursor(Qt::PointingHandCursor);
    setAttribute(Qt::WA_Hover);
    setAutoDefault(false); // Return belongs to the window's main button
}

QSize LinkButton::sizeHint() const
{
    return fontMetrics().size(Qt::TextShowMnemonic, text()) + QSize(0, 8);
}

/// Return on a link follows the link. QPushButton would leave the key to the
/// window, and that presses its main button: OK instead of "Refuse".
void LinkButton::keyPressEvent(QKeyEvent *event)
{
    if (event->key() != Qt::Key_Return && event->key() != Qt::Key_Enter)
        QPushButton::keyPressEvent(event);
    else if (!event->isAutoRepeat())
        click();
}

void LinkButton::paintEvent(QPaintEvent *)
{
    QStyleOptionButton option;
    initStyleOption(&option);

    QPainter painter(this);
    QFont textFont = font();
    textFont.setUnderline((option.state & QStyle::State_MouseOver) || showsFocus(option));
    painter.setFont(textFont);
    painter.setPen(palette().color(isEnabled() ? QPalette::Active : QPalette::Disabled, QPalette::Link));
    painter.drawText(rect(), Qt::AlignCenter | mnemonicFlag(this, option), text());
}

IconView::IconView(int size, QWidget *parent)
    : QWidget(parent)
{
    setFixedSize(size, size);
}

void IconView::setIcon(const QIcon &icon)
{
    m_icon = icon;
    update();
}

void IconView::paintEvent(QPaintEvent *)
{
    QPainter painter(this);
    m_icon.paint(&painter, rect());
}

SignalLabel::SignalLabel(KColorScheme::ForegroundRole role, QWidget *parent)
    : QLabel(parent)
    , m_role(role)
{
    updateColor();
}

void SignalLabel::setRole(KColorScheme::ForegroundRole role)
{
    m_role = role;
    updateColor();
}

void SignalLabel::changeEvent(QEvent *event)
{
    QLabel::changeEvent(event);
    if (event->type() == QEvent::PaletteChange)
        updateColor();
}

void SignalLabel::updateColor()
{
    const QColor color = KColorScheme(QPalette::Active, KColorScheme::Window).foreground(m_role).color();
    if (palette().color(QPalette::WindowText) == color)
        return; // setPalette() below arrives here again as a PaletteChange
    QPalette colors;
    colors.setColor(QPalette::WindowText, color);
    setPalette(colors);
}

Tile::Tile(Shape shape, KColorScheme::BackgroundRole role, QWidget *parent)
    : QFrame(parent)
    , m_shape(shape)
    , m_role(role)
{
}

void Tile::setRole(KColorScheme::BackgroundRole role)
{
    m_role = role;
    update();
}

void Tile::paintEvent(QPaintEvent *)
{
    const KColorScheme scheme(QPalette::Active, KColorScheme::Window);
    const QColor fill = scheme.background(m_role).color();
    const QColor line = KColorUtils::mix(fill, scheme.foreground().color(), 0.2);

    QPainter painter(this);
    if (m_shape == Shape::Strip) {
        painter.fillRect(rect(), fill);
        painter.fillRect(QRect(0, 0, width(), 1), line);
        return;
    }
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setBrush(fill);
    painter.setPen(QPen(line, 1));
    painter.drawRoundedRect(QRectF(rect()).adjusted(0.5, 0.5, -0.5, -0.5), CornerRadius, CornerRadius);
}

BusyDots::BusyDots(int diameter, QWidget *parent)
    : QWidget(parent)
{
    setFixedSize(diameter, diameter);
}

void BusyDots::showEvent(QShowEvent *event)
{
    QWidget::showEvent(event);
    m_running.start();
    m_timer.start(std::chrono::milliseconds(33), this);
}

void BusyDots::hideEvent(QHideEvent *event)
{
    QWidget::hideEvent(event);
    m_timer.stop();
}

void BusyDots::timerEvent(QTimerEvent *)
{
    update();
}

void BusyDots::paintEvent(QPaintEvent *)
{
    constexpr int Dots = 8;
    constexpr qreal Period = 1600; // milliseconds from full to invisible, and for one turn
    const qreal dotRadius = width() / 8.0;
    const qreal circleRadius = width() / 2.0 - dotRadius;

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);
    painter.translate(rect().toRectF().center());
    for (int i = 0; i < Dots; ++i) {
        const qreal turn = qreal(i) / Dots;
        const qreal age = std::fmod(m_running.elapsed() / Period + 1 - turn, 1.0);
        QColor color = palette().color(QPalette::WindowText);
        color.setAlphaF(0.6 * (1 - age));
        painter.setBrush(color);
        const qreal angle = 2 * std::numbers::pi * turn - std::numbers::pi; // starts on the left, clockwise
        painter.drawEllipse(QPointF(std::cos(angle), std::sin(angle)) * circleRadius, dotRadius, dotRadius);
    }
}

} // namespace vtoken
