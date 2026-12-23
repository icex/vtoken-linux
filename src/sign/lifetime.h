// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <chrono>
#include <mutex>
#include <optional>

namespace vtoken::sign {

/// Decides when nobody needs the server any more.
class Lifetime
{
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::seconds AfterGoodbye{15};
    static constexpr std::chrono::minutes WithoutRequests{10};

    explicit Lifetime(Clock::time_point now) : m_lastUse(now) {}

    void requestReceived(Clock::time_point now);
    void pageOpened(Clock::time_point now);
    void pageClosed(Clock::time_point now);
    /// Starts the waiting time again, for as long as a signature is under way.
    void prolong(Clock::time_point now);

    bool isOver(Clock::time_point now) const;

private:
    mutable std::mutex m_mutex;
    Clock::time_point m_lastUse;
    /// The page can be open in several tabs, and when it is reloaded the new
    /// one may be fetched before the old one says goodbye.
    int m_openPages = 0;
    bool m_saidGoodbye = false; ///< and has not been heard of since
};

} // namespace vtoken::sign
