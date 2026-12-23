// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "http.h"

namespace vtoken::sign {

/// A file of the page, from the program's resources: "/" is index.html.
/// Throws errors::notFound.
HttpResponse webFile(const QString &path);

} // namespace vtoken::sign
