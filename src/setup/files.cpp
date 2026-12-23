// SPDX-License-Identifier: GPL-3.0-or-later
#include "files.h"

#include <QDir>
#include <QFile>
#include <QSaveFile>

namespace vtoken::setup {

QByteArray readFile(const QString &path)
{
    QFile file(path);
    QByteArray content;
    if (file.open(QIODevice::ReadOnly))
        content = file.readAll();
    // Half a file must not pass for the whole: callers write it back.
    if (file.error() != QFileDevice::NoError)
        throw Failure(QStringLiteral("Cannot read %1: %2").arg(path, file.errorString()));
    return content;
}

void writeFile(const QString &path, const QByteArray &content)
{
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size() || !file.commit())
        throw Failure(QStringLiteral("Cannot write %1: %2").arg(path, file.errorString()));
}

void makeDirectory(const QString &path)
{
    if (!QDir().mkpath(path))
        throw Failure(QStringLiteral("Cannot create the directory %1").arg(path));
}

} // namespace vtoken::setup
