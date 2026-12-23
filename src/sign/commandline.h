// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QString>

namespace vtoken::sign {

struct CommandLine {
    QString file; ///< absolute; empty if there is none
    QString name; ///< to show, and to name the signed copy after
    bool take = false;
    bool refetched = false;
    bool printUrl = false;
};

/// Ends the program for --help, --version and wrong usage.
CommandLine parseCommandLine(int argc, char **argv);

} // namespace vtoken::sign
