// SPDX-License-Identifier: GPL-3.0-or-later
//
// Who is at the other end of a loopback connection. The address of the page
// passes through command lines, which every user of the computer can read, and
// so could be opened by somebody else before the browser does.
#pragma once

#include <QByteArrayView>

#include <netinet/in.h>
#include <optional>
#include <sys/types.h>

namespace vtoken::sign {

/// The user who owns the socket that is connected from `from` to `to`, both on
/// this computer. Nothing if there is no such socket, or not any more.
std::optional<uid_t> ownerOfConnection(const sockaddr_in &from, const sockaddr_in &to);

/// The same, from what /proc/net/tcp or /proc/net/tcp6 contained.
std::optional<uid_t> ownerOfConnection(QByteArrayView table, const sockaddr_in &from, const sockaddr_in &to);

} // namespace vtoken::sign
