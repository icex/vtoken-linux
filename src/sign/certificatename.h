// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

namespace vtoken::sign {

/// A name from a certificate as it is meant. In what NSS returns, there is a
/// backslash in front of every quotation mark and every backslash.
QString withoutEscapes(QString nssName);

} // namespace vtoken::sign
