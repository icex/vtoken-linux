// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the windows share about the app itself.
#pragma once

#include "language.h"

#include <QIcon>
#include <QUrl>

namespace vtoken {

/// The app's icon. In a development tree it may not be installed yet.
inline QIcon appIcon()
{
    return QIcon::fromTheme(QStringLiteral("vtoken"), QIcon::fromTheme(QStringLiteral("secure-card")));
}

namespace links {

/// Our step-by-step guide, which there is in Romanian and in English.
inline QUrl manual()
{
    const QLatin1StringView file(language::current() == QLatin1StringView("ro") ? "ghid.md" : "guide.md");
    return QUrl(QStringLiteral("https://github.com/icex/vtoken-linux/blob/main/docs/") + file);
}

} // namespace links

} // namespace vtoken
