// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QElapsedTimer>
#include <QObject>

#include <chrono>

class QWidget;

namespace vtoken {

/// Keeps keys that were meant for another program from pressing our buttons.
///
/// Our windows appear by themselves and take the keyboard while the user may be
/// in the middle of typing somewhere else. Return or Space would then answer a
/// question that nobody has read yet. So both are ignored for a second after
/// the question has appeared, as browsers do in their permission prompts, and
/// also while they repeat because the key is being held down.
class StrayKeyGuard : public QObject
{
    Q_OBJECT

public:
    static constexpr std::chrono::milliseconds Delay{1000};

    explicit StrayKeyGuard(QWidget *window);

    /// Call when the window, or a new question in it, has just appeared.
    void restart();

protected:
    bool eventFilter(QObject *watched, QEvent *event) override;

private:
    QWidget *m_window;
    QElapsedTimer m_sinceRestart;
};

} // namespace vtoken
