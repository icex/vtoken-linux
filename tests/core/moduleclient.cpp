// SPDX-License-Identifier: GPL-3.0-or-later
#include "moduleclient.h"

#include "paths.h"

#include <QDataStream>

namespace vtoken {

// QDataStream writes numbers in big-endian order, as the protocol wants them.

namespace {

QDataStream &blob(QDataStream &stream, const QByteArray &bytes)
{
    stream << quint32(bytes.size());
    stream.writeRawData(bytes.constData(), int(bytes.size()));
    return stream;
}

} // namespace

QByteArray ModuleClient::frame(quint16 type, const QByteArray &payload)
{
    QByteArray bytes;
    QDataStream(&bytes, QIODevice::WriteOnly)
        << quint32(VTK_MAGIC) << quint16(VTK_VERSION) << type << quint32(0) << quint32(payload.size());
    return bytes + payload;
}

QByteArray ModuleClient::frame(const SignRequest &request)
{
    QByteArray payload;
    QDataStream stream(&payload, QIODevice::WriteOnly);
    blob(stream, request.keyId) << request.mechanism << request.hash << request.mgfHash << request.saltLength;
    blob(stream, request.data);
    blob(stream, request.document);
    return frame(VTK_SIGN, payload);
}

ModuleClient::ModuleClient(const QByteArray &bytes)
{
    connect(&m_socket, &QLocalSocket::readyRead, this, [this] { m_answer += m_socket.readAll(); });
    m_socket.connectToServer(paths::socketPath());
    send(bytes);
}

void ModuleClient::send(const QByteArray &bytes)
{
    m_socket.write(bytes);
    m_sent += bytes;
}

int ModuleClient::status() const
{
    if (!isOver())
        return -1;
    quint16 requested = 0;
    QDataStream(m_sent.mid(6, 2)) >> requested;
    quint32 magic = 0;
    quint16 version = 0;
    quint16 type = 0;
    quint32 status = 0;
    quint32 length = 0;
    QDataStream(m_answer) >> magic >> version >> type >> status >> length;
    const bool isValid = magic == VTK_MAGIC && version == VTK_VERSION && (type & VTK_RESPONSE)
        && (type == (requested | VTK_RESPONSE) || status == VTK_ERR_PROTOCOL)
        && m_answer.size() == qsizetype(VTK_HEADER_SIZE) + length && (status == VTK_OK || length == 0);
    return isValid ? int(status) : -2;
}

quint32 PayloadReader::number()
{
    quint32 value = 0;
    if (m_rest.size() < qsizetype(sizeof value)) {
        m_failed = true;
        return 0;
    }
    QDataStream(m_rest) >> value;
    m_rest = m_rest.sliced(sizeof value);
    return value;
}

QByteArray PayloadReader::blob()
{
    const quint32 length = number();
    if (length > m_rest.size()) {
        m_failed = true;
        return {};
    }
    const QByteArray bytes = m_rest.first(length);
    m_rest = m_rest.sliced(length);
    return bytes;
}

} // namespace vtoken
