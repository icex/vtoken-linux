// SPDX-License-Identifier: GPL-3.0-or-later
#include "app.h"

#include "launch.h"
#include "paths.h"
#include "vtoken_ipc.h"

#include <QDataStream>

#include <cstring>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace vtoken::sign {

namespace {

constexpr timeval Patience{2, 0};

/// Connects to the app. Fails if somebody else is listening there.
bool connectToApp(int connection)
{
    const QByteArray path = QFile::encodeName(paths::socketPath());
    sockaddr_un address{};
    address.sun_family = AF_UNIX;
    if (path.isEmpty() || size_t(path.size()) >= sizeof address.sun_path)
        return false;
    std::memcpy(address.sun_path, path.constData(), size_t(path.size()));

    setsockopt(connection, SOL_SOCKET, SO_SNDTIMEO, &Patience, sizeof Patience);
    setsockopt(connection, SOL_SOCKET, SO_RCVTIMEO, &Patience, sizeof Patience);
    if (connect(connection, reinterpret_cast<const sockaddr *>(&address), sizeof address) != 0)
        return false;

    ucred peer{};
    socklen_t size = sizeof peer;
    return getsockopt(connection, SOL_SOCKET, SO_PEERCRED, &peer, &size) == 0 && peer.uid == getuid();
}

/// Everything the app sends until it closes the connection.
QByteArray exchange(int connection, const QByteArray &request)
{
    if (send(connection, request.constData(), size_t(request.size()), MSG_NOSIGNAL) != request.size())
        return {};
    QByteArray answer;
    char buffer[64];
    ssize_t received;
    while ((received = recv(connection, buffer, sizeof buffer, 0)) > 0 && answer.size() < qsizetype(sizeof buffer))
        answer.append(buffer, received);
    return answer;
}

AppState parseStatus(const QByteArray &answer)
{
    QDataStream stream(answer);
    quint32 magic, status, length, present, generation;
    quint16 version, type;
    stream >> magic >> version >> type >> status >> length >> present >> generation;
    if (stream.status() != QDataStream::Ok || !stream.atEnd() || magic != VTK_MAGIC || version != VTK_VERSION
        || type != (VTK_STATUS | VTK_RESPONSE) || status != VTK_OK || length != 2 * sizeof(quint32))
        return AppState::NotRunning;
    return present ? AppState::Ready : AppState::SignedOut;
}

} // namespace

AppState askApp()
{
    QByteArray request;
    QDataStream(&request, QIODevice::WriteOnly) << quint32(VTK_MAGIC) << quint16(VTK_VERSION) << quint16(VTK_STATUS)
                                                << quint32(0) << quint32(0);

    const int connection = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (connection < 0)
        return AppState::NotRunning;
    const QByteArray answer = connectToApp(connection) ? exchange(connection, request) : QByteArray();
    close(connection);
    return parseStatus(answer);
}

bool startApp(const QString &option)
{
    return launch(paths::program(QStringLiteral("vtoken")), {option}, QProcessEnvironment::systemEnvironment());
}

} // namespace vtoken::sign
