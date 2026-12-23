// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace vtoken::setup {

/// Whether a browser knows this installation of vTOKEN.
enum class State {
    NotConnected,
    Connected,
    Outdated, ///< it knows another one: what is registered points to a different file
};

} // namespace vtoken::setup
