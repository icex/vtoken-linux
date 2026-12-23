// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QLoggingCategory>

namespace vtoken {

/// For the messages of the user interface. The core writes everything whose
/// category starts with "vtoken" to the log file.
Q_DECLARE_LOGGING_CATEGORY(lcApp)

} // namespace vtoken
