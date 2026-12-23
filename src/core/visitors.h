// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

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
/// process gets a line only for what is new.
class Visitors
{
public:
    /// Whether there is a token.
    void hasAsked(const ProcessId &process);
    /// What is on it.
    void hasRead(const ProcessId &process, const Token &token);

private:
    /// Which generation each of them has read last.
    std::map<ProcessId, std::optional<quint32>> m_known;
};

} // namespace vtoken
