// SPDX-License-Identifier: GPL-3.0-or-later
//
// Small building blocks shared by the windows. They take their colours from
// the colour scheme each time they paint, so they follow a change of it.
#pragma once

#include <KColorScheme>

#include <QBasicTimer>
#include <QElapsedTimer>
#include <QFrame>
#include <QIcon>
#include <QLabel>
#include <QPushButton>

class QHBoxLayout;

namespace vtoken {

/// Text size in device-independent pixels, the unit of the design. The font
/// family stays the desktop's.
void setTextSize(QWidget *widget, int pixels, QFont::Weight weight = QFont::Normal);

/// A row with the widget in its middle. For widgets with wrapped text, whose
/// height Qt gets wrong if they are centred with Qt::AlignHCenter: it takes the
/// width of the whole row for theirs.
QHBoxLayout *inTheMiddle(QWidget *widget);

/// The original's blue button. At least as large as asked for, and larger if
/// the text needs it.
class PrimaryButton : public QPushButton
{
    Q_OBJECT

public:
    PrimaryButton(QSize leastSize, int textPixels, QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QSize m_leastSize;
};

/// A real button, for the keyboard and for screen readers, that looks like a link.
class LinkButton : public QPushButton
{
    Q_OBJECT

public:
    explicit LinkButton(int textPixels, QWidget *parent = nullptr);

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void keyPressEvent(QKeyEvent *event) override;
    void paintEvent(QPaintEvent *event) override;
};

/// A square icon that stays sharp when the window moves to a screen with
/// another scale.
class IconView : public QWidget
{
    Q_OBJECT

public:
    explicit IconView(int size, QWidget *parent = nullptr);

    void setIcon(const QIcon &icon);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    QIcon m_icon;
};

/// A label in one of the colour scheme's signal colours, such as the red for
/// problems.
class SignalLabel : public QLabel
{
    Q_OBJECT

public:
    explicit SignalLabel(KColorScheme::ForegroundRole role, QWidget *parent = nullptr);

    void setRole(KColorScheme::ForegroundRole role);

protected:
    void changeEvent(QEvent *event) override;

private:
    void updateColor();

    KColorScheme::ForegroundRole m_role;
};

/// A coloured background for things that belong together.
class Tile : public QFrame
{
    Q_OBJECT

public:
    enum class Shape {
        Box,   ///< rounded corners and a border
        Strip, ///< as wide as the window, with a line above it
    };

    Tile(Shape shape, KColorScheme::BackgroundRole role, QWidget *parent = nullptr);

    void setRole(KColorScheme::BackgroundRole role);

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    Shape m_shape;
    KColorScheme::BackgroundRole m_role;
};

/// "Something is going on": eight dots in a circle that light up one after the
/// other, as in the original. Painted in the palette's text colour.
class BusyDots : public QWidget
{
    Q_OBJECT

public:
    explicit BusyDots(int diameter, QWidget *parent = nullptr);

protected:
    void showEvent(QShowEvent *event) override;
    void hideEvent(QHideEvent *event) override;
    void timerEvent(QTimerEvent *event) override;
    void paintEvent(QPaintEvent *event) override;

private:
    QBasicTimer m_timer;
    QElapsedTimer m_running;
};

} // namespace vtoken
