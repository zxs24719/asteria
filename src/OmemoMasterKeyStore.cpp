#include "OmemoMasterKeyStore.h"

#include <QDir>
#include <QFileDevice>
#include <QFileInfo>
#include <QLockFile>

#include <sodium.h>

namespace {
class WipingBytes final
{
public:
    QByteArray value;

    ~WipingBytes()
    {
        if (!value.isEmpty()) {
            value.detach();
            sodium_memzero(value.data(), static_cast<size_t>(value.size()));
        }
    }
};

void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

bool isMissingEntryError(const QString &error)
{
    return error == QStringLiteral("The requested secret does not exist")
        || error == QStringLiteral("The secret was not found in the Secret Service provider");
}

bool preparePrivateDirectory(const QString &path, QString *error)
{
    if (path.isEmpty() || !QDir().mkpath(path)) {
        setError(error, QStringLiteral("The OMEMO master-key lock directory could not be created"));
        return false;
    }
#ifdef Q_OS_UNIX
    if (!QFile::setPermissions(path, QFileDevice::ReadOwner
                                    | QFileDevice::WriteOwner
                                    | QFileDevice::ExeOwner)) {
        setError(error, QStringLiteral("The OMEMO master-key lock directory permissions could not be restricted"));
        return false;
    }
#endif
    return true;
}

bool initSodium(QString *error)
{
    if (sodium_init() < 0) {
        setError(error, QStringLiteral("libsodium initialisation failed"));
        return false;
    }
    return true;
}

void wipe(QByteArray *bytes)
{
    if (!bytes || bytes->isEmpty())
        return;
    bytes->detach();
    sodium_memzero(bytes->data(), static_cast<size_t>(bytes->size()));
    bytes->clear();
}
} // namespace

bool OmemoMasterKeyStore::loadOrCreate(SecretStore &store,
                                       const QString &accountBareJid,
                                       const QString &lockFilePath,
                                       QByteArrayView unlockCredential,
                                       QByteArray *masterKey,
                                       Result *result,
                                       QString *error)
{
    if (error)
        error->clear();
    if (result)
        *result = Result::Existing;
    if (masterKey)
        wipe(masterKey);

    const QString identifier = secretIdentifierForAccount(
        accountBareJid, QStringLiteral("xmpp-omemo-master-key"));
    if (identifier.isEmpty() || lockFilePath.trimmed().isEmpty() || !masterKey) {
        setError(error, QStringLiteral("A valid bare account JID, private lock path and key output are required"));
        return false;
    }
    if (!initSodium(error))
        return false;
    if (!preparePrivateDirectory(QFileInfo(lockFilePath).absolutePath(), error))
        return false;

    QLockFile lock(lockFilePath);
    lock.setStaleLockTime(30000);
    if (!lock.tryLock(5000)) {
        setError(error, QStringLiteral("Could not acquire the account OMEMO master-key lock"));
        return false;
    }

    WipingBytes stored;
    QString storeError;
    if (store.secret(identifier, unlockCredential, &stored.value, &storeError)) {
        if (stored.value.size() != KeySize) {
            setError(error, QStringLiteral("The stored OMEMO master key has an invalid length; it was not replaced"));
            return false;
        }
        *masterKey = stored.value;
        return true;
    }

    if (!isMissingEntryError(storeError)) {
        setError(error, storeError.isEmpty()
                            ? QStringLiteral("The protected OMEMO master-key provider failed")
                            : storeError);
        return false;
    }

    WipingBytes generated;
    generated.value.resize(KeySize);
    randombytes_buf(generated.value.data(), static_cast<size_t>(generated.value.size()));
    if (!store.setSecret(identifier, generated.value, unlockCredential, &storeError)) {
        setError(error, storeError.isEmpty()
                            ? QStringLiteral("The protected provider could not save the new OMEMO master key")
                            : storeError);
        return false;
    }

    // Read-after-write catches provider failures and prevents a caller from
    // proceeding with a key that was not durably stored under this account.
    WipingBytes verified;
    if (!store.secret(identifier, unlockCredential, &verified.value, &storeError)) {
        setError(error, storeError.isEmpty()
                            ? QStringLiteral("The new OMEMO master key could not be verified after storage")
                            : storeError);
        return false;
    }
    if (verified.value.size() != KeySize
        || sodium_memcmp(verified.value.constData(), generated.value.constData(), KeySize) != 0) {
        setError(error, QStringLiteral("The protected provider returned a different OMEMO master key after storage"));
        return false;
    }

    *masterKey = verified.value;
    if (result)
        *result = Result::Created;
    return true;
}
