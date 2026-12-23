// SPDX-License-Identifier: GPL-3.0-or-later
#include "webfiles.h"

#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>

namespace vtoken::sign {

namespace {

QByteArray contentType(const QString &fileName)
{
    static const QHash<QString, QByteArray> types{
        {QStringLiteral("css"), "text/css; charset=utf-8"},
        {QStringLiteral("html"), "text/html; charset=utf-8"},
        {QStringLiteral("js"), "text/javascript; charset=utf-8"},
        {QStringLiteral("png"), "image/png"},
        {QStringLiteral("svg"), "image/svg+xml"},
        {QStringLiteral("woff2"), "font/woff2"},
    };
    return types.value(QFileInfo(fileName).suffix(), "application/octet-stream");
}

} // namespace

HttpResponse webFile(const QString &path)
{
    // Qt keeps resources of its own next to ours: no way out of /web.
    static const QRegularExpression plainPath(
        QRegularExpression::anchoredPattern(QStringLiteral("(/[A-Za-z0-9_-][A-Za-z0-9_.-]*)+")));
    const QString name = path == QStringLiteral("/") ? QStringLiteral("/index.html") : path;
    QFile file(QStringLiteral(":/web") + name);
    if (!plainPath.match(name).hasMatch() || !QFileInfo(file).isFile() || !file.open(QIODevice::ReadOnly))
        throw errors::notFound;
    return {200, contentType(name), file.readAll(), {}};
}

} // namespace vtoken::sign
