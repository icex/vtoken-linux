// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QLoggingCategory>

namespace vtoken::sign {

/// Documents, names and passwords are never logged.
Q_DECLARE_LOGGING_CATEGORY(signLog)

/// What libmicrohttpd and Poppler have to say. Poppler comments on every
/// blemish of a document, so this is off unless asked for.
Q_DECLARE_LOGGING_CATEGORY(libraryLog)

} // namespace vtoken::sign
