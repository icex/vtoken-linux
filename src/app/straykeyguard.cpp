// SPDX-License-Identifier: GPL-3.0-or-later
#include "straykeyguard.h"

#include <QKeyEvent>
#include <QWidget>
#include <QWindow>

namespace vtoken {

StrayKeyGuard::StrayKeyGuard(QWidget *window)
    : QObject(window)
    , m_window(window)
{
}

void StrayKeyGuard::restart()
{
    // All keys pass through the QWindow on their way to the focused widget.
    m_window->winId(); // creates it if the window has never been shown
    m_window->windowHandle()->installEventFilter(this);
    m_sinceRestart.start();
}

bool StrayKeyGuard::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::KeyPress) {
        const auto *press = static_cast<QKeyEvent *>(event);
        const bool answers = press->key() == Qt::Key_Return || press->key() == Qt::Key_Enter
            || press->key() == Qt::Key_Space;
        if (answers && (press->isAutoRepeat() || !m_sinceRestart.hasExpired(Delay.count())))
            return true;
    }
    return QObject::eventFilter(watched, event);
}

} // namespace vtoken
