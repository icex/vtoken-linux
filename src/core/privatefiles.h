// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QString>

namespace vtoken {

/// The app's directory below one of the XDG base directories. Created if it is
/// missing, for this user only. If that fails, opening a file in it will fail
/// too, and tell why.
QString privateDirectory(const QString &base);

/// Replaces a file as a whole or not at all. Only this user can read it.
bool writePrivateFile(const QString &path, const QByteArray &content);

} // namespace vtoken
