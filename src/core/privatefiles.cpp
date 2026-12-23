// SPDX-License-Identifier: GPL-3.0-or-later
#include "privatefiles.h"

#include "log.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <sys/stat.h>

namespace vtoken {

QString privateDirectory(const QString &base)
{
    const QString path = base + QStringLiteral("/vtoken");
    QDir().mkpath(base);
    mkdir(QFile::encodeName(path).constData(), 0700);
    return path;
}

bool writePrivateFile(const QString &path, const QByteArray &content)
{
    QSaveFile file(path);
    // The mode is set before there is anything to read.
    const bool written = file.open(QIODevice::WriteOnly)
        && file.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)
        && file.write(content) == content.size() && file.commit();
    if (!written)
        qCWarning(lcCore).noquote() << QFileInfo(path).fileName() << "cannot be written:" << file.errorString();
    return written;
}

} // namespace vtoken
