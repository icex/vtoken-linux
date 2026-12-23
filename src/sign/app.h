// SPDX-License-Identifier: GPL-3.0-or-later
//
// The vtoken app, as far as the signing page has to know about it.
#pragma once

#include <QString>

namespace vtoken::sign {

enum class AppState {
    NotRunning, ///< nobody answers
    SignedOut,  ///< there are no certificates
    Ready,
};

/// Takes no longer than the app needs to answer, two seconds at most.
AppState askApp();

/// Runs "vtoken <option>", which goes to the running app if there is one.
bool startApp(const QString &option);

} // namespace vtoken::sign
