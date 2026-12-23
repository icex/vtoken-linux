// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

namespace vtoken {

/// Call first thing in main(). Turns off core dumps, which could contain the
/// access token, and starts the log file.
void prepareProcess();

QString logFilePath();

} // namespace vtoken
