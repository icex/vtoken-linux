// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

namespace vtoken::sign {

/// Lets the program go on without its caller, who waits for it to end or to
/// close its output.
class Background
{
public:
    /// Returns in a new process, in a session of its own. The process that the
    /// caller has started waits for ready(), and then ends with status 0. If
    /// the new process ends without that, it passes on the status. Call this
    /// before there are threads. Throws std::system_error.
    Background();

    /// From now on, nothing comes from or goes to where the caller could
    /// notice it.
    void ready();

private:
    int m_waiting = -1; ///< the caller's process reads the other end
};

} // namespace vtoken::sign
