#pragma once

#include <QByteArray>
#include <QString>
#include <QStringList>

#include <optional>

namespace Asteria {

inline std::optional<QByteArray> decodeOmemoIdentityKeyHex(const QString &hex)
{
    // XEP-0384 OMEMO 2 IdentityKeys are 32-byte Curve25519 public keys.
    if (hex.size() != 64)
        return std::nullopt;

    const QByteArray encoded = hex.toLatin1();
    if (encoded.size() != 64)
        return std::nullopt;

    const QByteArray key = QByteArray::fromHex(encoded);
    if (key.size() != 32 || key.toHex() != encoded.toLower())
        return std::nullopt;

    return key;
}

inline QString formatOmemoIdentityKeyFingerprint(const QByteArray &identityKey)
{
    if (identityKey.size() != 32)
        return {};

    const QByteArray hex = identityKey.toHex();
    QStringList groups;
    groups.reserve(8);
    for (qsizetype offset = 0; offset < hex.size(); offset += 8)
        groups.append(QString::fromLatin1(hex.mid(offset, 8)));

    return groups.join(QLatin1Char(' '));
}

} // namespace Asteria
