// SPDX-License-Identifier: GPL-3.0-or-later
//
// Whether the desktop starts vTOKEN at login.
#pragma once

namespace vtoken::setup::autostart {

/// False as well if another installation of vTOKEN is started.
bool isOn();
void turnOn();
/// Returns false if it left things as they are, because another installation
/// is started that is still there.
bool turnOff();

} // namespace vtoken::setup::autostart
