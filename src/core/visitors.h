// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "ratelimit.h"
#include "snaps.h"

#include <QtGlobal>

#include <compare>
#include <map>
#include <optional>

#include <sys/types.h>

namespace vtoken {

class Token;

/// Tells processes apart that have had the same pid, one after the other.
struct ProcessId {
    pid_t pid = 0;
    quint64 startedAt = 0; ///< in the kernel's clock ticks; 0 if it has ended already

    /// Of the process that has this pid now.
    static ProcessId of(pid_t pid);
    bool isRunning() const { return startedAt != 0 && *this == of(pid); }

    auto operator<=>(const ProcessId &) const = default;
};

/// The programs that use the module, for the log: it has to show whether a
/// browser has come as far as to the certificates. They ask all the time, so a
/// process gets a line only for what is new, and a program only so many lines.
class Visitors
{
public:
    explicit Visitors(const CoreOptions &options = {});

    /// Whether there is a token. `snap` is the browser through whose socket, or null.
    void hasAsked(const ProcessId &process, const snaps::Snap *snap = nullptr);
    /// What is on it.
    void hasRead(const ProcessId &process, const Token &token, const snaps::Snap *snap = nullptr);

private:
    void log(const ProcessId &process, const snaps::Snap *snap, const QString &news);

    /// Which generation each of them has read last.
    std::map<ProcessId, std::optional<quint32>> m_known;
    RateLimit m_rateLimit;
};

} // namespace vtoken
