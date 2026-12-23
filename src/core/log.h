// SPDX-License-Identifier: GPL-3.0-or-later
//
// What the core logs must be enough to find out why something did not work, and
// must not contain tokens, codes, account ids, certificates or names. So: log
// field names rather than values, and text from outside only through these
// functions.
#pragma once

#include <QByteArray>
#include <QLoggingCategory>
#include <QString>
#include <QUrl>

namespace vtoken {

Q_DECLARE_LOGGING_CATEGORY(lcCore)

/// Replaces everything that could be a code, token, id, certificate or e-mail
/// address by its length.
QString masked(const QString &text);

/// What a server said, as one short masked line.
QString loggable(const QByteArray &serverText);

/// Which server and which path, but without the ids that webSIGN has in some.
/// To masked() a path looks much like base64.
QString loggableAddress(const QUrl &address);

} // namespace vtoken
