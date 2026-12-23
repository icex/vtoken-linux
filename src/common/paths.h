// SPDX-License-Identifier: GPL-3.0-or-later
//
// Where the parts of an installation find each other. QtCore only.
#pragma once

#include "vtoken_config.h"
#include "vtoken_ipc.h"

#include <QByteArray>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QString>

#include <cerrno>
#include <sys/stat.h>
#include <unistd.h>

namespace vtoken::paths {

/// The installation prefix, such as ~/.local or /usr, worked out from where
/// the running program is. VTOKEN_PREFIX overrides it, for programs started
/// from the build tree.
inline QString prefix()
{
    if (const QByteArray forced = qgetenv("VTOKEN_PREFIX"); !forced.isEmpty())
        return QDir::cleanPath(QFile::decodeName(forced));
    const QString dir = QFileInfo(QFile::symLinkTarget(QStringLiteral("/proc/self/exe"))).path();
    for (const auto relative : {QLatin1StringView("/" VTOKEN_REL_LIBDIR), QLatin1StringView("/" VTOKEN_REL_BINDIR)}) {
        if (dir.endsWith(relative))
            return dir.chopped(relative.size());
    }
    return QDir::cleanPath(dir + QStringLiteral("/.."));
}

/// One of vtoken, vtoken-sign, vtoken-setup.
inline QString program(const QString &name)
{
    return prefix() + QStringLiteral("/" VTOKEN_REL_BINDIR "/") + name;
}

inline QString module()
{
    return prefix() + QStringLiteral("/" VTOKEN_REL_LIBDIR "/" VTOKEN_MODULE_FILE);
}

inline QString browserHost()
{
    return prefix() + QStringLiteral("/" VTOKEN_REL_LIBDIR "/vtoken-browser-host");
}

inline QString data(const QString &name)
{
    return prefix() + QStringLiteral("/" VTOKEN_REL_DATADIR "/") + name;
}

/// $XDG_RUNTIME_DIR/vtoken, created if needed. Empty if it cannot be had as a
/// private directory of this user.
inline QString runtimeDir()
{
    QString base = qEnvironmentVariable("XDG_RUNTIME_DIR");
    if (base.isEmpty())
        base = QStringLiteral("/run/user/%1").arg(getuid());
    const QString dir = base + QStringLiteral("/" VTK_SOCKET_DIR);
    const QByteArray native = QFile::encodeName(dir);
    if (mkdir(native.constData(), 0700) != 0 && errno != EEXIST)
        return {};
    struct stat info;
    if (lstat(native.constData(), &info) != 0 || !S_ISDIR(info.st_mode) || info.st_uid != getuid())
        return {};
    if ((info.st_mode & 077) != 0 && chmod(native.constData(), 0700) != 0)
        return {};
    return dir;
}

/// Empty if there is no usable runtime directory.
inline QString socketPath()
{
    if (const QString forced = qEnvironmentVariable(VTK_SOCKET_ENV); !forced.isEmpty())
        return forced;
    const QString dir = runtimeDir();
    return dir.isEmpty() ? QString() : dir + QStringLiteral("/" VTK_SOCKET_NAME);
}

} // namespace vtoken::paths
