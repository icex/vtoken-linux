// SPDX-License-Identifier: GPL-3.0-or-later
//
// Frames of src/common/vtoken_ipc.h, the app's side.
#pragma once

#include "vtoken_ipc.h"

#include <QByteArray>
#include <QString>

#include <optional>

namespace vtoken::wire {

struct RequestHeader {
    quint16 type = 0;
    quint32 length = 0; ///< of the payload
};

/// Nothing unless these VTK_HEADER_SIZE bytes start a request in our version
/// of the protocol. The type may still be an unknown one.
std::optional<RequestHeader> parseRequestHeader(QByteArrayView bytes);

/// The numbers are as sent; whether they make sense is for signdata.h to say.
struct SignRequest {
    QByteArray keyId;
    quint32 mechanism = 0;
    quint32 hash = 0;
    quint32 mgfHash = 0;
    quint32 saltLength = 0;
    QByteArray data;
    QString document;
};

/// Nothing if anything is missing, too long, left over or not UTF-8.
std::optional<SignRequest> parseSignRequest(QByteArrayView payload);

/// Builds a payload.
class Writer
{
public:
    Writer &number(quint32 value);
    Writer &blob(QByteArrayView bytes);
    const QByteArray &payload() const { return m_payload; }

private:
    QByteArray m_payload;
};

QByteArray responseFrame(quint16 requestType, vtk_status status, QByteArrayView payload);

} // namespace vtoken::wire
