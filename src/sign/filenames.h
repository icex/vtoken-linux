// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QString>

namespace vtoken::sign {

/// The last part of a path, without characters that cannot be seen. Names come
/// from web servers, and some try to look like something else.
QString safeFileName(const QString &name);

/// "contract.pdf" becomes "contract-semnat.pdf" for Romanian.
QString signedFileName(const QString &name, const QString &language);

/// Value of the Content-Disposition header for a download with this name.
QByteArray attachment(const QString &fileName);

/// Writes a new file into the directory of the original, with the original's
/// permissions at most. An existing file is never touched: the name gets a
/// number instead. Returns the path. Throws errors::writeFailed.
QString saveNextTo(const QString &original, const QString &fileName, const QByteArray &content);

} // namespace vtoken::sign
