// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "vtoken_ipc.h"

#include <QByteArray>
#include <QLocalSocket>
#include <QObject>

namespace vtoken {

/// Does what the PKCS#11 module does. Written from src/common/vtoken_ipc.h and
/// without the core's own code for it, so that both can be compared.
class ModuleClient : public QObject
{
    Q_OBJECT

public:
    struct SignRequest {
        QByteArray keyId;
        quint32 mechanism = VTK_MECH_RSA_PKCS;
        quint32 hash = VTK_HASH_NONE;
        quint32 mgfHash = VTK_HASH_NONE;
        quint32 saltLength = 0;
        QByteArray data;
        QByteArray document = {};
    };
    static QByteArray frame(quint16 type, const QByteArray &payload = {});
    static QByteArray frame(const SignRequest &request);

    /// Connects to the app and sends this.
    explicit ModuleClient(const QByteArray &bytes);
    explicit ModuleClient(const SignRequest &request) : ModuleClient(frame(request)) {}

    void send(const QByteArray &bytes);
    void hangUp() { m_socket.abort(); }

    /// The app has closed the connection.
    bool isOver() const { return m_socket.state() == QLocalSocket::UnconnectedState; }
    /// Of the answer, or -1 as long as there is none, or -2 if it is malformed.
    int status() const;
    QByteArray payload() const { return m_answer.sliced(VTK_HEADER_SIZE); }

private:
    QLocalSocket m_socket;
    QByteArray m_sent;
    QByteArray m_answer;
};

/// Takes the payload of an answer apart.
class PayloadReader
{
public:
    explicit PayloadReader(const QByteArray &payload) : m_rest(payload) {}
    quint32 number();
    QByteArray blob();
    /// Everything has been read, and nothing was missing.
    bool atEnd() const { return !m_failed && m_rest.isEmpty(); }

private:
    QByteArray m_rest;
    bool m_failed = false;
};

} // namespace vtoken
