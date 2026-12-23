// SPDX-License-Identifier: GPL-3.0-or-later
//
// HTTP on the loopback interface, for this user only. Refuses what the
// AccessGuard does not admit before anything else looks at it, and adds the
// protective headers to every answer.
#pragma once

#include "accessguard.h"
#include "http.h"

#include <microhttpd.h>
#include <netinet/in.h>
#include <utility>

namespace vtoken::sign {

/// A random port of 127.0.0.1 that belongs to this process. The address of the
/// page has to be known before the server can start.
class LoopbackPort
{
public:
    /// Throws std::system_error.
    LoopbackPort();
    ~LoopbackPort();
    LoopbackPort(const LoopbackPort &) = delete;
    LoopbackPort &operator=(const LoopbackPort &) = delete;

    quint16 number() const { return m_number; }
    /// The listening socket, for the caller to close.
    int takeSocket() { return std::exchange(m_socket, -1); }

private:
    int m_socket = -1;
    quint16 m_number = 0;
};

class HttpServer
{
public:
    /// Starts to answer. Guard and handler must outlive the server. Throws
    /// std::runtime_error.
    HttpServer(LoopbackPort &port, AccessGuard &guard, HttpHandler &handler);
    /// Waits for the requests that are being answered.
    ~HttpServer();
    HttpServer(const HttpServer &) = delete;
    HttpServer &operator=(const HttpServer &) = delete;

private:
    struct Exchange;

    /// Whether to talk to whoever has just connected.
    bool isWelcome(const sockaddr_in &client) const;
    /// Called by libmicrohttpd: when the headers are there, for every piece of
    /// the body, and once more at the end.
    MHD_Result receive(MHD_Connection *connection, Exchange *&exchange, const char *url, const char *method,
                       const char *data, size_t *size);

    AccessGuard &m_guard;
    HttpHandler &m_handler;
    sockaddr_in m_address{};
    MHD_Daemon *m_daemon = nullptr;
};

} // namespace vtoken::sign
