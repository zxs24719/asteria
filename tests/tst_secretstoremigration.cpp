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
        if (failRemovals) {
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
