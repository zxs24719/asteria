#pragma once

namespace Asteria {

// Platforms without the desktop Secret Service must make an explicit
// first-run choice instead of silently selecting a password-persistence mode.
[[nodiscard]] constexpr bool requiresFirstRunCredentialProviderChoice(
    bool hasExplicitChoice, bool systemKeyringAvailable) noexcept
{
    return !hasExplicitChoice && !systemKeyringAvailable;
}

} // namespace Asteria
