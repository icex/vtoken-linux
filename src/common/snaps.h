// SPDX-License-Identifier: GPL-3.0-or-later
//
// Browsers from the Snap store, which is where Ubuntu has Firefox and Chromium
// from. AppArmor lets them neither load the module from where it is installed nor
// reach the app's socket. But each has a folder in the home directory and a runtime
// directory of its own. So it gets a copy of the module in the one and a socket of
// the app in the other, where the module looks for it anyway. The app answers there only
// if the user has connected the browser. QtCore only.
#pragma once

#include "paths.h"

namespace vtoken::snaps {

struct Snap {
    const char *package;
    const char *browser;
    bool isChromium;
};

inline constexpr Snap browsers[] = {
    {"brave", "Brave", true},
    {"chromium", "Chromium", true},
    {"opera", "Opera", true},
    {"firefox", "Firefox", false},
};

/// Whether this computer has snaps at all.
inline bool areInUse()
{
    return QFileInfo::exists(QStringLiteral("/var/lib/snapd"))
        || QFileInfo::exists(QDir::homePath() + QStringLiteral("/snap"));
}

/// Exists as soon as the browser has run.
inline QString folder(const Snap &snap)
{
    return QDir::homePath() + QStringLiteral("/snap/") + QLatin1StringView(snap.package);
}

/// "common" stays the same when the browser is updated.
inline QString module(const Snap &snap)
{
    return folder(snap) + QStringLiteral("/common/vtoken/" VTOKEN_MODULE_FILE);
}

/// An empty file that vtoken-setup makes when the user connects the browser. Outside of its
/// folder, or it could connect itself.
inline QString record(const Snap &snap)
{
    return paths::dataDir() + QStringLiteral("/snap.") + QLatin1StringView(snap.package);
}

inline bool isConnected(const Snap &snap)
{
    return QFileInfo::exists(record(snap));
}

/// Creates the directory if needed. Empty if it cannot be had.
inline QString socketPath(const Snap &snap)
{
    const QString own = paths::privateDir(paths::runtimeBase() + QStringLiteral("/snap.") + QLatin1StringView(snap.package));
    const QString dir = own.isEmpty() ? QString() : paths::privateDir(own + QStringLiteral("/" VTK_SOCKET_DIR));
    return dir.isEmpty() ? QString() : dir + QStringLiteral("/" VTK_SOCKET_NAME);
}

} // namespace vtoken::snaps
