// SPDX-License-Identifier: GPL-3.0-or-later
#include "contentsize.h"

#include <QEvent>
#include <QLayout>
#include <QWidget>

namespace vtoken {

namespace {

/// QLayout::SetFixedSize does the work, but on Wayland that is not all: when
/// the window changes its size just as KWin tells it something else, such as
/// that it is active now, KWin's message still has the old size in it, and Qt
/// goes back to that in spite of the limits. This insists.
class SizeKeeper : public QObject
{
public:
    explicit SizeKeeper(QWidget *window)
        : QObject(window)
        , m_window(window)
    {
        window->installEventFilter(this);
    }

    bool eventFilter(QObject *watched, QEvent *event) override
    {
        if (event->type() == QEvent::Resize && !hasRightSize())
            QMetaObject::invokeMethod(this, &SizeKeeper::restoreSize, Qt::QueuedConnection);
        return QObject::eventFilter(watched, event);
    }

private:
    bool hasRightSize() const { return m_window->size() == m_window->layout()->totalSizeHint(); }
    void restoreSize() { m_window->resize(m_window->layout()->totalSizeHint()); }

    QWidget *m_window;
};

} // namespace

void fitToContent(QWidget *window)
{
    window->layout()->setSizeConstraint(QLayout::SetFixedSize);
    new SizeKeeper(window);
}

} // namespace vtoken
