#pragma once

#include "SecretStore.h"

#include <QByteArray>
#include <QByteArrayView>
#include <QString>

class OmemoMasterKeyStore final
{
public:
    static constexpr qsizetype KeySize = 32;

    enum class Result {
        Existing,
        Created
    };

    // Reads the account's master key from the caller-selected protected
    // SecretStore. A fresh key is generated only when the provider explicitly
    // reports a missing entry. The lock path must be private to this account.
    static bool loadOrCreate(SecretStore &store,
                             const QString &accountBareJid,
                             const QString &lockFilePath,
                             QByteArrayView unlockCredential,
                             QByteArray *masterKey,
                             Result *result = nullptr,
                             QString *error = nullptr);
};
