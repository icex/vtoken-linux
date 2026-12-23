// SPDX-License-Identifier: GPL-3.0-or-later
#include "peer.h"

#include <QByteArray>
#include <QFile>
#include <QList>

namespace vtoken::sign {

namespace {

/// As in the table: the kernel prints the bytes of the address as one number.
QByteArray inTable(const sockaddr_in &address)
{
    return QByteArray::number(address.sin_addr.s_addr, 16).rightJustified(8, '0').toUpper() + ':'
        + QByteArray::number(ntohs(address.sin_port), 16).rightJustified(4, '0').toUpper();
}

} // namespace

std::optional<uid_t> ownerOfConnection(QByteArrayView table, const sockaddr_in &from, const sockaddr_in &to)
{
    // sl local_address rem_address st tx_queue:rx_queue tr:tm->when retrnsmt uid …
    enum Column { Local = 1, Remote = 2, Uid = 7 };
    const QByteArray local = inTable(from);
    const QByteArray remote = inTable(to);
    for (const QByteArray &line : table.toByteArray().split('\n')) {
        const QList<QByteArray> columns = line.simplified().split(' ');
        // An IPv4 address in the table for IPv6 has "::ffff:" in front of it.
        if (columns.size() <= Uid || !columns[Local].endsWith(local) || !columns[Remote].endsWith(remote))
            continue;
        bool valid = false;
        const uint uid = columns[Uid].toUInt(&valid);
        if (valid)
            return uid;
    }
    return {};
}

std::optional<uid_t> ownerOfConnection(const sockaddr_in &from, const sockaddr_in &to)
{
    // The kernel hands the table out in pieces. While other connections come and
    // go, a line can get lost between two of them, so one look is not enough.
    for (int look = 0; look < 3; ++look) {
        for (const char *name : {"/proc/net/tcp", "/proc/net/tcp6"}) {
            QFile file(QString::fromLatin1(name));
            if (!file.open(QIODevice::ReadOnly))
                continue;
            if (const auto owner = ownerOfConnection(file.readAll(), from, to))
                return owner;
        }
    }
    return {};
}

} // namespace vtoken::sign
