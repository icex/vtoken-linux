// SPDX-License-Identifier: GPL-3.0-or-later
//
// The browsers of this user that vTOKEN can be connected to.
#pragma once

#include "snaps.h"
#include "state.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace vtoken::setup {

struct Target {
    QString id;   ///< for the command line
    QString name; ///< of the browser, or of all the browsers that share the databases
    QStringList paths; ///< of the NSS databases
    QString module;    ///< the file that this browser gets
    const snaps::Snap *snap = nullptr; ///< if the browser is from there
    QStringList problems = {}; ///< why some of its databases may be missing here
    bool isHidden = false;     ///< only for those who ask for it by its ID
};

/// Never throws. What is wrong with one browser is in its problems.
QList<Target> targets();

/// A browser that has run here and cannot reach the app, because Flatpak keeps it
/// from doing so.
struct SandboxedBrowser {
    QString name;
    QString system; ///< "Flatpak"
};
QList<SandboxedBrowser> sandboxedBrowsers();

/// The state of every path. If they differ, something is missing: Incomplete if the app
/// answers the browser all the same, else NotConnected. Throws Failure if it cannot be found out.
State state(const Target &target);

enum class Change {
    Connect,
    Disconnect,
    DisconnectOurs, ///< not what belongs to another installation that is still there
};

/// Changes every path of the target and checks the result. Does as much as
/// possible before it throws Failure. False if something was left alone.
bool apply(Change change, const Target &target);

/// Brings the copies of the module that browsers have to this version: as many as
/// possible before it throws Failure.
void updateCopies();

/// So that a browser from Snap that comes back one day has to be connected again.
void forgetRemovedSnaps();

} // namespace vtoken::setup
