// SPDX-License-Identifier: GPL-3.0-or-later
//
// Not every browser can use the module where it is installed: a browser from Snap
// must not read it there, and an AppImage is not there any more when it has ended.
// They get a copy.
#pragma once

#include <QString>

namespace vtoken::setup::modulecopy {

/// The path of the module for browsers that may read everything. A copy as well,
/// if we are in an AppImage.
QString forEverybody();

/// Whether this is the path of a copy rather than of the installed module.
bool isCopy(const QString &path);

/// Makes a copy, or replaces one of another version. A browser that uses it goes
/// on with the old one until it is restarted.
void provide(const QString &path);

/// With its directory, if that is empty then.
void remove(const QString &path);

} // namespace vtoken::setup::modulecopy
