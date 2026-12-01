#pragma once

namespace Asteria {

enum class NetworkReachabilityHint {
    Unknown,
    Disconnected,
    Local,
    Site,
    Online
};

inline constexpr int MaximumAutomaticMessageRetries = 4;

constexpr bool shouldPauseAutomaticMessageRetries(
    NetworkReachabilityHint reachability) noexcept
{
    // Only an explicit OS-level Disconnected state pauses the timer.
    // Unknown is not proof that the network is unavailable.
    return reachability == NetworkReachabilityHint::Disconnected;
}

constexpr bool isAutomaticMessageRetryAllowed(int attempt) noexcept
{
    return attempt >= 1 && attempt <= MaximumAutomaticMessageRetries;
}

constexpr int automaticMessageRetryDelayMs(int attempt) noexcept
{
    switch (attempt) {
    case 1: return 2000;
    case 2: return 5000;
    case 3: return 15000;
    default: return attempt >= 4 ? 30000 : 0;
    }
}

} // namespace Asteria
