// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QUrl>

namespace vtoken {

/// Opens a page or file in the user's program for it, or says that this failed.
void openPage(const QUrl &url);

} // namespace vtoken
