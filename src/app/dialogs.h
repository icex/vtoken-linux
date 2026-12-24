// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

namespace vtoken {

/// Tells the user that something they asked for did not work. Does not wait for
/// an answer and does not block other windows: a program may need a code while
/// the message is still open.
void showError(const QString &message);

} // namespace vtoken
