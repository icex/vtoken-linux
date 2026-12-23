// SPDX-License-Identifier: GPL-3.0-or-later
#include "socketserver.h"

#include "log.h"

#include <QFile>

#include <cerrno>
#include <cstring>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace vtoken {

namespace {

/// Far more than there are programs that sign at the same time. Further ones
/// wait in the kernel's queue.
constexpr int maxCallers = 64;

QString systemError(const char *what)
{
    return QStringLiteral("%1: %2").arg(QLatin1StringView(what), QString::fromLocal8Bit(strerror(errno)));
}

const sockaddr *generic(const sockaddr_un *address)
{
    return reinterpret_cast<const sockaddr *>(address);
}

bool isOwnSocket(const char *path)
{
    struct stat info = {};
    return lstat(path, &info) == 0 && S_ISSOCK(info.st_mode) && info.st_uid == getuid();
}

/// Tries to reach an app at this address and returns the error, or 0. The file
/// alone says nothing, because it survives a crash.
int probe(const sockaddr_un &address)
{
    const int connection = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    if (connection < 0)
        return errno;
    const int error = connect(connection, generic(&address), sizeof address) == 0 ? 0 : errno;
    close(connection);
    return error;
}

} // namespace

SocketServer::SocketServer(const CoreOptions &options)
    : m_patience(options.socketPatience)
{
    m_retry.setSingleShot(true);
    m_retry.setInterval(std::chrono::seconds(1));
    connect(&m_retry, &QTimer::timeout, this, &SocketServer::acceptAll);
}

SocketServer::~SocketServer()
{
    if (m_socket < 0)
        return;
    unlink(m_path.constData());
    m_arrivals.reset();
    close(m_socket);
}

bool SocketServer::listen(const QString &path, QString *error)
{
    if (path.isEmpty()) {
        *error = QStringLiteral("there is no private runtime directory for the socket");
        return false;
    }
    const QByteArray name = QFile::encodeName(path);
    sockaddr_un address = {};
    address.sun_family = AF_UNIX;
    if (name.size() >= qsizetype(sizeof address.sun_path)) {
        *error = QStringLiteral("the path of the socket is too long: ") + path;
        return false;
    }
    memcpy(address.sun_path, name.constData(), size_t(name.size()));

    const int outcome = probe(address);
    if (outcome == 0 || outcome == EAGAIN) {
        *error = QStringLiteral("another vTOKEN is running and uses the socket ") + path;
        return false;
    }
    if (outcome == ECONNREFUSED && isOwnSocket(name.constData())) {
        qCInfo(lcCore, "Removing the socket of a vTOKEN that did not exit properly");
        unlink(name.constData());
    }

    const int listener = socket(AF_UNIX, SOCK_STREAM | SOCK_NONBLOCK | SOCK_CLOEXEC, 0);
    // On Linux the socket's mode becomes that of the file, so there is no
    // moment in which others could connect.
    if (listener < 0 || fchmod(listener, 0600) != 0 || bind(listener, generic(&address), sizeof address) != 0) {
        *error = systemError("the socket cannot be created");
        close(listener);
        return false;
    }
    m_socket = listener;
    m_path = name;
    if (::listen(m_socket, SOMAXCONN) != 0) {
        *error = systemError("the socket does not accept connections");
        return false;
    }
    m_arrivals = std::make_unique<QSocketNotifier>(m_socket, QSocketNotifier::Read);
    connect(m_arrivals.get(), &QSocketNotifier::activated, this, &SocketServer::acceptAll);
    return true;
}

void SocketServer::acceptAll()
{
    while (m_callers < maxCallers) {
        const int connection = accept4(m_socket, nullptr, nullptr, SOCK_NONBLOCK | SOCK_CLOEXEC);
        if (connection >= 0) {
            take(connection);
        } else if (errno == EAGAIN) {
            m_arrivals->setEnabled(true);
            return;
        } else if (errno != EINTR && errno != ECONNABORTED) {
            qCWarning(lcCore, "A program cannot be served: %s", strerror(errno));
            m_retry.start();
            break;
        }
    }
    // Whoever is still waiting would wake us up all the time.
    m_arrivals->setEnabled(false);
}

void SocketServer::take(int connection)
{
    ucred peer = {};
    socklen_t size = sizeof peer;
    if (getsockopt(connection, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0 || peer.uid != getuid()) {
        qCWarning(lcCore, "Turned away a program of user %u", peer.uid);
        close(connection);
        return;
    }
    auto *caller = new Caller(connection, peer.pid, m_patience, this);
    ++m_callers;
    connect(caller, &QObject::destroyed, this, [this] {
        --m_callers;
        acceptAll();
    });
    connect(caller, &Caller::requested, this,
            [this, caller](quint16 type, const QByteArray &payload) { Q_EMIT requested(caller, type, payload); });
}

} // namespace vtoken
