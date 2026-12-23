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

/// Connected only if every path is.
State state(const Target &target);

/// Connects or disconnects every path of the target and checks the result.
/// Does as much as possible before it throws Failure.
void setConnected(const Target &target, bool connected);

} // namespace vtoken::setup
