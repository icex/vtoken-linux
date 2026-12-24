// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "coreoptions.h"
#include "requester.h"
#include "snaps.h"
#include "wire.h"

#include <QLocalSocket>
#include <QObject>
#include <QTimer>

#include <optional>

#include <sys/types.h>

namespace vtoken {

/// A program at the other end of a connection. It sends one request, gets one
/// answer, and that is all. Deletes itself when the connection is over.
class Caller : public QObject
{
    Q_OBJECT

public:
    /// Takes over the descriptor of a connection. The program has to send its
    /// request, and later to fetch the answer, within `patience`. `snap` is the
    /// browser whose socket this is, or null.
    Caller(int descriptor, pid_t pid, const snaps::Snap *snap, CoreOptions::Duration patience, QObject *parent);

    pid_t pid() const { return m_pid; }
    /// A program from Snap is always the browser that has this socket, whatever its
    /// file is called: that browser may have been taken over.
    Requester requester() const;
    /// Whom a refusal is meant for, however many processes and files that has: the browser
    /// from Snap or else the program.
    QString program() const;

    /// To be called once, after requested(). Do not use the caller afterwards.
    void answer(vtk_status status, QByteArrayView payload = {});

Q_SIGNALS:
    void requested(quint16 type, const QByteArray &payload);
    /// No answer is needed any more. Emitted only while there was none yet.
    void hungUp();

private:
    void read();
    void refuse(const char *reason);
    void leave();

    enum class Phase {
        Reading, ///< the request is not complete yet
        Waiting, ///< for the answer
        Closing, ///< the answer is on its way
    };

    const pid_t m_pid;
    const snaps::Snap *const m_snap;
    Phase m_phase = Phase::Reading;
    std::optional<wire::RequestHeader> m_header;
    QLocalSocket m_socket;
    QTimer m_patience;
};

} // namespace vtoken
