// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <QDateTime>
#include <QString>

#include <algorithm>
#include <chrono>

namespace vtoken::Countdown {

/// How often to look at the clock so that no second is skipped.
constexpr std::chrono::milliseconds Refresh{200};

/// The time left until then as mm:ss, never negative. The last second shown is
/// 00:01, and 00:00 means that the time is up.
inline QString text(const QDateTime &end)
{
    const qint64 seconds = std::max<qint64>(0, (QDateTime::currentDateTimeUtc().msecsTo(end) + 999) / 1000);
    return QStringLiteral("%1:%2").arg(seconds / 60, 2, 10, QLatin1Char('0')).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

} // namespace vtoken::Countdown
