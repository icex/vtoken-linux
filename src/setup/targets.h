// SPDX-License-Identifier: GPL-3.0-or-later
//
// The browsers of this user that vTOKEN can be connected to.
#pragma once

#include "state.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace vtoken::setup {

struct Target {
    enum class Kind {
        Nss,       ///< paths are NSS databases
        Extension, ///< paths are native messaging manifests
    };
    QString id;   ///< for the command line
    QString name; ///< of the browser, or of all the browsers that share the paths
    Kind kind;
    QStringList paths;
};

QList<Target> targets();

/// A browser that has run here and cannot load our module, because it was
/// installed with Flatpak or Snap.
struct SandboxedBrowser {
    QString name;
    QString system; ///< "Flatpak" or "Snap"
};
QList<SandboxedBrowser> sandboxedBrowsers();

/// The state of every path; NotConnected if they differ, as something is missing then.
State state(const Target &target);

enum class Change {
    Connect,
    Disconnect,
    DisconnectOurs, ///< not what belongs to another installation that is still there
};

/// Changes every path of the target and checks the result. Does as much as
/// possible before it throws Failure. False if something was left alone.
bool apply(Change change, const Target &target);

} // namespace vtoken::setup
