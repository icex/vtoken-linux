// SPDX-License-Identifier: GPL-3.0-or-later
//
// Registers the PKCS#11 module, a file, in an NSS database, which is a directory.
// Each Firefox profile is one; Chromium-based browsers share one per user.
#pragma once

#include "state.h"

#include <QString>

namespace vtoken::setup::nssdatabase {

State state(const QString &directory, const QString &module);

/// Creates the database if there is none.
void connect(const QString &directory, const QString &module);

void disconnect(const QString &directory);

} // namespace vtoken::setup::nssdatabase
