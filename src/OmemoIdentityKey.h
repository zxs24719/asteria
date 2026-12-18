#pragma once

#include <QByteArray>
#include <QString>

#include <optional>

namespace Asteria {

inline std::optional<QByteArray> decodeOmemoIdentityKeyHex(const QString &hex)
{
    if (hex.isEmpty() || (hex.size() % 2) != 0 || hex.size() > 1024)
        return std::nullopt;

    const QByteArray encoded = hex.toLatin1();
    if (encoded.size() != hex.size())
        return std::nullopt;

    const QByteArray key = QByteArray::fromHex(encoded);
    if (key.isEmpty() || key.toHex() != encoded.toLower())
        return std::nullopt;

    return key;
}

} // namespace Asteria
