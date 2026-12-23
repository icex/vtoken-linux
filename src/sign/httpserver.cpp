// SPDX-License-Identifier: GPL-3.0-or-later
#include "httpserver.h"

#include "logging.h"
#include "peer.h"

#include <QJsonDocument>
#include <QJsonObject>

#include <arpa/inet.h>
#include <cstdarg>
#include <cstdio>
#include <memory>
#include <stdexcept>
#include <sys/socket.h>
#include <system_error>
#include <unistd.h>

namespace vtoken::sign {

namespace {

constexpr unsigned int MaxConnections = 64;
constexpr unsigned int IdleConnectionSeconds = 60;
constexpr size_t ConnectionMemory = 128 * 1024;

constexpr std::pair<const char *, const char *> protectiveHeaders[] = {
    {"Content-Security-Policy",
     "default-src 'none'; script-src 'self'; style-src 'self'; img-src 'self' blob:; connect-src 'self'; "
     "font-src 'self'; base-uri 'none'; form-action 'none'; frame-ancestors 'none'"},
    {"X-Content-Type-Options", "nosniff"},
    {"Referrer-Policy", "no-referrer"},
    {"Cross-Origin-Opener-Policy", "same-origin"},
    {"Cross-Origin-Resource-Policy", "same-origin"},
    {"Cache-Control", "no-store"},
};

void forwardLibraryLog(void *, const char *format, va_list arguments)
{
    char line[512];
    std::vsnprintf(line, sizeof line, format, arguments);
    qCDebug(libraryLog, "libmicrohttpd: %s", qPrintable(QString::fromUtf8(line).trimmed()));
}

MHD_Result addHeader(void *headers, MHD_ValueKind, const char *name, size_t nameSize, const char *value,
                     size_t valueSize)
{
    static_cast<QMultiHash<QByteArray, QByteArray> *>(headers)->insert(
        QByteArray(name, qsizetype(nameSize)).toLower(), QByteArray(value, qsizetype(valueSize)));
    return MHD_YES;
}

MHD_Result addQueryItem(void *query, MHD_ValueKind, const char *name, size_t nameSize, const char *value,
                        size_t valueSize)
{
    static_cast<QHash<QString, QString> *>(query)->insert(QString::fromUtf8(name, qsizetype(nameSize)),
                                                          QString::fromUtf8(value, qsizetype(valueSize)));
    return MHD_YES;
}

MHD_Result send(MHD_Connection *connection, const HttpResponse &response)
{
    // The response shares the bytes instead of copying them; this keeps them
    // alive until libmicrohttpd has sent them.
    auto body = std::make_unique<QByteArray>(response.body);
    const std::unique_ptr<MHD_Response, decltype(&MHD_destroy_response)> message(
        MHD_create_response_from_buffer_with_free_callback_cls(
            size_t(body->size()), body->constData(), [](void *bytes) { delete static_cast<QByteArray *>(bytes); },
            body.get()),
        &MHD_destroy_response);
    if (!message)
        return MHD_NO;
    body.release();

    for (const auto &[name, value] : protectiveHeaders)
        MHD_add_response_header(message.get(), name, value);
    if (!response.contentType.isEmpty())
        MHD_add_response_header(message.get(), "Content-Type", response.contentType.constData());
    if (!response.contentDisposition.isEmpty())
        MHD_add_response_header(message.get(), "Content-Disposition", response.contentDisposition.constData());
    return MHD_queue_response(connection, unsigned(response.status), message.get());
}

sockaddr_in loopback(quint16 port)
{
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    address.sin_port = htons(port);
    return address;
}

HttpResponse errorResponse(const HttpError &error)
{
    const QJsonObject body{{QStringLiteral("error"), QLatin1StringView(error.code)}};
    return {error.status, "application/json", QJsonDocument(body).toJson(QJsonDocument::Compact), {}};
}

} // namespace

struct HttpServer::Exchange {
    HttpRequest request;
    qsizetype bodyLimit = 0;
    bool bodyTooLarge = false;
};

LoopbackPort::LoopbackPort() : m_socket(socket(AF_INET, SOCK_STREAM | SOCK_CLOEXEC, 0))
{
    sockaddr_in address = loopback(0);
    socklen_t size = sizeof address;
    auto *generic = reinterpret_cast<sockaddr *>(&address);
    if (m_socket < 0 || bind(m_socket, generic, size) != 0 || listen(m_socket, SOMAXCONN) != 0
        || getsockname(m_socket, generic, &size) != 0) {
        const std::system_error error(errno, std::generic_category(), "cannot listen on 127.0.0.1");
        close(m_socket);
        throw error;
    }
    m_number = ntohs(address.sin_port);
}

LoopbackPort::~LoopbackPort()
{
    if (m_socket >= 0)
        close(m_socket);
}

HttpServer::HttpServer(LoopbackPort &port, AccessGuard &guard, HttpHandler &handler)
    : m_guard(guard), m_handler(handler), m_address(loopback(port.number()))
{
    const MHD_AcceptPolicyCallback welcome = [](void *server, const sockaddr *client, socklen_t) {
        return static_cast<const HttpServer *>(server)->isWelcome(*reinterpret_cast<const sockaddr_in *>(client))
            ? MHD_YES
            : MHD_NO;
    };
    const MHD_AccessHandlerCallback receiveRequest =
        [](void *server, MHD_Connection *connection, const char *url, const char *method, const char *,
           const char *data, size_t *size, void **exchange) {
            return static_cast<HttpServer *>(server)->receive(
                connection, reinterpret_cast<Exchange *&>(*exchange), url, method, data, size);
        };
    const MHD_RequestCompletedCallback forgetRequest = [](void *, MHD_Connection *, void **exchange,
                                                          MHD_RequestTerminationCode) {
        delete static_cast<Exchange *>(*exchange);
        *exchange = nullptr;
    };

    m_daemon = MHD_start_daemon(
        MHD_USE_AUTO_INTERNAL_THREAD | MHD_USE_THREAD_PER_CONNECTION | MHD_USE_ITC | MHD_USE_ERROR_LOG, 0,
        welcome, this, receiveRequest, this,
        MHD_OPTION_EXTERNAL_LOGGER, &forwardLibraryLog, nullptr, // has to come first
        MHD_OPTION_LISTEN_SOCKET, port.takeSocket(),
        MHD_OPTION_NOTIFY_COMPLETED, forgetRequest, nullptr,
        MHD_OPTION_CONNECTION_LIMIT, MaxConnections,
        MHD_OPTION_CONNECTION_TIMEOUT, IdleConnectionSeconds,
        MHD_OPTION_CONNECTION_MEMORY_LIMIT, ConnectionMemory,
        MHD_OPTION_END);
    if (!m_daemon)
        throw std::runtime_error("cannot start the HTTP server");
}

HttpServer::~HttpServer()
{
    MHD_stop_daemon(m_daemon); // closes the socket, too
}

bool HttpServer::isWelcome(const sockaddr_in &client) const
{
    const auto owner = ownerOfConnection(client, m_address);
    if (owner == getuid())
        return true;
    // Without an owner, the client has already gone away again.
    if (owner)
        qCWarning(signLog, "Refused a connection of the user with the id %u", *owner);
    return false;
}

MHD_Result HttpServer::receive(MHD_Connection *connection, Exchange *&exchange, const char *url, const char *method,
                               const char *data, size_t *size)
{
    // Nothing may be thrown into libmicrohttpd, which is written in C.
    try {
        if (!exchange) {
            exchange = new Exchange;
            HttpRequest &request = exchange->request;
            request.method = method;
            request.path = QString::fromUtf8(url);
            MHD_get_connection_values_n(connection, MHD_HEADER_KIND, &addHeader, &request.headers);
            MHD_get_connection_values_n(connection, MHD_GET_ARGUMENT_KIND, &addQueryItem, &request.query);
            if (!m_guard.admits(request))
                throw errors::forbidden;
            exchange->bodyLimit = m_handler.bodyLimit(request);
            return MHD_YES;
        }

        if (*size > 0) {
            QByteArray &body = exchange->request.body;
            exchange->bodyTooLarge |= qsizetype(*size) > exchange->bodyLimit - body.size();
            // The rest of a body that is too large is still read, because a
            // browser reports a connection closed during an upload as a network
            // error and never shows the answer.
            if (exchange->bodyTooLarge)
                body.clear();
            else
                body.append(data, qsizetype(*size));
            *size = 0;
            return MHD_YES;
        }

        if (exchange->bodyTooLarge)
            throw errors::tooLarge;
        return send(connection, m_handler.respond(exchange->request));
    } catch (const HttpError &error) {
        return send(connection, errorResponse(error));
    } catch (const std::exception &error) {
        qCWarning(signLog, "Request failed: %s", error.what());
        return send(connection, errorResponse(errors::internal));
    }
}

} // namespace vtoken::sign
