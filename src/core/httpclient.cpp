// SPDX-License-Identifier: GPL-3.0-or-later
#include "httpclient.h"

#include "log.h"
#include "secret.h"
#include "settings.h"
#include "vtoken_config.h"

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QSysInfo>

#include <memory>

namespace vtoken {

namespace {

/// The original sends a hash of the hardware's UUID, or says why it cannot.
QByteArray machineId()
{
    const QByteArray id = QSysInfo::machineUniqueId();
    if (id.isEmpty())
        return "error 1 No machine id found.";
    return "value " + QCryptographicHash::hash(id + "vtoken-linux", QCryptographicHash::Sha256).toHex();
}

QSslConfiguration tlsConfiguration(const QString &caFile)
{
    QSslConfiguration configuration = QSslConfiguration::defaultConfiguration();
    if (!caFile.isEmpty() && !configuration.addCaCertificates(caFile))
        qCWarning(lcCore, "CaFile from vtokenrc contains no certificate or cannot be read");
    return configuration;
}

/// Whether the server's answer arrived completely. Qt also calls it an error
/// when that answer has a status like 404.
bool isComplete(QNetworkReply::NetworkError error)
{
    return error == QNetworkReply::NoError
        || (error >= QNetworkReply::ContentAccessDenied && error != QNetworkReply::ProtocolFailure);
}

} // namespace

HttpClient::HttpClient(const Settings &settings, CoreOptions::Duration timeout)
    : m_userAgent("vToken-x64/" + settings.compatVersion().toLatin1() + " (Linux; x64) vtoken-linux/" VTOKEN_VERSION)
    , m_machineId(machineId())
    , m_timeout(timeout)
    , m_tls(tlsConfiguration(settings.caFile()))
{
}

void HttpClient::send(const HttpRequest &request, QObject *context, Callback done)
{
    const QString name = (request.method == HttpRequest::Get ? QStringLiteral("GET ") : QStringLiteral("POST "))
        + request.name;
    if (request.url.scheme() != QLatin1StringView("https")) {
        qCWarning(lcCore).noquote() << name << "not sent, the address is not https";
        QMetaObject::invokeMethod(context, [done] { done({}); }, Qt::QueuedConnection);
        return;
    }

    QNetworkRequest message(request.url);
    message.setSslConfiguration(m_tls);
    message.setAttribute(QNetworkRequest::Http2AllowedAttribute, false);
    message.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    message.setTransferTimeout(int(request.timeout.value_or(m_timeout).count()));
    message.setRawHeader("User-Agent", m_userAgent);
    message.setRawHeader("X-Machine-Id", m_machineId);
    const std::pair<const char *, QByteArray> headers[] = {
        {"Content-Type", request.contentType}, {"Accept", request.accept}, {"Authorization", request.authorization}};
    for (const auto &[header, value] : headers) {
        if (!value.isEmpty())
            message.setRawHeader(header, value);
    }
    if (request.closeConnection)
        message.setRawHeader("Connection", "close");

    // What is sent may contain a code. Qt's upload shares these bytes, so they
    // are overwritten there too as soon as the transfer is over.
    const auto body = std::make_shared<const Secret>(request.body);
    QNetworkReply *reply =
        request.method == HttpRequest::Get ? m_network.get(message) : m_network.post(message, body->bytes());
    reply->setParent(context); // so that the transfer ends together with it
    connect(reply, &QNetworkReply::sslErrors, reply, [name](const QList<QSslError> &errors) {
        for (const QSslError &error : errors)
            qCWarning(lcCore, "%s: TLS: %s", qUtf8Printable(name), qUtf8Printable(masked(error.errorString())));
    });

    ++m_transfers;
    connect(reply, &QObject::destroyed, this, [this] { --m_transfers; });
    QElapsedTimer clock;
    clock.start();
    connect(reply, &QNetworkReply::finished, context,
            [this, isLast = request.closeConnection, reply, clock, name, body, done = std::move(done)] {
        reply->setParent(nullptr);
        reply->deleteLater();
        // Unless the server announces that it closes the connection, Qt would
        // send the next call on it. This ends all transfers, so there may be no other.
        if (isLast && m_transfers == 1)
            m_network.clearConnectionCache();

        HttpAnswer answer;
        if (isComplete(reply->error())) {
            answer.status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
            answer.body = reply->readAll();
            QString line = QStringLiteral("%1: %2 in %3 ms").arg(name).arg(answer.status).arg(clock.elapsed());
            if (const int kind = answer.status / 100; kind == 3)
                line += QStringLiteral(", ") + loggableAddress(QUrl::fromEncoded(reply->rawHeader("Location")));
            else if (kind != 2)
                line += QStringLiteral(", ") + loggable(answer.body);
            qCInfo(lcCore, "%s", qUtf8Printable(line));
        } else {
            qCWarning(lcCore, "%s: no answer after %lld ms, %s", qUtf8Printable(name), clock.elapsed(),
                      qUtf8Printable(masked(reply->errorString())));
        }
        done(std::move(answer));
    });
}

void HttpClient::forgetCookies()
{
    m_network.setCookieJar(new QNetworkCookieJar);
}

} // namespace vtoken
