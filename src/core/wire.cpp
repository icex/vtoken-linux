// SPDX-License-Identifier: GPL-3.0-or-later
#include "wire.h"

#include <QtEndian>

namespace vtoken::wire {

namespace {

/// Takes a payload apart. After the first thing that does not fit everything
/// else fails as well, so it is enough to ask at the end.
class Reader
{
public:
    explicit Reader(QByteArrayView payload) : m_rest(payload) {}

    quint32 number()
    {
        const QByteArrayView bytes = take(sizeof(quint32));
        return bytes.isEmpty() ? 0 : qFromBigEndian<quint32>(bytes.data());
    }

    QByteArray blob()
    {
        const quint32 length = number();
        return take(length).toByteArray();
    }

    /// Every byte was used and none was missing.
    bool finished() const { return m_valid && m_rest.isEmpty(); }

private:
    QByteArrayView take(quint32 length)
    {
        if (!m_valid || length > m_rest.size()) {
            m_valid = false;
            return {};
        }
        const QByteArrayView bytes = m_rest.first(length);
        m_rest = m_rest.sliced(length);
        return bytes;
    }

    QByteArrayView m_rest;
    bool m_valid = true;
};

} // namespace

std::optional<RequestHeader> parseRequestHeader(QByteArrayView bytes)
{
    Q_ASSERT(bytes.size() == VTK_HEADER_SIZE);
    const auto magic = qFromBigEndian<quint32>(bytes.data());
    const auto version = qFromBigEndian<quint16>(bytes.data() + 4);
    const auto type = qFromBigEndian<quint16>(bytes.data() + 6);
    const auto status = qFromBigEndian<quint32>(bytes.data() + 8);
    const auto length = qFromBigEndian<quint32>(bytes.data() + 12);
    if (magic != VTK_MAGIC || version != VTK_VERSION || (type & VTK_RESPONSE) || status != 0
        || length > VTK_MAX_PAYLOAD)
        return {};
    return RequestHeader{type, length};
}

std::optional<SignRequest> parseSignRequest(QByteArrayView payload)
{
    Reader reader(payload);
    SignRequest request;
    request.keyId = reader.blob();
    request.mechanism = reader.number();
    request.hash = reader.number();
    request.mgfHash = reader.number();
    request.saltLength = reader.number();
    request.data = reader.blob();
    const QByteArray document = reader.blob();
    if (!reader.finished() || request.keyId.size() != VTK_KEY_ID_SIZE || !document.isValidUtf8())
        return {};
    request.document = QString::fromUtf8(document);
    return request;
}

Writer &Writer::number(quint32 value)
{
    char bytes[sizeof value];
    qToBigEndian(value, bytes);
    m_payload.append(bytes, sizeof bytes);
    return *this;
}

Writer &Writer::blob(QByteArrayView bytes)
{
    number(quint32(bytes.size()));
    m_payload.append(bytes);
    return *this;
}

QByteArray responseFrame(quint16 requestType, vtk_status status, QByteArrayView payload)
{
    QByteArray frame(VTK_HEADER_SIZE, Qt::Uninitialized);
    qToBigEndian(quint32(VTK_MAGIC), frame.data());
    qToBigEndian(quint16(VTK_VERSION), frame.data() + 4);
    qToBigEndian(quint16(requestType | VTK_RESPONSE), frame.data() + 6);
    qToBigEndian(quint32(status), frame.data() + 8);
    qToBigEndian(quint32(payload.size()), frame.data() + 12);
    return frame.append(payload);
}

} // namespace vtoken::wire
