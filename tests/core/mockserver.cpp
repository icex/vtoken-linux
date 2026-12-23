// SPDX-License-Identifier: GPL-3.0-or-later
#include "mockserver.h"

#include "sandbox.h"

#include <QCryptographicHash>
#include <QEventLoop>
#include <QJsonDocument>
#include <QNetworkReply>
#include <QSslConfiguration>

#include <memory>

namespace vtoken {

MockServer::MockServer()
{
    m_process.setProcessChannelMode(QProcess::ForwardedErrorChannel);
    m_process.start(QStringLiteral(TEST_PYTHON), {QStringLiteral(TEST_MOCK), QStringLiteral("--pki"), m_pki.path()});
    while (m_process.state() != QProcess::NotRunning && !m_process.canReadLine())
        m_process.waitForReadyRead(-1);
    m_root = QJsonDocument::fromJson(m_process.readLine()).object().value(QLatin1StringView("root")).toString();
    if (m_root.isEmpty())
        qFatal("The mock server does not start");
}

MockServer::~MockServer()
{
    m_process.terminate();
    m_process.waitForFinished();
}

QByteArray MockServer::keyId(const char *certificate) const
{
    const QByteArray der = Sandbox::read(m_pki.filePath(QLatin1StringView(certificate) + QStringLiteral(".der")));
    return QCryptographicHash::hash(der, QCryptographicHash::Sha256);
}

QByteArray MockServer::request(const QString &path, const QByteArray *body)
{
    QNetworkRequest message(QUrl(m_root + QStringLiteral("/_test/") + path));
    QSslConfiguration tls = QSslConfiguration::defaultConfiguration();
    tls.addCaCertificates(caFile());
    message.setSslConfiguration(tls);
    message.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    const std::unique_ptr<QNetworkReply> reply(body ? m_network.post(message, *body) : m_network.get(message));
    QEventLoop loop;
    connect(reply.get(), &QNetworkReply::finished, &loop, &QEventLoop::quit);
    loop.exec();
    if (reply->error() != QNetworkReply::NoError)
        qFatal("The mock server does not obey: %s", qPrintable(reply->errorString()));
    return reply->readAll();
}

void MockServer::configure(const QJsonObject &changes)
{
    const QByteArray body = QJsonDocument(changes).toJson();
    request(QStringLiteral("config"), &body);
}

void MockServer::command(const char *name)
{
    const QByteArray body;
    request(QLatin1StringView(name), &body);
}

int MockServer::count(const char *call)
{
    const QJsonObject state = QJsonDocument::fromJson(request(QStringLiteral("state"))).object();
    return state.value(QLatin1StringView("counters")).toObject().value(QLatin1StringView(call)).toInt();
}

QStringList MockServer::violations()
{
    QStringList violations;
    const QJsonArray log = QJsonDocument::fromJson(request(QStringLiteral("log"))).array();
    for (const QJsonValue &entry : log) {
        if (const QString violation = entry[QLatin1StringView("violation")].toString(); !violation.isEmpty())
            violations.append(entry[QLatin1StringView("path")].toString() + QStringLiteral(": ") + violation);
    }
    return violations;
}

} // namespace vtoken
