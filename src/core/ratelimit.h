// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "coreoptions.h"

#include <QDeadlineTimer>
#include <QHash>
#include <QString>

namespace vtoken {

/// Counts how often each program does something, and starts again after a while. What
/// counts as a program is for Caller to say.
class RateLimit
{
public:
    explicit RateLimit(const CoreOptions &options)
        : m_limit(options.rateLimit)
        , m_period(options.ratePeriod)
    {
    }

    /// Counts once more. By how many that is too many, so 1 only for the first of them.
    int excess(const QString &program)
    {
        m_counts.removeIf([](const auto &entry) { return entry.value().end.hasExpired(); });
        Count &count = m_counts[program];
        if (count.number == 0)
            count.end.setRemainingTime(m_period);
        ++count.number;
        return qMax(0, count.number - m_limit);
    }

    void reset(const QString &program) { m_counts.remove(program); }
    void resetAll() { m_counts.clear(); }

private:
    struct Count {
        int number = 0;
        QDeadlineTimer end;
    };

    const int m_limit;
    const CoreOptions::Duration m_period;
    QHash<QString, Count> m_counts;
};

} // namespace vtoken
