// SPDX-License-Identifier: GPL-3.0-or-later
#include "oddserver.h"

#include "sandbox.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QSslCertificate>
#include <QSslConfiguration>
#include <QSslKey>
#include <QSslSocket>
#include <QTimer>

#include <algorithm>

namespace vtoken {

using namespace Qt::StringLiterals;

namespace {

QByteArray json(const QJsonObject &object)
{
    return QJsonDocument(object).toJson(QJsonDocument::Compact);
}

/// The first part of the path that is not just a directory name.
QString callIn(const QByteArray &requestLine)
{
    static const QStringList calls = {u"appConfig"_s,     u"CheckVersion"_s, u"device"_s,     u"token"_s,
                                      u"certificates"_s,  u"CreateSession"_s, u"uploadjson"_s, u"signingParams"_s,
                                      u"authorize"_s,     u"download"_s,      u"paperlessfilessign/sign"_s,
                                      u"paperlessfilessign/resendAuthorizationCode"_s};
    for (const QString &call : calls) {
        if (requestLine.contains('/' + call.toLatin1()))
            return call.section(u'/', -1);
    }
    return QString::fromLatin1(requestLine);
}

} // namespace

OddServer::OddServer(const QString &pki)
    : m_pki(pki)
{
    QSslConfiguration tls = QSslConfiguration::defaultConfiguration();
    tls.setLocalCertificate(QSslCertificate(Sandbox::read(pki + u"/tls.pem"_s)));
    tls.setPrivateKey(QSslKey(Sandbox::read(pki + u"/tls.key"_s), QSsl::Rsa));
    m_server.setSslConfiguration(tls);
    if (!m_server.listen(QHostAddress::LocalHost))
        qFatal("The odd server cannot listen");
    connect(&m_server, &QTcpServer::pendingConnectionAvailable, this, [this] {
        while (QTcpSocket *connection = m_server.nextPendingConnection()) {
            connection->setProperty("number", ++m_connections);
            connect(connection, &QTcpSocket::readyRead, this, [this, connection] { serve(connection); });
            connect(connection, &QTcpSocket::disconnected, connection, &QObject::deleteLater);
            serve(connection);
        }
    });
}

QString OddServer::root() const
{
    return u"https://127.0.0.1:%1"_s.arg(m_server.serverPort());
}

int OddServer::count(const QString &call) const
{
    return int(std::ranges::count(requests, call, &Request::call));
}

OddServer::Request OddServer::last(const QString &call) const
{
    const auto found = std::find_if(requests.crbegin(), requests.crend(),
                                    [&call](const Request &request) { return request.call == call; });
    return found == requests.crend() ? Request() : *found;
}

void OddServer::answer(const QString &call, const QJsonObject &body)
{
    answer(call, {Answer{.body = json(body)}});
}

QJsonObject OddServer::usual(const QString &call) const
{
    if (call == u"appConfig")
        return {{u"apiUrl"_s, root() + u"/api-server"_s}, {u"authorizationServerUrl"_s, root() + u"/auth-server/"_s}};
    if (call == u"device") {
        return {{u"device_code"_s, u"the device/code+"_s},
                {u"user_code"_s, u"1111-2222-3333"_s},
                {u"verification_uri"_s, root() + u"/approve"_s},
                {u"expires_in"_s, 600}};
    }
    if (call == u"token") {
        const QByteArray claims = json({{u"base_uri"_s, root()}, {u"issued_for"_s, u"the-account"_s}});
        const QByteArray token = "head." + claims.toBase64(QByteArray::Base64UrlEncoding) + ".tail";
        return {{u"access_token"_s, QString::fromLatin1(token)}, {u"expires_in"_s, 3600}};
    }
    if (call == u"signingParams")
        return {{u"authorizationMechanism"_s, u"TOTP"_s}};

    QJsonObject response;
    if (call == u"CheckVersion") {
        response = {{u"upgrade"_s, u"no"_s}};
    } else if (call == u"certificates") {
        const QByteArray der = Sandbox::read(m_pki + u"/user.der"_s);
        const QJsonObject certificate = {{u"value"_s, QString::fromLatin1(der.toBase64())}};
        response = {{u"certificates"_s, QJsonArray{certificate}}};
    } else if (call == u"CreateSession") {
        response = {{u"signingSessionId"_s, u"the/session"_s}};
    } else if (call == u"uploadjson") {
        response = {{u"fileId"_s, u"the/file"_s}};
    } else if (call == u"authorize") {
        response = {{u"authorizationSucceded"_s, true}};
    }
    return {{u"response"_s, response}};
}

OddServer::Answer OddServer::answerTo(const Request &request)
{
    if (auto prepared = m_answers.find(request.call); prepared != m_answers.end())
        return prepared->size() > 1 ? prepared->takeFirst() : prepared->first();
    if (request.call == u"download")
        return {.body = QByteArray(256, '\0')};
    return {.body = json(usual(request.call))};
}

void OddServer::serve(QTcpSocket *connection)
{
    const QByteArray received = connection->peek(connection->bytesAvailable());
    const qsizetype headEnd = received.indexOf("\r\n\r\n");
    if (headEnd < 0)
        return;
    Request request;
    QList<QByteArray> lines = received.first(headEnd).split('\n');
    request.line = lines.takeFirst().trimmed();
    request.call = callIn(request.line);
    for (const QByteArray &line : std::as_const(lines)) {
        const qsizetype colon = line.indexOf(':');
        request.headers.insert(line.first(colon).toLower(), line.sliced(colon + 1).trimmed());
    }
    const qsizetype size = headEnd + 4 + request.headers.value("content-length").toLongLong();
    if (received.size() < size)
        return;
    request.body = connection->read(size).sliced(headEnd + 4);
    request.connection = connection->property("number").toInt();
    requests.append(request);

    const Answer answer = answerTo(request);
    if (answer.cutAfter == 0) {
        connection->abort();
        return;
    }
    const bool isLast = answer.cutAfter > 0 || request.headers.value("connection").toLower() == "close";
    QTimer::singleShot(answer.delay, connection, [connection, answer, isLast] {
        connection->write("HTTP/1.1 " + QByteArray::number(answer.status) + " Whatever\r\nContent-Length: "
                          + QByteArray::number(answer.body.size()) + "\r\n"
                          + (answer.header.isEmpty() ? QByteArray() : answer.header + "\r\n") + "\r\n"
                          + answer.body.first(answer.cutAfter < 0 ? answer.body.size() : answer.cutAfter));
        if (isLast)
            connection->disconnectFromHost();
    });
}

} // namespace vtoken
