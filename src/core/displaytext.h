// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

namespace vtoken {

/// Text from another program or from a certificate, safe to show: one line,
/// without control and bidirectional characters, and at most `limit` long. The
/// middle is left out, because a file name's end matters as much as its start.
QString displayText(const QString &raw, qsizetype limit = 80);

} // namespace vtoken
