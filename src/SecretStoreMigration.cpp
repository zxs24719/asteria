#include "SecretStoreMigration.h"

#include <sodium.h>

namespace {
struct WipingSecret {
    QByteArray value;

    ~WipingSecret()
    {
        if (!value.isEmpty())
            sodium_memzero(value.data(), static_cast<size_t>(value.size()));
    }
};

void setMigrationError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

bool secretsMatch(QByteArrayView first, QByteArrayView second)
{
    if (first.size() != second.size())
        return false;
    if (first.isEmpty())
        return true;
    return sodium_memcmp(first.data(), second.data(),
                         static_cast<size_t>(first.size())) == 0;
}
} // namespace

SecretMigrationOutcome migrateSecret(
    SecretStore &source,
    QByteArrayView sourceUnlockCredential,
    SecretStore &destination,
    QByteArrayView destinationUnlockCredential,
    const QString &identifier,
    MissingSecretErrorPredicate destinationReportsMissingSecret,
    QString *error)
{
    if (error)
        error->clear();
    if (identifier.trimmed().isEmpty() || !destinationReportsMissingSecret) {
        setMigrationError(error, QStringLiteral("A secret identifier and destination missing-entry policy are required"));
        return SecretMigrationOutcome::Failed;
    }
    if (sodium_init() < 0) {
        setMigrationError(error, QStringLiteral("The cryptographic library could not be initialised"));
        return SecretMigrationOutcome::Failed;
    }

    WipingSecret sourceValue;
    QString sourceError;
    if (!source.secret(identifier, sourceUnlockCredential,
                       &sourceValue.value, &sourceError)) {
        if (!sourceValue.value.isEmpty())
            sodium_memzero(sourceValue.value.data(),
                           static_cast<size_t>(sourceValue.value.size()));
        setMigrationError(error, QStringLiteral("Could not read the source credential: %1")
                                     .arg(sourceError));
        return SecretMigrationOutcome::Failed;
    }

    WipingSecret existingDestination;
    QString destinationError;
    const bool destinationAlreadyContains =
        destination.secret(identifier, destinationUnlockCredential,
                          &existingDestination.value, &destinationError);
    if (destinationAlreadyContains) {
        if (!secretsMatch(QByteArrayView(sourceValue.value),
                          QByteArrayView(existingDestination.value))) {
            setMigrationError(error, QStringLiteral("The destination already contains a different credential; it was not overwritten"));
            return SecretMigrationOutcome::Failed;
        }
    } else {
        if (!existingDestination.value.isEmpty())
            sodium_memzero(existingDestination.value.data(),
                           static_cast<size_t>(existingDestination.value.size()));
        if (!destinationReportsMissingSecret(destinationError)) {
            setMigrationError(error, QStringLiteral("Could not check the destination credential: %1")
                                         .arg(destinationError));
            return SecretMigrationOutcome::Failed;
        }

        QString writeError;
        if (!destination.setSecret(identifier, QByteArrayView(sourceValue.value),
                                   destinationUnlockCredential, &writeError)) {
            setMigrationError(error, QStringLiteral("Could not write the destination credential: %1")
                                         .arg(writeError));
            return SecretMigrationOutcome::Failed;
        }

        WipingSecret verifiedDestination;
        QString verifyError;
        if (!destination.secret(identifier, destinationUnlockCredential,
                                &verifiedDestination.value, &verifyError)) {
            setMigrationError(error, QStringLiteral("The destination credential was written but could not be verified: %1")
                                         .arg(verifyError));
            return SecretMigrationOutcome::Failed;
        }
        if (!secretsMatch(QByteArrayView(sourceValue.value),
                          QByteArrayView(verifiedDestination.value))) {
            setMigrationError(error, QStringLiteral("The destination credential did not match the source; the source was retained"));
            return SecretMigrationOutcome::Failed;
        }
    }

    QString removalError;
    if (!source.removeSecret(identifier, sourceUnlockCredential, &removalError)) {
        setMigrationError(error, QStringLiteral("The destination copy is verified, but the source credential could not be removed: %1. Both copies remain; retry migration to finish cleanup")
                                     .arg(removalError));
        return SecretMigrationOutcome::DestinationVerifiedSourceRetained;
    }

    return SecretMigrationOutcome::Migrated;
}
