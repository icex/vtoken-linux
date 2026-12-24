// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "caller.h"
#include "coreoptions.h"

#include <QObject>
#include <QSocketNotifier>
#include <QTimer>

#include <memory>

namespace vtoken {

/// The socket through which the PKCS#11 module reaches the app; see
/// src/common/vtoken_ipc.h. Only for programs of the same user.
class SocketServer : public QObject
{
    Q_OBJECT

public:
    /// `snap` is the browser from Snap that the socket is for, or null for everybody else.
    explicit SocketServer(const CoreOptions &options, const snaps::Snap *snap = nullptr);
    /// Closes all connections and removes the socket.
    ~SocketServer() override;

    /// Replaces the socket that a crashed app left behind, but not one that
    /// still has an app behind it. On failure describes the reason.
    bool listen(const QString &path, QString *error);

Q_SIGNALS:
    /// Somebody has to call caller->answer(), unless the caller hangs up first.
    void requested(vtoken::Caller *caller, quint16 type, const QByteArray &payload);

private:
    void acceptAll();
    bool take(int connection); ///< false if it is turned away

    const CoreOptions::Duration m_patience;
    const snaps::Snap *const m_snap;
    RateLimit m_complaints; ///< see Caller
    int m_directory = -1; ///< where the socket is
    QByteArray m_name;
    int m_socket = -1;
    std::unique_ptr<QSocketNotifier> m_arrivals;
    int m_callers = 0;
    QTimer m_retry; ///< runs after accepting has failed
};

} // namespace vtoken
