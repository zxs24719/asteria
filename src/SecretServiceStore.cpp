#if defined(__linux__) && !defined(__ANDROID__)
#include <libsecret/secret.h>
#include <sodium.h>
#endif

#include "SecretStore.h"

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)

#include <utility>

namespace {
const SecretSchema AsteriaSecretSchema = {
    "org.asteria.SecretStore",
    SECRET_SCHEMA_NONE,
    {
        { "identifier", SECRET_SCHEMA_ATTRIBUTE_STRING },
        { nullptr, static_cast<SecretSchemaAttributeType>(0) }
    }
};

void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

QString errorMessage(const GError *error, const QString &fallback)
{
    return error ? QString::fromUtf8(error->message) : fallback;
}

bool validIdentifier(const QString &identifier)
{
    const QByteArray encoded = identifier.toUtf8();
    return !identifier.trimmed().isEmpty()
        && !identifier.contains(QChar::Null)
        && !encoded.isEmpty()
        && encoded.size() <= 512;
}

bool decodePassword(const gchar *stored, QByteArray *decoded, QString *error)
{
    if (!stored || !decoded) {
        setError(error, QStringLiteral("The secret was not found in the system keyring"));
        return false;
    }

    QByteArray encoded(stored);
    *decoded = QByteArray::fromBase64(
        encoded, QByteArray::AbortOnBase64DecodingErrors);
    const bool valid = decoded->toBase64() == encoded;
    if (!encoded.isEmpty())
        sodium_memzero(encoded.data(), static_cast<size_t>(encoded.size()));
    if (!valid) {
        decoded->clear();
        setError(error, QStringLiteral("The system keyring entry has an invalid encoding"));
        return false;
    }
    return true;
}
} // namespace

bool SecretServiceStore::setSecret(const QString &identifier,
                                   QByteArrayView secretValue,
                                   QByteArrayView unlockCredential,
                                   QString *error)
{
    if (error)
        error->clear();
    Q_UNUSED(unlockCredential)
    if (!validIdentifier(identifier)) {
        setError(error, QStringLiteral("The secret identifier is invalid"));
        return false;
    }

    QByteArray encoded = QByteArray(secretValue.data(), secretValue.size()).toBase64();
    const QByteArray id = identifier.toUtf8();
    GError *serviceError = nullptr;
    const gboolean stored = secret_password_store_sync(
        &AsteriaSecretSchema,
        SECRET_COLLECTION_DEFAULT,
        "Asteria XMPP secret",
        encoded.constData(),
        nullptr,
        &serviceError,
        "identifier", id.constData(),
        nullptr);
    sodium_memzero(encoded.data(), static_cast<size_t>(encoded.size()));

    if (!stored) {
        setError(error, errorMessage(serviceError,
                                     QStringLiteral("The system keyring rejected the secret")));
        if (serviceError)
            g_error_free(serviceError);
        return false;
    }
    if (serviceError)
        g_error_free(serviceError);
    return true;
}

bool SecretServiceStore::secret(const QString &identifier,
                                QByteArrayView unlockCredential,
                                QByteArray *value,
                                QString *error) const
{
    if (error)
        error->clear();
    Q_UNUSED(unlockCredential)
    if (!validIdentifier(identifier) || !value) {
        setError(error, QStringLiteral("A valid secret identifier and output are required"));
        return false;
    }
    value->clear();

    const QByteArray id = identifier.toUtf8();
    GError *serviceError = nullptr;
    gchar *stored = secret_password_lookup_sync(
        &AsteriaSecretSchema,
        nullptr,
        &serviceError,
        "identifier", id.constData(),
        nullptr);

    if (serviceError) {
        setError(error, errorMessage(serviceError,
                                     QStringLiteral("The system keyring lookup failed")));
        g_error_free(serviceError);
        if (stored)
            secret_password_free(stored);
        return false;
    }
    if (!stored) {
        setError(error, QStringLiteral("The secret was not found in the system keyring"));
        return false;
    }

    QByteArray decoded;
    const bool decodedSuccessfully = decodePassword(stored, &decoded, error);
    secret_password_free(stored);
    if (!decodedSuccessfully)
        return false;
    *value = std::move(decoded);
    return true;
}

bool SecretServiceStore::removeSecret(const QString &identifier,
                                      QByteArrayView unlockCredential,
                                      QString *error)
{
    if (error)
        error->clear();
    Q_UNUSED(unlockCredential)
    if (!validIdentifier(identifier)) {
        setError(error, QStringLiteral("The secret identifier is invalid"));
        return false;
    }

    const QByteArray id = identifier.toUtf8();
    GError *serviceError = nullptr;
    const gboolean removed = secret_password_clear_sync(
        &AsteriaSecretSchema,
        nullptr,
        &serviceError,
        "identifier", id.constData(),
        nullptr);
    if (serviceError) {
        setError(error, errorMessage(serviceError,
                                     QStringLiteral("The system keyring could not remove the secret")));
        g_error_free(serviceError);
        return false;
    }
    if (!removed) {
        setError(error, QStringLiteral("The secret was not found in the system keyring"));
        return false;
    }
    return true;
}

#endif
