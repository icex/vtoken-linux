// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "coreoptions.h"

#include <QNetworkAccessManager>
#include <QObject>
#include <QSslConfiguration>
#include <QString>
#include <QUrl>

#include <functional>
#include <optional>

namespace vtoken {

class Settings;

struct HttpRequest {
    enum Method { Get, Post };
    Method method = Get;
    QUrl url;
    QString name; ///< for the log: the path, without ids
    QByteArray body; ///< may contain a code, so it is overwritten once it has been sent
    // Headers; an empty one is not sent.
    QByteArray contentType;
    QByteArray accept;
    QByteArray authorization;

    std::optional<CoreOptions::Duration> timeout; ///< if the usual one is too short
    /// For a call after which the user has something to do. By the time of the
    /// next one the connection may have died without anybody noticing.
    bool closeConnection = false;
};

struct HttpAnswer {
    /// 0 if there was no answer, or not all of it.
    int status = 0;
    QByteArray body;
};

/// Talks to webSIGN's servers the way the original app does: https only,
/// HTTP/1.1, no redirects, cookies in memory. Writes a line to the log for
/// every request.
class HttpClient : public QObject
{
    Q_OBJECT

public:
    using Callback = std::function<void(HttpAnswer)>;

    /// `timeout` is the time without a byte from the server.
    HttpClient(const Settings &settings, CoreOptions::Duration timeout);

    /// Calls back later, never from inside this function. If `context` is
    /// destroyed before that, the transfer ends and nobody is called.
    void send(const HttpRequest &request, QObject *context, Callback done);

    void forgetCookies();

private:
    const QByteArray m_userAgent;
    const QByteArray m_machineId;
    const CoreOptions::Duration m_timeout;
    int m_transfers = 0; ///< going on; outlives m_network, which ends them
    QNetworkAccessManager m_network;
    QSslConfiguration m_tls;
};

} // namespace vtoken
