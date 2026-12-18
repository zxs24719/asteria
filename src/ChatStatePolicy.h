#pragma once

#include <optional>

namespace Asteria {

enum class LocalChatState {
    None,
    Active,
    Composing,
    Paused,
    Gone
};

// Return a notification only when the advertised state changes.
// Repeated keystrokes do not generate one stanza per character.
inline std::optional<LocalChatState> chatStateForComposerChange(
    LocalChatState current, bool hasText)
{
    if (hasText) {
        if (current != LocalChatState::Composing)
            return LocalChatState::Composing;
        return std::nullopt;
    }

    if (current == LocalChatState::Composing || current == LocalChatState::Paused)
        return LocalChatState::Active;
    return std::nullopt;
}

inline std::optional<LocalChatState> chatStateForPauseTimeout(LocalChatState current)
{
    if (current == LocalChatState::Composing)
        return LocalChatState::Paused;
    return std::nullopt;
}

} // namespace Asteria
