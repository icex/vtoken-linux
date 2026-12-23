// SPDX-License-Identifier: GPL-3.0-or-later
//
// Native messaging manifests: small JSON files through which a Chromium-based
// browser finds vtoken-browser-host and learns which extension may start it.
#pragma once

#include "state.h"

#include <QString>

namespace vtoken::setup::hostmanifest {

/// The name such a file must have.
QString fileName();

State state(const QString &file);
void connect(const QString &file);
void disconnect(const QString &file);

} // namespace vtoken::setup::hostmanifest
