// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

class QWidget;

namespace vtoken {

enum class Stay {
    Ordinary, ///< other windows may cover it later
    OnTop,    ///< above all other windows and on all desktops
};

/// Shows a window in front of all others and gives it the keyboard, even if
/// another program is being used.
///
/// Wayland does not let a program do that. KWin lets its scripts do it, so this
/// has KWin run a small script. Under another compositor the window appears like
/// any other new window.
///
/// The window's title must be unique among the windows of this program: KWin
/// recognises the window by it.
void bringToFront(QWidget *window, Stay stay);

} // namespace vtoken
