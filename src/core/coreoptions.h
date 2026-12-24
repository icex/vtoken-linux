// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include <chrono>

namespace vtoken {

/// What tests have to change. The app uses the defaults; none of this is a
/// setting.
struct CoreOptions {
    using Duration = std::chrono::milliseconds;

    Duration codeEntry = std::chrono::minutes(5);    ///< until the popup gives up
    Duration signInWait = std::chrono::minutes(10);  ///< until a program stops waiting for a sign-in
    Duration refusalEcho = std::chrono::seconds(3);  ///< refuse a refused browser's further requests as well
    /// How often a program may do within this time what costs the user a look at the
    /// screen, or a line in the log. Firefox asks up to eleven times by itself.
    int rateLimit = 12;
    Duration ratePeriod = std::chrono::minutes(1);
    Duration socketPatience = std::chrono::seconds(5); ///< for a program to send its request
    Duration transfer = std::chrono::seconds(30);    ///< without a byte from webSIGN, during the sign-in
    /// The same after the sign-in, when webSIGN may have to send an SMS or wait
    /// for another service. The original waits as long.
    Duration apiTransfer = std::chrono::seconds(100);
    Duration issuerFetch = std::chrono::seconds(10); ///< for one issuer certificate
    /// How often the session is renewed, or webSIGN at least asked whether it still
    /// accepts it, and how soon again after there was no answer. An access token
    /// lasts for an hour, or less if the renewal before it was some time ago.
    Duration sessionCheck = std::chrono::minutes(20);
    Duration sessionRetry = std::chrono::minutes(1);
    Duration storeUnlock = std::chrono::seconds(30); ///< for the password store, if the user waits for a sign-in
    Duration pollInterval = std::chrono::seconds(5); ///< if webSIGN does not say, and added by "slow_down"

    /// An authenticator code works once, so the one accepted last is refused
    /// without asking webSIGN. vtoken-headless has one code for every prompt.
    bool refuseUsedCode = true;
};

} // namespace vtoken
