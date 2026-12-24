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
#include <QStandardPaths>
#include <QString>

#include <cerrno>
#include <fcntl.h>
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

/// Where the AppImage that this program is in is mounted, or empty. The variable alone
/// does not say so: whatever is started from another AppImage, such as a terminal, has
/// it as well.
inline QString mountPoint()
{
    const QString appDir = QFileInfo(qEnvironmentVariable("APPDIR")).canonicalFilePath();
    const bool isInside = !appDir.isEmpty() && prefix().startsWith(appDir + QLatin1Char('/'));
    return isInside ? appDir : QString();
}

/// The file of that AppImage, or empty.
inline QString appImage()
{
    return mountPoint().isEmpty() ? QString() : qEnvironmentVariable("APPIMAGE");
}

/// What starts the app, also after the next login. An AppImage is mounted in
/// another place then.
inline QString launcher()
{
    const QString image = appImage();
    return image.isEmpty() ? program(QStringLiteral("vtoken")) : image;
}

/// Of this user, such as ~/.local/share/vtoken. Need not exist yet.
inline QString dataDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation) + QStringLiteral("/vtoken");
}

inline QString runtimeBase()
{
    const QString base = qEnvironmentVariable("XDG_RUNTIME_DIR");
    return base.isEmpty() ? QStringLiteral("/run/user/%1").arg(getuid()) : base;
}

/// Returns `dir`, which is created if needed. Empty if it cannot be had as a
/// private directory of this user.
inline QString privateDir(const QString &dir)
{
    const QByteArray native = QFile::encodeName(dir);
    if (mkdir(native.constData(), 0700) != 0 && errno != EEXIST)
        return {};
    // By descriptor, so that nobody can put a link in its place in between.
    const int directory = open(native.constData(), O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (directory < 0)
        return {};
    struct stat info;
    const bool isPrivate = fstat(directory, &info) == 0 && info.st_uid == getuid()
        && ((info.st_mode & 077) == 0 || fchmod(directory, 0700) == 0);
    close(directory);
    return isPrivate ? dir : QString();
}

/// $XDG_RUNTIME_DIR/vtoken, or empty like privateDir().
inline QString runtimeDir()
{
    return privateDir(runtimeBase() + QStringLiteral("/" VTK_SOCKET_DIR));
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
