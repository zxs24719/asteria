#include "SecretStoreMigration.h"

#include <sodium.h>

#include <QSet>

#include <utility>
#include <vector>

namespace {
void wipeSecret(QByteArray *value)
{
    if (value && !value->isEmpty())
        sodium_memzero(value->data(), static_cast<size_t>(value->size()));
    if (value)
        value->clear();
}

struct WipingSecret {
    QByteArray value;
    ~WipingSecret() { wipeSecret(&value); }
};

struct PendingMigration {
    explicit PendingMigration(QString valueIdentifier)
        : identifier(std::move(valueIdentifier))
    {
    }

    PendingMigration(const PendingMigration &) = delete;
    PendingMigration &operator=(const PendingMigration &) = delete;

    PendingMigration(PendingMigration &&other) noexcept
        : identifier(std::move(other.identifier)),
          sourceValue(std::move(other.sourceValue))
    {
    }

    PendingMigration &operator=(PendingMigration &&other) noexcept
    {
        if (this != &other) {
            wipeSecret(&sourceValue);
            identifier = std::move(other.identifier);
            sourceValue = std::move(other.sourceValue);
        }
        return *this;
    }

    ~PendingMigration() { wipeSecret(&sourceValue); }

    QString identifier;
    QByteArray sourceValue;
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

bool collectExistingSecretIdentifiers(
    SecretStore &source,
    QByteArrayView sourceUnlockCredential,
    const QStringList &candidateIdentifiers,
    MissingSecretErrorPredicate sourceReportsMissingSecret,
    QStringList *existingIdentifiers,
    QString *error)
{
    if (error)
        error->clear();
    if (existingIdentifiers)
        existingIdentifiers->clear();

    if (!existingIdentifiers || candidateIdentifiers.isEmpty()
        || !sourceReportsMissingSecret) {
        setMigrationError(error, QStringLiteral(
            "A non-empty candidate list, output list and source missing-entry policy are required"));
        return false;
    }

    QSet<QString> uniqueIdentifiers;
    for (const QString &identifier : candidateIdentifiers) {
        if (identifier.trimmed().isEmpty() || uniqueIdentifiers.contains(identifier)) {
            setMigrationError(error, QStringLiteral(
                "The candidate identifier list is empty or contains duplicates"));
            return false;
        }
        uniqueIdentifiers.insert(identifier);
    }

    if (sodium_init() < 0) {
        setMigrationError(error, QStringLiteral(
            "The cryptographic library could not be initialised"));
        return false;
    }

    for (const QString &identifier : candidateIdentifiers) {
        WipingSecret sourceValue;
        QString sourceError;
        if (!source.secret(identifier, sourceUnlockCredential,
                           &sourceValue.value, &sourceError)) {
            if (sourceReportsMissingSecret(sourceError))
                continue;

            existingIdentifiers->clear();
            setMigrationError(error, QStringLiteral(
                "Could not inspect a source credential: %1").arg(sourceError));
            return false;
        }

        existingIdentifiers->append(identifier);
    }

    return true;
}

SecretMigrationOutcome migrateSecrets(
    SecretStore &source,
    QByteArrayView sourceUnlockCredential,
    SecretStore &destination,
    QByteArrayView destinationUnlockCredential,
    const QStringList &identifiers,
    MissingSecretErrorPredicate destinationReportsMissingSecret,
    QStringList *sourceCleanupPending,
    QString *error)
{
    if (error)
        error->clear();
    if (sourceCleanupPending)
        sourceCleanupPending->clear();

    if (&source == &destination || identifiers.isEmpty()
        || !destinationReportsMissingSecret) {
        setMigrationError(error, QStringLiteral(
            "Different source and destination providers, at least one identifier, "
            "and a destination missing-entry policy are required"));
        return SecretMigrationOutcome::Failed;
    }

    QSet<QString> uniqueIdentifiers;
    for (const QString &identifier : identifiers) {
        if (identifier.trimmed().isEmpty() || uniqueIdentifiers.contains(identifier)) {
            setMigrationError(error, QStringLiteral(
                "The migration identifier list is empty or contains duplicates"));
            return SecretMigrationOutcome::Failed;
        }
        uniqueIdentifiers.insert(identifier);
    }

    if (sodium_init() < 0) {
        setMigrationError(error, QStringLiteral(
            "The cryptographic library could not be initialised"));
        return SecretMigrationOutcome::Failed;
    }

    // Phase one: read every source item, stage any missing destination item,
    // and read it back. No source item is removed during this phase.
    std::vector<PendingMigration> pending;
    pending.reserve(static_cast<size_t>(identifiers.size()));

    for (const QString &identifier : identifiers) {
        pending.emplace_back(identifier);
        PendingMigration &item = pending.back();

        QString sourceError;
        if (!source.secret(identifier, sourceUnlockCredential,
                           &item.sourceValue, &sourceError)) {
            setMigrationError(error, QStringLiteral(
                "Could not read the source credential '%1': %2")
                                      .arg(identifier, sourceError));
            return SecretMigrationOutcome::Failed;
        }

        WipingSecret existingDestination;
        QString destinationError;
        const bool destinationAlreadyContains =
            destination.secret(identifier, destinationUnlockCredential,
                               &existingDestination.value, &destinationError);
        if (destinationAlreadyContains) {
            if (!secretsMatch(QByteArrayView(item.sourceValue),
                              QByteArrayView(existingDestination.value))) {
                setMigrationError(error, QStringLiteral(
                    "The destination already contains a different credential for '%1'; "
                    "it was not overwritten")
                                          .arg(identifier));
                return SecretMigrationOutcome::Failed;
            }
            continue;
        }

        wipeSecret(&existingDestination.value);
        if (!destinationReportsMissingSecret(destinationError)) {
            setMigrationError(error, QStringLiteral(
                "Could not check the destination credential '%1': %2")
                                      .arg(identifier, destinationError));
            return SecretMigrationOutcome::Failed;
        }

        QString writeError;
        if (!destination.setSecret(identifier, QByteArrayView(item.sourceValue),
                                   destinationUnlockCredential, &writeError)) {
            setMigrationError(error, QStringLiteral(
                "Could not complete the destination write for credential '%1': %2")
                                      .arg(identifier, writeError));
            return SecretMigrationOutcome::Failed;
        }

        WipingSecret verifiedDestination;
        QString verifyError;
        if (!destination.secret(identifier, destinationUnlockCredential,
                                &verifiedDestination.value, &verifyError)) {
            setMigrationError(error, QStringLiteral(
                "The destination credential '%1' was written but could not be verified: %2")
                                      .arg(identifier, verifyError));
            return SecretMigrationOutcome::Failed;
        }
        if (!secretsMatch(QByteArrayView(item.sourceValue),
                          QByteArrayView(verifiedDestination.value))) {
            setMigrationError(error, QStringLiteral(
                "The destination credential '%1' did not match the source; "
                "the source was retained")
                                      .arg(identifier));
            return SecretMigrationOutcome::Failed;
        }
    }

    // Phase two: all destination copies are now verified. Remove source entries
    // in order; on the first failure, return the exact suffix to retry. Staged
    // destination copies are intentionally retained and make retry idempotent.
    for (size_t index = 0; index < pending.size(); ++index) {
        QString removalError;
        if (!source.removeSecret(pending[index].identifier,
                                 sourceUnlockCredential, &removalError)) {
            QStringList remaining;
            for (size_t rest = index; rest < pending.size(); ++rest)
                remaining.append(pending[rest].identifier);
            if (sourceCleanupPending)
                *sourceCleanupPending = remaining;

            setMigrationError(error, QStringLiteral(
                "All destination copies are verified, but source cleanup stopped at '%1': %2. "
                "Earlier source entries may already have been removed. Both copies remain "
                "for the failed entry, and the failed and not-yet-attempted entries retain "
                "their source copies; retry cleanup with "
                "the returned pending identifier list")
                                      .arg(pending[index].identifier, removalError));
            return SecretMigrationOutcome::DestinationVerifiedSourceRetained;
        }
    }

    return SecretMigrationOutcome::Migrated;
}

SecretMigrationOutcome migrateSecret(
    SecretStore &source,
    QByteArrayView sourceUnlockCredential,
    SecretStore &destination,
    QByteArrayView destinationUnlockCredential,
    const QString &identifier,
    MissingSecretErrorPredicate destinationReportsMissingSecret,
    QString *error)
{
    QStringList pending;
    return migrateSecrets(source, sourceUnlockCredential,
                          destination, destinationUnlockCredential,
                          QStringList{identifier}, destinationReportsMissingSecret,
                          &pending, error);
}
