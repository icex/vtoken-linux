// SPDX-License-Identifier: GPL-3.0-or-later
#include "files.h"

#include "displaytext.h"
#include "snapfolder.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

namespace vtoken::setup {
namespace {

QString printableLines(QStringList lines)
{
    for (QString &line : lines)
        line = printable(line);
    return lines.join(QLatin1Char('\n'));
}

} // namespace

QString printable(const QString &text)
{
    return displayText(text, 10'000); // the longest path has 4096 bytes
}

Failure::Failure(const QStringList &reasons)
    : std::runtime_error(printableLines(reasons).toStdString())
{
}

bool exists(const QString &path)
{
    return snapfolder::contains(path) ? snapfolder::exists(path) : QFile::exists(path);
}

QByteArray readFile(const QString &path)
{
    if (snapfolder::contains(path))
        return snapfolder::read(path);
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
    if (snapfolder::contains(path))
        return snapfolder::write(path, content);
    QSaveFile file(path);
    if (!file.open(QIODevice::WriteOnly) || file.write(content) != content.size() || !file.commit())
        throw Failure(QStringLiteral("Cannot write %1: %2").arg(path, file.errorString()));
}

void makeDirectory(const QString &path)
{
    if (snapfolder::contains(path))
        return snapfolder::makeDirectory(path);
    if (!QDir().mkpath(path))
        throw Failure(QStringLiteral("Cannot create the directory %1").arg(path));
}

void removeFile(const QString &path)
{
    if (snapfolder::contains(path))
        return snapfolder::remove(path);
    QFile file(path);
    if (file.exists() && !file.remove())
        throw Failure(QStringLiteral("Cannot remove %1: %2").arg(path, file.errorString()));
    QDir().rmdir(QFileInfo(path).path());
}

} // namespace vtoken::setup
