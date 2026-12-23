// SPDX-License-Identifier: GPL-3.0-or-later
#include "certificatefiles.h"

#include "log.h"
#include "privatefiles.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QStandardPaths>

#include <optional>

namespace vtoken::certificatefiles {

namespace {

QString listPath()
{
    return privateDirectory(QStandardPaths::writableLocation(QStandardPaths::GenericDataLocation))
        + QStringLiteral("/certificates.json");
}

QDir issuerDirectory()
{
    const QString cache = privateDirectory(QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation));
    return QDir(cache + QStringLiteral("/issuers"));
}

/// Nothing, with a line in the log, if the file does not contain what it should.
std::optional<X509Certificate> parse(const QByteArray &der, const QString &fileName)
{
    const auto certificate = X509Certificate::parse(der);
    if (!certificate)
        qCWarning(lcCore).noquote() << fileName << "is damaged and gets ignored: not a certificate";
    return certificate;
}

} // namespace

QList<X509Certificate> load()
{
    QFile file(listPath());
    const QString name = QFileInfo(file).fileName();
    if (!file.exists())
        return {};
    if (!file.open(QIODevice::ReadOnly)) {
        qCWarning(lcCore).noquote() << name << "cannot be read:" << file.errorString();
        return {};
    }
    const QJsonObject content = QJsonDocument::fromJson(file.readAll()).object();
    const QJsonValue entries = content.value(QLatin1StringView("certificates"));
    if (!entries.isArray()) {
        qCWarning(lcCore).noquote() << name << "is damaged and gets ignored: no list of certificates";
        return {};
    }
    QList<X509Certificate> certificates;
    const QJsonArray encoded = entries.toArray();
    for (const QJsonValue &entry : encoded) {
        const auto certificate = parse(QByteArray::fromBase64(entry.toString().toLatin1()), name);
        if (!certificate)
            return {};
        certificates.append(*certificate);
    }
    return certificates;
}

void save(const QList<X509Certificate> &certificates)
{
    QJsonArray encoded;
    for (const X509Certificate &certificate : certificates)
        encoded.append(QString::fromLatin1(certificate.der.toBase64()));
    writePrivateFile(listPath(), QJsonDocument(QJsonObject{{QStringLiteral("certificates"), encoded}}).toJson());
}

QList<X509Certificate> loadIssuers()
{
    QList<X509Certificate> issuers;
    const QDir directory = issuerDirectory();
    const QStringList names = directory.entryList({QStringLiteral("*.der")}, QDir::Files);
    for (const QString &name : names) {
        QFile file(directory.filePath(name));
        if (!file.open(QIODevice::ReadOnly)) {
            qCWarning(lcCore).noquote() << name << "cannot be read:" << file.errorString();
            continue;
        }
        if (const auto issuer = parse(file.readAll(), name))
            issuers.append(*issuer);
    }
    return issuers;
}

void saveIssuer(const X509Certificate &issuer)
{
    const QDir directory = issuerDirectory();
    if (!directory.mkpath(QStringLiteral(".")))
        qCWarning(lcCore, "The directory for issuer certificates cannot be created");
    const QString name = QString::fromLatin1(issuer.id.toHex()) + QStringLiteral(".der");
    writePrivateFile(directory.filePath(name), issuer.der);
}

void removeAll()
{
    QFile list(listPath());
    if (list.exists() && !list.remove())
        qCWarning(lcCore).noquote() << "certificates.json cannot be deleted:" << list.errorString();
    if (!issuerDirectory().removeRecursively())
        qCWarning(lcCore, "The issuer certificates cannot be deleted");
}

} // namespace vtoken::certificatefiles
