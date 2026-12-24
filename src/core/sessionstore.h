// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "secret.h"

#include <functional>

class QObject;

namespace vtoken {

/// Where webSIGN's session is while the app does not run. Whoever has it counts
/// as signed in, though not without a code for every signature.
class SessionStore
{
public:
    virtual ~SessionStore() = default;

    /// As far as we know. Looking into it may take a password of the user.
    virtual bool isEmpty() const = 0;
    /// Calls back later, with an empty session if there is none to be had, and
    /// not at all once the context is destroyed.
    virtual void load(QObject *context, const std::function<void(const Secret &)> &done) = 0;
    virtual void save(const Secret &session) = 0;
    /// Calls back later if the session is still there. Nobody will use it any more, and
    /// the next start of the app tries to remove it again.
    virtual void remove(const std::function<void()> &failed) = 0;
};

} // namespace vtoken
