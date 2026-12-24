// SPDX-License-Identifier: GPL-3.0-or-later
//
// The environment of programs that are not ours. QtCore only.
#pragma once

#include "paths.h"

#include <QProcessEnvironment>
#include <QStringList>

namespace vtoken {

/// Like our own, but without what an AppImage adds to it. A browser can outlive us, and
/// then anybody on this computer can put something where the AppImage was mounted.
inline QProcessEnvironment environmentForOthers()
{
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    const QString mountPoint = paths::mountPoint();
    if (mountPoint.isEmpty())
        return environment;

    // It may be known by another path as well, if there is a link in it.
    const QString appDir = QDir::cleanPath(environment.value(QStringLiteral("APPDIR")));
    const auto isMounted = [&](const QString &directory) {
        const QString path = QDir::cleanPath(directory) + QLatin1Char('/');
        return path.startsWith(mountPoint + QLatin1Char('/')) || path.startsWith(appDir + QLatin1Char('/'));
    };
    for (const QString &name : {QStringLiteral("PATH"), QStringLiteral("XDG_DATA_DIRS")}) {
        QStringList directories = environment.value(name).split(QLatin1Char(':'));
        if (directories.removeIf(isMounted) == 0)
            continue;
        environment.remove(name);
        if (const QString others = directories.join(QLatin1Char(':')); !others.isEmpty())
            environment.insert(name, others);
    }
    for (const char *name : {"APPDIR", "APPIMAGE", "ARGV0", "OWD"})
        environment.remove(QLatin1StringView(name));
    return environment;
}

} // namespace vtoken
