// SPDX-License-Identifier: GPL-3.0-or-later
#include "socketserver.h"

#include "log.h"

#include <QFile>
#include <QFileInfo>

#include <cerrno>
#include <cstring>
#include <fcntl.h>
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

bool isOwnSocket(int directory, const char *name)
{
    struct stat info = {};
    return fstatat(directory, name, &info, AT_SYMLINK_NOFOLLOW) == 0 && S_ISSOCK(info.st_mode)
        && info.st_uid == getuid();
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

SocketServer::SocketServer(const CoreOptions &options, const snaps::Snap *snap)
    : m_patience(options.socketPatience)
    , m_snap(snap)
    , m_complaints(options)
{
    m_retry.setSingleShot(true);
    m_retry.setInterval(std::chrono::seconds(1));
    connect(&m_retry, &QTimer::timeout, this, &SocketServer::acceptAll);
}

SocketServer::~SocketServer()
{
    if (m_socket >= 0) {
        unlinkat(m_directory, m_name.constData(), 0);
        m_arrivals.reset();
        close(m_socket);
    }
    if (m_directory >= 0)
        close(m_directory);
}

bool SocketServer::listen(const QString &path, QString *error)
{
    if (path.isEmpty()) {
        *error = QStringLiteral("there is no private runtime directory for the socket");
        return false;
    }
    // A browser from Snap can put a link in the place of the directory that it shares with
    // us. So we hold on to the directory instead of looking for it again.
    const QFileInfo file(path);
    m_directory = open(QFile::encodeName(file.path()).constData(), O_PATH | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (m_directory < 0) {
        *error = systemError("the directory of the socket cannot be opened");
        return false;
    }
    m_name = QFile::encodeName(file.fileName());
    const QByteArray name = "/proc/self/fd/" + QByteArray::number(m_directory) + '/' + m_name;
    sockaddr_un address = {};
    address.sun_family = AF_UNIX;
    // The others go by its path, which has to fit as well.
    if (qMax(name.size(), QFile::encodeName(path).size()) >= qsizetype(sizeof address.sun_path)) {
        *error = QStringLiteral("the path of the socket is too long: ") + path;
        return false;
    }
    memcpy(address.sun_path, name.constData(), size_t(name.size()));

    const int outcome = probe(address);
    if (outcome == 0 || outcome == EAGAIN) {
        *error = QStringLiteral("another vTOKEN is running and uses the socket ") + path;
        return false;
    }
    if (outcome == ECONNREFUSED && isOwnSocket(m_directory, m_name.constData())) {
        qCInfo(lcCore, "Removing the socket of a vTOKEN that did not exit properly");
        unlinkat(m_directory, m_name.constData(), 0);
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
            if (!take(connection)) {
                // The next one may be there already, again and again, and the app has other work.
                m_arrivals->setEnabled(true);
                return;
            }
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

bool SocketServer::take(int connection)
{
    ucred peer = {};
    socklen_t size = sizeof peer;
    if (getsockopt(connection, SOL_SOCKET, SO_PEERCRED, &peer, &size) != 0 || peer.uid != getuid()) {
        qCWarning(lcCore, "Turned away a program of user %u", peer.uid);
        close(connection);
        return false;
    }
    // Every browser from Snap finds a socket. Whether the user has connected it can change at
    // any time, and nobody tells the app.
    if (m_snap && !snaps::isConnected(*m_snap)) {
        close(connection);
        return false;
    }
    auto *caller = new Caller(connection, peer.pid, m_snap, m_patience, m_complaints, this);
    ++m_callers;
    connect(caller, &QObject::destroyed, this, [this] {
        --m_callers;
        acceptAll();
    });
    connect(caller, &Caller::requested, this,
            [this, caller](quint16 type, const QByteArray &payload) { Q_EMIT requested(caller, type, payload); });
    return true;
}

} // namespace vtoken
