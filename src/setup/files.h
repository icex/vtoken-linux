// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QString>

#include <stdexcept>

namespace vtoken::setup {

/// Why something could not be done, in words for the user.
class Failure : public std::runtime_error
{
public:
    explicit Failure(const QString &reason) : std::runtime_error(reason.toStdString()) {}
};

QByteArray readFile(const QString &path);

/// Replaces the content in one step, so that a browser starting right now sees
/// either the old file or the new one. Keeps permissions and symbolic links.
void writeFile(const QString &path, const QByteArray &content);

void makeDirectory(const QString &path);

} // namespace vtoken::setup
