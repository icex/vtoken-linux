// SPDX-License-Identifier: GPL-3.0-or-later
#include "caller.h"

#include "log.h"

namespace vtoken {

Caller::Caller(int descriptor, pid_t pid, const snaps::Snap *snap, CoreOptions::Duration patience,
               RateLimit &complaints, QObject *parent)
    : QObject(parent)
    , m_pid(pid)
    , m_snap(snap)
    , m_complaints(complaints)
{
    m_patience.setSingleShot(true);
    m_patience.setInterval(patience);
    connect(&m_patience, &QTimer::timeout, this, [this] {
        if (m_phase == Phase::Reading)
            refuse("it is still incomplete");
        else
            m_socket.abort(); // the program does not fetch the answer
    });
    m_patience.start();

    connect(&m_socket, &QLocalSocket::readyRead, this, &Caller::read);
    connect(&m_socket, &QLocalSocket::disconnected, this, &Caller::leave);
    m_socket.setReadBufferSize(VTK_HEADER_SIZE + VTK_MAX_PAYLOAD + 1); // enough to notice that it is too much
    m_socket.setSocketDescriptor(descriptor);
}

void Caller::read()
{
    if (m_phase == Phase::Waiting)
        return refuse("something follows it");
    if (m_phase == Phase::Closing)
        return;

    if (!m_header) {
        if (m_socket.bytesAvailable() < VTK_HEADER_SIZE)
            return;
        m_header = wire::parseRequestHeader(m_socket.read(VTK_HEADER_SIZE));
        if (!m_header)
            return refuse("it is damaged, too long, or in another version of the protocol");
    }
    if (m_socket.bytesAvailable() < m_header->length)
        return;
    const QByteArray payload = m_socket.read(m_header->length);
    if (m_socket.bytesAvailable() > 0)
        return refuse("something follows it");
    m_patience.stop();
    m_phase = Phase::Waiting;
    Q_EMIT requested(m_header->type, payload);
}

void Caller::refuse(const char *reason)
{
    // A browser that still has the module of another version asks like this all the time.
    const int excess = m_complaints.excess(program());
    if (excess <= 1) {
        qCWarning(lcCore, "Refused a request of process %d: %s", int(m_pid),
                  excess == 0 ? reason : "one of too many, so the next ones get no line for up to a minute");
    }
    if (m_phase == Phase::Waiting)
        Q_EMIT hungUp();
    answer(VTK_ERR_PROTOCOL);
}

void Caller::answer(vtk_status status, QByteArrayView payload)
{
    m_phase = Phase::Closing;
    m_patience.start();
    m_socket.write(wire::responseFrame(m_header ? m_header->type : 0, status, payload));
    m_socket.flush(); // now, because this may be the last thing the app does
    m_socket.disconnectFromServer(); // once everything is written
}

void Caller::leave()
{
    if (m_phase == Phase::Waiting)
        Q_EMIT hungUp();
    m_phase = Phase::Closing;
    deleteLater();
}

} // namespace vtoken
