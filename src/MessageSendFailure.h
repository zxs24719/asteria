#pragma once

namespace Asteria {

enum class MessageSendErrorKind {
    SocketWrite,
    Disconnected,
    Encryption,
    Unknown
};

enum class MessageSendFailureCategory {
    TemporaryConnection,
    EncryptionRequiresAttention,
    Unclassified
};

// Only transport failures are classified as transient. Encryption failures
// may require a trust/session/configuration change; unknown errors stay
// conservative and are never automatically treated as retryable.
constexpr MessageSendFailureCategory classifyMessageSendFailure(
    MessageSendErrorKind kind) noexcept
{
    switch (kind) {
    case MessageSendErrorKind::SocketWrite:
    case MessageSendErrorKind::Disconnected:
        return MessageSendFailureCategory::TemporaryConnection;
    case MessageSendErrorKind::Encryption:
        return MessageSendFailureCategory::EncryptionRequiresAttention;
    case MessageSendErrorKind::Unknown:
        return MessageSendFailureCategory::Unclassified;
    }
    return MessageSendFailureCategory::Unclassified;
}

} // namespace Asteria
