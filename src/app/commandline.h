// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>
#include <QStringList>

namespace vtoken {

/// What a start of vtoken asks for.
struct Command {
    enum class Action {
        ShowWindow, ///< the sign-in window, like the original
        StayInBackground,
        SignIn,
        SignPdf,
        ConnectBrowsers,
    };
    Action action = Action::ShowWindow;
    QString file; ///< for SignPdf: absolute path; empty lets the user choose
};

/// Reads this process's own command line. Prints the help, the version or a
/// complaint and exits if that is all there is to do.
Command readOwnCommandLine();

/// Reads the command line of a later start, which has passed
/// readOwnCommandLine() over there already.
Command readCommandLine(const QStringList &arguments, const QString &workingDirectory);

} // namespace vtoken
