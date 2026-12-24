// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

namespace vtoken::setup {

/// Whether a browser knows this installation of vTOKEN.
enum class State {
    NotConnected,
    Connected,
    Outdated,          ///< what is registered is gone or from another version
    OtherInstallation, ///< it knows another one, which is still there
    Incomplete,        ///< the app answers this browser from Snap, but not everything else is as it should be
};

/// What it means that this file is registered where ours should be.
State compare(const QString &registered, const QString &ours);

} // namespace vtoken::setup
