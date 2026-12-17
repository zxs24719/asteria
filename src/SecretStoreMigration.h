#pragma once

#include "SecretStore.h"

#include <QStringList>

using MissingSecretErrorPredicate = bool (*)(const QString &error);

enum class SecretMigrationOutcome {
    Failed,
    Migrated,
    DestinationVerifiedSourceRetained
};

// Probe a candidate list and return only identifiers that exist in the source.
// Missing entries are skipped; any other provider error aborts and clears the result.
bool collectExistingSecretIdentifiers(
    SecretStore &source,
    QByteArrayView sourceUnlockCredential,
    const QStringList &candidateIdentifiers,
    MissingSecretErrorPredicate sourceReportsMissingSecret,
    QStringList *existingIdentifiers,
    QString *error = nullptr);

// Stage and verify every destination copy before removing any source entry.
// If source cleanup fails, sourceCleanupPending receives the failed and
// not-yet-attempted identifiers so the caller can retry only those entries.
// Earlier successful removals are not rolled back.
SecretMigrationOutcome migrateSecrets(
    SecretStore &source,
    QByteArrayView sourceUnlockCredential,
    SecretStore &destination,
    QByteArrayView destinationUnlockCredential,
    const QStringList &identifiers,
    MissingSecretErrorPredicate destinationReportsMissingSecret,
    QStringList *sourceCleanupPending = nullptr,
    QString *error = nullptr);

// Convenience wrapper for migrating exactly one secret.
SecretMigrationOutcome migrateSecret(
    SecretStore &source,
    QByteArrayView sourceUnlockCredential,
    SecretStore &destination,
    QByteArrayView destinationUnlockCredential,
    const QString &identifier,
    MissingSecretErrorPredicate destinationReportsMissingSecret,
    QString *error = nullptr);
