// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the windows share about the app itself.
#pragma once

#include <QIcon>
#include <QUrl>

namespace vtoken {

/// The app's icon. In a development tree it may not be installed yet.
inline QIcon appIcon()
{
    return QIcon::fromTheme(QStringLiteral("vtoken"), QIcon::fromTheme(QStringLiteral("secure-card")));
}

namespace links {

/// certSIGN's manual, for the Windows app. Signing in and the codes work the
/// same way here.
inline QUrl manual()
{
    return QUrl(QStringLiteral("https://www.certsign.ro/vToken/Paperless_vToken_User_Manual_W.pdf"));
}

inline QUrl webSign()
{
    return QUrl(QStringLiteral("https://websign.ro"));
}

} // namespace links

} // namespace vtoken
