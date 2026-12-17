#include "SecretStoreMigration.h"

#include <QMap>
#include <QTest>

class MemorySecretStore final : public SecretStore
{
public:
    QByteArray requiredUnlock;
    QMap<QString, QByteArray> values;
    bool failReads = false;
    bool failWrites = false;
    bool failRemovals = false;
    QString failRemovalIdentifier;
    QString missingError = QStringLiteral("missing");

    bool setSecret(const QString &identifier, QByteArrayView secretValue,
                   QByteArrayView unlockCredential, QString *error = nullptr) override
    {
        if (!unlockMatches(unlockCredential)) {
            setError(error, QStringLiteral("bad unlock credential"));
            return false;
        }
        if (failWrites) {
            setError(error, QStringLiteral("simulated destination write failure"));
            return false;
        }
        values.insert(identifier, QByteArray(secretValue.data(), secretValue.size()));
        if (error)
            error->clear();
        return true;
    }

    bool secret(const QString &identifier, QByteArrayView unlockCredential,
                QByteArray *value, QString *error = nullptr) const override
    {
        if (value)
            value->clear();
        if (!value) {
            setError(error, QStringLiteral("output is required"));
            return false;
        }
        if (!unlockMatches(unlockCredential)) {
            setError(error, QStringLiteral("bad unlock credential"));
            return false;
        }
        if (failReads) {
            setError(error, QStringLiteral("simulated provider read failure"));
            return false;
        }
        const auto found = values.constFind(identifier);
        if (found == values.cend()) {
            setError(error, missingError);
            return false;
        }
        *value = found.value();
        if (error)
            error->clear();
        return true;
    }

    bool removeSecret(const QString &identifier, QByteArrayView unlockCredential,
                      QString *error = nullptr) override
    {
        if (!unlockMatches(unlockCredential)) {
            setError(error, QStringLiteral("bad unlock credential"));
            return false;
        }
        if (failRemovals || identifier == failRemovalIdentifier) {
            setError(error, QStringLiteral("simulated source removal failure"));
            return false;
        }
        if (!values.remove(identifier)) {
            setError(error, missingError);
            return false;
        }
        if (error)
            error->clear();
        return true;
    }

private:
    bool unlockMatches(QByteArrayView unlockCredential) const
    {
        const QByteArray supplied(unlockCredential.data(), unlockCredential.size());
        return supplied == requiredUnlock;
    }

    static void setError(QString *error, const QString &message)
    {
        if (error)
            *error = message;
    }
};

static bool isMissingEntry(const QString &error)
{
    return error == QStringLiteral("missing");
}

class tst_SecretStoreMigration final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void collectionSkipsMissingSourceEntriesAndKeepsExistingIdentifiers()
    {
        MemorySecretStore source;
        source.values.insert(QStringLiteral("account/alice/password"),
                             QByteArray("alice secret"));
        source.values.insert(QStringLiteral("account/carol/password"),
                             QByteArray("carol secret"));
        QStringList existing{QStringLiteral("stale")};
        QString error;

        QVERIFY2(collectExistingSecretIdentifiers(
                     source, {},
                     {QStringLiteral("account/alice/password"),
                      QStringLiteral("account/bob/password"),
                      QStringLiteral("account/carol/password")},
                     isMissingEntry, &existing, &error), qPrintable(error));
        QCOMPARE(existing, QStringList({QStringLiteral("account/alice/password"),
                                        QStringLiteral("account/carol/password")}));
        QVERIFY(error.isEmpty());
    }

    void collectionDoesNotTreatProviderFailureAsMissing()
    {
        MemorySecretStore source;
        source.failReads = true;
        QStringList existing{QStringLiteral("stale")};
        QString error;

        QVERIFY(!collectExistingSecretIdentifiers(
            source, {}, {QStringLiteral("account/alice/password")},
            isMissingEntry, &existing, &error));
        QVERIFY(existing.isEmpty());
        QVERIFY(error.contains(QStringLiteral("provider read failure")));
    }

    void collectionRejectsDuplicateCandidateIdentifiers()
    {
        MemorySecretStore source;
        QStringList existing{QStringLiteral("stale")};
        QString error;

        QVERIFY(!collectExistingSecretIdentifiers(
            source, {},
            {QStringLiteral("account/alice/password"),
             QStringLiteral("account/alice/password")},
            isMissingEntry, &existing, &error));
        QVERIFY(existing.isEmpty());
        QVERIFY(error.contains(QStringLiteral("duplicates")));
    }

    void migrationVerifiesDestinationBeforeRemovingSource()
    {
        MemorySecretStore source;
        MemorySecretStore destination;
        source.values.insert(QStringLiteral("account/alice/password"),
                             QByteArray("correct horse battery staple"));
        destination.requiredUnlock = QByteArray("destination vault passphrase");

        QString error;
        const auto outcome = migrateSecret(
            source, {}, destination, QByteArrayView(destination.requiredUnlock),
            QStringLiteral("account/alice/password"), isMissingEntry, &error);

        QCOMPARE(outcome, SecretMigrationOutcome::Migrated);
        QVERIFY(error.isEmpty());
        QVERIFY(!source.values.contains(QStringLiteral("account/alice/password")));
        QCOMPARE(destination.values.value(QStringLiteral("account/alice/password")),
                 QByteArray("correct horse battery staple"));
    }

    void missingSourceDoesNotWriteDestination()
    {
        MemorySecretStore source;
        MemorySecretStore destination;

        QString error;
        const auto outcome = migrateSecret(
            source, {}, destination, {}, QStringLiteral("account/alice/password"),
            isMissingEntry, &error);

        QCOMPARE(outcome, SecretMigrationOutcome::Failed);
        QVERIFY(error.contains(QStringLiteral("source credential")));
        QVERIFY(destination.values.isEmpty());
    }

    void differentDestinationCredentialIsNeverOverwritten()
    {
        MemorySecretStore source;
        MemorySecretStore destination;
        const QString identifier = QStringLiteral("account/alice/password");
        source.values.insert(identifier, QByteArray("source password"));
        destination.values.insert(identifier, QByteArray("different destination password"));

        QString error;
        const auto outcome = migrateSecret(source, {}, destination, {}, identifier,
                                           isMissingEntry, &error);

        QCOMPARE(outcome, SecretMigrationOutcome::Failed);
        QVERIFY(error.contains(QStringLiteral("different credential")));
        QCOMPARE(source.values.value(identifier), QByteArray("source password"));
        QCOMPARE(destination.values.value(identifier), QByteArray("different destination password"));
    }

    void identicalDestinationCopyAllowsSafeRetry()
    {
        MemorySecretStore source;
        MemorySecretStore destination;
        const QString identifier = QStringLiteral("account/alice/password");
        const QByteArray password("same saved password");
        source.values.insert(identifier, password);
        destination.values.insert(identifier, password);

        QString error;
        const auto outcome = migrateSecret(source, {}, destination, {}, identifier,
                                           isMissingEntry, &error);

        QCOMPARE(outcome, SecretMigrationOutcome::Migrated);
        QVERIFY(error.isEmpty());
        QVERIFY(!source.values.contains(identifier));
        QCOMPARE(destination.values.value(identifier), password);
    }

    void destinationWriteFailureRetainsSource()
    {
        MemorySecretStore source;
        MemorySecretStore destination;
        const QString identifier = QStringLiteral("account/alice/password");
        source.values.insert(identifier, QByteArray("source password"));
        destination.failWrites = true;

        QString error;
        const auto outcome = migrateSecret(source, {}, destination, {}, identifier,
                                           isMissingEntry, &error);

        QCOMPARE(outcome, SecretMigrationOutcome::Failed);
        QVERIFY(error.contains(QStringLiteral("destination write")));
        QCOMPARE(source.values.value(identifier), QByteArray("source password"));
        QVERIFY(destination.values.isEmpty());
    }

    void destinationReadFailureFailsClosed()
    {
        MemorySecretStore source;
        MemorySecretStore destination;
        const QString identifier = QStringLiteral("account/alice/password");
        source.values.insert(identifier, QByteArray("source password"));
        destination.failReads = true;

        QString error;
        const auto outcome = migrateSecret(source, {}, destination, {}, identifier,
                                           isMissingEntry, &error);

        QCOMPARE(outcome, SecretMigrationOutcome::Failed);
        QVERIFY(error.contains(QStringLiteral("check the destination")));
        QCOMPARE(source.values.value(identifier), QByteArray("source password"));
        QVERIFY(destination.values.isEmpty());
    }

    void batchMigrationCopiesAllAccountsAndPurposesBeforeSourceCleanup()
    {
        MemorySecretStore source;
        MemorySecretStore destination;
        destination.requiredUnlock = QByteArray("destination provider unlock");

        const QStringList identifiers {
            QStringLiteral("account/alice-digest/xmpp-password"),
            QStringLiteral("account/bob-digest/xmpp-password"),
            QStringLiteral("account/alice-digest/omemo-identity")
        };
        const QList<QByteArray> values {
            QByteArray("alice password"),
            QByteArray("bob password"),
            QByteArray("alice OMEMO private identity material")
        };
        for (qsizetype index = 0; index < identifiers.size(); ++index)
            source.values.insert(identifiers.at(index), values.at(index));

        QStringList pendingCleanup;
        QString error;
        const auto outcome = migrateSecrets(
            source, {}, destination, QByteArrayView(destination.requiredUnlock),
            identifiers, isMissingEntry, &pendingCleanup, &error);

        QCOMPARE(outcome, SecretMigrationOutcome::Migrated);
        QVERIFY(error.isEmpty());
        QVERIFY(pendingCleanup.isEmpty());
        QVERIFY(source.values.isEmpty());
        QCOMPARE(destination.values.size(), identifiers.size());
        for (qsizetype index = 0; index < identifiers.size(); ++index)
            QCOMPARE(destination.values.value(identifiers.at(index)), values.at(index));
    }

    void batchDestinationConflictRetainsEverySourceEntry()
    {
        MemorySecretStore source;
        MemorySecretStore destination;
        const QString first = QStringLiteral("account/alice-digest/xmpp-password");
        const QString second = QStringLiteral("account/bob-digest/xmpp-password");
        source.values.insert(first, QByteArray("alice source password"));
        source.values.insert(second, QByteArray("bob source password"));
        destination.values.insert(second, QByteArray("different destination password"));

        QStringList pendingCleanup;
        QString error;
        const auto outcome = migrateSecrets(
            source, {}, destination, {}, {first, second},
            isMissingEntry, &pendingCleanup, &error);

        QCOMPARE(outcome, SecretMigrationOutcome::Failed);
        QVERIFY(error.contains(QStringLiteral("different credential")));
        QCOMPARE(source.values.size(), 2);
        QCOMPARE(source.values.value(first), QByteArray("alice source password"));
        QCOMPARE(source.values.value(second), QByteArray("bob source password"));
        // The first copy may already be staged, but no source has been removed.
        QCOMPARE(destination.values.value(first), QByteArray("alice source password"));
        QCOMPARE(destination.values.value(second), QByteArray("different destination password"));
        QVERIFY(pendingCleanup.isEmpty());
    }

    void batchCleanupFailureReturnsOnlyTheRemainingIdentifiersForRetry()
    {
        MemorySecretStore source;
        MemorySecretStore destination;
        destination.requiredUnlock = QByteArray("destination unlock");
        const QString first = QStringLiteral("account/alice-digest/xmpp-password");
        const QString second = QStringLiteral("account/bob-digest/xmpp-password");
        const QString third = QStringLiteral("account/alice-digest/omemo-identity");
        source.values.insert(first, QByteArray("alice password"));
        source.values.insert(second, QByteArray("bob password"));
        source.values.insert(third, QByteArray("alice OMEMO identity"));
        destination.failReads = false;
        source.failRemovalIdentifier = second;

        QStringList pendingCleanup;
        QString error;
        const auto outcome = migrateSecrets(
            source, {}, destination, QByteArrayView(destination.requiredUnlock),
            {first, second, third}, isMissingEntry, &pendingCleanup, &error);

        QCOMPARE(outcome, SecretMigrationOutcome::DestinationVerifiedSourceRetained);
        QVERIFY(error.contains(QStringLiteral("Earlier source entries may already have been removed")));
        QVERIFY(error.contains(QStringLiteral("retry cleanup")));
        QVERIFY(!source.values.contains(first));
        QCOMPARE(source.values.value(second), QByteArray("bob password"));
        QCOMPARE(source.values.value(third), QByteArray("alice OMEMO identity"));
        QCOMPARE(destination.values.value(first), QByteArray("alice password"));
        QCOMPARE(destination.values.value(second), QByteArray("bob password"));
        QCOMPARE(destination.values.value(third), QByteArray("alice OMEMO identity"));
        QCOMPARE(pendingCleanup, (QStringList{second, third}));

        source.failRemovalIdentifier.clear();
        error.clear();
        pendingCleanup.clear();
        const auto retryOutcome = migrateSecrets(
            source, {}, destination, QByteArrayView(destination.requiredUnlock),
            {second, third}, isMissingEntry, &pendingCleanup, &error);

        QCOMPARE(retryOutcome, SecretMigrationOutcome::Migrated);
        QVERIFY(error.isEmpty());
        QVERIFY(pendingCleanup.isEmpty());
        QVERIFY(source.values.isEmpty());
        QCOMPARE(destination.values.size(), 3);
    }

    void batchMigrationRejectsDuplicateIdentifiersWithoutTouchingProviders()
    {
        MemorySecretStore source;
        MemorySecretStore destination;
        source.values.insert(QStringLiteral("account/alice-digest/xmpp-password"),
                             QByteArray("alice password"));
        QStringList pendingCleanup;
        QString error;

        const auto outcome = migrateSecrets(
            source, {}, destination, {}, 
            {QStringLiteral("account/alice-digest/xmpp-password"),
             QStringLiteral("account/alice-digest/xmpp-password")},
            isMissingEntry, &pendingCleanup, &error);

        QCOMPARE(outcome, SecretMigrationOutcome::Failed);
        QVERIFY(error.contains(QStringLiteral("duplicates")));
        QCOMPARE(source.values.size(), 1);
        QVERIFY(destination.values.isEmpty());
        QVERIFY(pendingCleanup.isEmpty());
    }

    void sourceRemovalFailureKeepsBothVerifiedCopies()
    {
        MemorySecretStore source;
        MemorySecretStore destination;
        const QString identifier = QStringLiteral("account/alice/password");
        const QByteArray password("source password");
        source.values.insert(identifier, password);
        destination.requiredUnlock = QByteArray("vault passphrase");
        source.failRemovals = true;

        QString error;
        const auto outcome = migrateSecret(
            source, {}, destination, QByteArrayView(destination.requiredUnlock),
            identifier, isMissingEntry, &error);

        QCOMPARE(outcome, SecretMigrationOutcome::DestinationVerifiedSourceRetained);
        QVERIFY(error.contains(QStringLiteral("Both copies remain")));
        QCOMPARE(source.values.value(identifier), password);
        QCOMPARE(destination.values.value(identifier), password);
    }
};

QTEST_GUILESS_MAIN(tst_SecretStoreMigration)
#include "tst_secretstoremigration.moc"
