// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <stdexcept>

namespace vtoken::setup {

/// One line without control characters. A browser from Snap can give its folders names that
/// a terminal would obey.
QString printable(const QString &text);

/// Why something could not be done, in printable words for the user.
class Failure : public std::runtime_error
{
public:
    explicit Failure(const QString &reason) : Failure(QStringList{reason}) {}
    explicit Failure(const QStringList &reasons); ///< one line for each
};

// In the folder of a browser from Snap, these take the care that snapfolder.h asks for.

/// Whether there is a file with this name.
bool exists(const QString &path);

QByteArray readFile(const QString &path);

/// Replaces the content in one step, so that a browser starting right now sees
/// either the old file or the new one. Keeps permissions and symbolic links.
void writeFile(const QString &path, const QByteArray &content);

void makeDirectory(const QString &path);

/// Removes a file if there is one, and then its directory if that is empty.
void removeFile(const QString &path);

} // namespace vtoken::setup
