#pragma once

#include "SecretStore.h"

using MissingSecretErrorPredicate = bool (*)(const QString &error);

enum class SecretMigrationOutcome {
    Failed,
    Migrated,
    DestinationVerifiedSourceRetained
};

// Copies one secret to a destination provider, verifies the stored bytes, and
// only then removes the source. An identical destination copy makes retries safe.
SecretMigrationOutcome migrateSecret(
    SecretStore &source,
    QByteArrayView sourceUnlockCredential,
    SecretStore &destination,
    QByteArrayView destinationUnlockCredential,
    const QString &identifier,
    MissingSecretErrorPredicate destinationReportsMissingSecret,
    QString *error = nullptr);
