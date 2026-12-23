// SPDX-License-Identifier: GPL-3.0-or-later
//
// The log file, for vtoken and vtoken-sign.
#pragma once

#include <QString>

namespace vtoken {

/// From now on all messages go to the log file, and warnings to stderr or the
/// system's journal as well. Also turns off core dumps: an image of the memory
/// could contain the access token, documents or passwords.
void startLog();

QString logFilePath();

} // namespace vtoken
