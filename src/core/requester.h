// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "snaps.h"

#include <QString>

#include <sys/types.h>

namespace vtoken {

/// A program that wants a signature, as far as the user should know it.
struct Requester {
    QString name; ///< "Brave", or the file name of a program we do not know; never empty
    QString icon = {}; ///< from its desktop file; may be empty
    bool isFileName = false; ///< the name is that of a file, because we do not know the program
    bool isBrowser = false;
    /// Signs on the thread that also does all its networking, so it cannot show
    /// the sign-in page meanwhile. See "Firefox" in docs/design.md.
    bool isFirefoxFamily = false;
    /// vtoken-sign, the only one that has a document to show. What another program says
    /// about a document could be anything.
    bool isSigningPage = false;
};

/// Works out who that is from the program's file name. Anybody can choose a
/// file name, so this is information for the user and no protection. But if `snap`
/// is not null, the request came through the socket of that browser from Snap. Then
/// it is always that browser, whatever the file is called: it may have been taken over.
Requester identifyRequester(pid_t pid, const snaps::Snap *snap);

/// The same for a program that is not running, such as /usr/lib/firefox/firefox.
Requester describeProgram(const QString &executable);

/// What all processes of a program have in common: the path of its file. If that is
/// hidden, each process counts as a program. A browser from Snap is one program, however
/// many files it has.
QString programOf(pid_t pid, const snaps::Snap *snap);

} // namespace vtoken
