// SPDX-License-Identifier: GPL-3.0-or-later
//
// Who may talk to the server. Any web site can make the browser send requests
// to 127.0.0.1, and any local program can connect to it, so a request has to
// prove that it comes from the page this process has opened. The rules are
// under "Loopback protections" in docs/design.md.
#pragma once

#include "http.h"

#include <chrono>
#include <functional>
#include <mutex>

namespace vtoken::sign {

class AccessGuard
{
public:
    using Clock = std::chrono::steady_clock;
    static constexpr std::chrono::minutes LaunchCodeLifetime{2};

    explicit AccessGuard(quint16 port, std::function<Clock::time_point()> now = &Clock::now);

    /// The address to open in the browser. It contains the launch code.
    QString launchUrl() const;

    /// Exchanges the launch code for the session key. Throws
    /// errors::badCode if the code is wrong, late, or was used before.
    QByteArray openSession(QByteArrayView launchCode);

    bool admits(const HttpRequest &request) const;

private:
    bool comesFromOurPage(const HttpRequest &request) const;

    const QByteArray m_authority; ///< 127.0.0.1:<port>
    const QByteArray m_launchCode;
    const QByteArray m_sessionKey;
    const std::function<Clock::time_point()> m_now;
    const Clock::time_point m_launchCodeExpiry;
    std::mutex m_mutex;
    bool m_launchCodeUsed = false;
};

} // namespace vtoken::sign
