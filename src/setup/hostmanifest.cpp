// SPDX-License-Identifier: GPL-3.0-or-later
#include "hostmanifest.h"

#include "extension_id.h"
#include "files.h"
#include "paths.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>

namespace vtoken::setup::hostmanifest {
namespace {

QJsonObject manifest()
{
    return {
        {QStringLiteral("name"), QStringLiteral(VTOKEN_NATIVE_HOST_NAME)},
        {QStringLiteral("description"), QStringLiteral("Signs PDF files with vTOKEN")},
        {QStringLiteral("path"), paths::browserHost()},
        {QStringLiteral("type"), QStringLiteral("stdio")},
        {QStringLiteral("allowed_origins"), QJsonArray{QStringLiteral(VTOKEN_EXTENSION_ORIGIN)}},
    };
}

} // namespace

QString fileName()
{
    return QStringLiteral(VTOKEN_NATIVE_HOST_NAME ".json");
}

State state(const QString &file)
{
    if (!QFile::exists(file))
        return State::NotConnected;
    const QJsonObject installed = QJsonDocument::fromJson(readFile(file)).object();
    if (installed == manifest())
        return State::Connected;
    const State host = compare(installed.value(QLatin1StringView("path")).toString(), paths::browserHost());
    return host == State::Connected ? State::Outdated : host;
}

void connect(const QString &file)
{
    if (!QFile::exists(paths::browserHost()))
        throw Failure(QStringLiteral("%1 is missing. Install vTOKEN again.").arg(paths::browserHost()));
    makeDirectory(QFileInfo(file).path());
    writeFile(file, QJsonDocument(manifest()).toJson());
}

void disconnect(const QString &file)
{
    QFile installed(file);
    if (installed.exists() && !installed.remove())
        throw Failure(QStringLiteral("Cannot remove %1: %2").arg(file, installed.errorString()));
}

} // namespace vtoken::setup::hostmanifest
