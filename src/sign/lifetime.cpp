// SPDX-License-Identifier: GPL-3.0-or-later
#include "lifetime.h"

#include <algorithm>

namespace vtoken::sign {

void Lifetime::requestReceived(Clock::time_point now)
{
    const std::lock_guard lock(m_mutex);
    m_lastUse = now;
    m_saidGoodbye = false;
}

void Lifetime::pageOpened(Clock::time_point now)
{
    const std::lock_guard lock(m_mutex);
    m_lastUse = now;
    m_saidGoodbye = false;
    ++m_openPages;
}

void Lifetime::pageClosed(Clock::time_point now)
{
    const std::lock_guard lock(m_mutex);
    m_lastUse = now;
    m_openPages = std::max(0, m_openPages - 1);
    m_saidGoodbye = m_openPages == 0;
}

void Lifetime::prolong(Clock::time_point now)
{
    const std::lock_guard lock(m_mutex);
    m_lastUse = now;
}

bool Lifetime::isOver(Clock::time_point now) const
{
    const std::lock_guard lock(m_mutex);
    return now - m_lastUse >= (m_saidGoodbye ? Clock::duration(AfterGoodbye) : Clock::duration(WithoutRequests));
}

} // namespace vtoken::sign
