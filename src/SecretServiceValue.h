#pragma once

#include <QByteArray>
#include <QString>

#include <sodium.h>

#include <cstddef>

namespace SecretServiceValue {

inline bool matchingItemsAreUnlocked(bool found, bool locked, QString *error)
{
    if (error)
        error->clear();

    if (!found) {
        if (error)
            *error = QStringLiteral("The secret was not found in the Secret Service provider");
        return false;
    }

    if (locked) {
        if (error)
            *error = QStringLiteral(
                "The matching system keyring item is still locked; its unlock prompt may have been cancelled");
        return false;
    }

    return true;
}

inline void wipe(QByteArray *buffer) noexcept
{
    if (!buffer)
        return;

    if (!buffer->isEmpty())
        sodium_memzero(buffer->data(), static_cast<std::size_t>(buffer->size()));
    buffer->clear();
}

// The plaintext copy is wiped after encoding, including when output is unavailable.
inline bool encodeBase64AndWipeInput(QByteArray &plainText, QByteArray *encoded)
{
    if (!encoded || encoded == &plainText) {
        wipe(&plainText);
        return false;
    }

    wipe(encoded);
    *encoded = plainText.toBase64();
    wipe(&plainText);
    return true;
}

// The encoded temporary and any partially decoded bytes are wiped before
// their QByteArray storage is released. A failed decode leaves no output.
inline bool decodeBase64AndWipeInput(QByteArray &encoded, QByteArray *decoded)
{
    if (!decoded || decoded == &encoded) {
        wipe(&encoded);
        return false;
    }

    wipe(decoded);
    *decoded = QByteArray::fromBase64(
        encoded, QByteArray::AbortOnBase64DecodingErrors);
    QByteArray canonicalEncoding = decoded->toBase64();
    const bool valid = canonicalEncoding == encoded;

    wipe(&canonicalEncoding);
    wipe(&encoded);
    if (!valid)
        wipe(decoded);

    return valid;
}

} // namespace SecretServiceValue
