// SPDX-License-Identifier: GPL-3.0-or-later
//
// Files in the folders of browsers from Snap. Such a browser may write there and
// nearly nowhere else, but we may write everywhere. If somebody takes over the
// browser, links in its folder could make us read or change other files for them. So
// in there we go from one directory to the next and follow no links, also not those
// that appear in the meantime.
//
// The folder itself, such as ~/snap/firefox, belongs to snapd: a browser may change
// only "common" and the folder of its version, which are in there.
#pragma once

#include <QByteArray>
#include <QString>

namespace vtoken::setup::snapfolder {

/// Whether this is a path in there. The functions below are only for those; those of
/// files.h use them by themselves.
bool contains(const QString &path);

bool exists(const QString &path);
QByteArray read(const QString &path);
void write(const QString &path, const QByteArray &content);
void makeDirectory(const QString &path);
void remove(const QString &path);

} // namespace vtoken::setup::snapfolder
