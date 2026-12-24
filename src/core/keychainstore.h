// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "sessionstore.h"
#include "settings.h"

#include <QObject>

namespace vtoken {

/// The password store of the desktop: KWallet, GNOME Keyring or another one
/// with their interfaces. There is no replacement if none of them is running;
/// then the session ends with the app.
class KeychainStore : public SessionStore
{
public:
    /// Removes what could not be removed the last time.
    KeychainStore();

    bool isEmpty() const override;
    void load(QObject *context, const std::function<void(const Secret &)> &done) override;
    void save(const Secret &session) override;
    void remove(const std::function<void()> &failed) override;

private:
    Settings m_settings;
    // Reasons to leave the store alone until the next start. It may have asked the
    // user for its password, and the user may have said no.
    bool m_isUnreadable = false;
    bool m_isUnwritable = false;
    int m_lastJob = 0; ///< one follows the other, so it decides what is in the store in the end
    QObject m_context; ///< of what is under way
};

} // namespace vtoken
