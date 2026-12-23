// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#include "state.h"

namespace vtoken {

/// For logs. What the user reads is up to the interface.
constexpr const char *problemName(Problem problem)
{
    switch (problem) {
    case Problem::None:
        return "None";
    case Problem::NoConnection:
        return "NoConnection";
    case Problem::SignInFailed:
        return "SignInFailed";
    case Problem::NoCertificate:
        return "NoCertificate";
    case Problem::UpdateRequired:
        return "UpdateRequired";
    case Problem::ServerError:
        return "ServerError";
    case Problem::WrongCode:
        return "WrongCode";
    case Problem::CodeAlreadyUsed:
        return "CodeAlreadyUsed";
    case Problem::ResendFailed:
        return "ResendFailed";
    case Problem::CertificateMismatch:
        return "CertificateMismatch";
    case Problem::TimedOut:
        return "TimedOut";
    }
    return "";
}

} // namespace vtoken
