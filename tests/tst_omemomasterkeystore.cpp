#include "OmemoMasterKeyStore.h"

#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QLockFile>
#include <QTemporaryDir>
#include <QtTest>

#include <sodium.h>

class MemorySecretStore : public SecretStore
{
public:
    QMap<QString, QByteArray> values;
    QString readFailure;
    QString writeFailure;
    int writes = 0;

    bool setSecret(const QString &identifier, QByteArrayView secret,
                   QByteArrayView, QString *error) override
    {
        if (!writeFailure.isEmpty()) {
            if (error)
                *error = writeFailure;
            return false;
        }
        values.insert(identifier, QByteArray(secret.data(), secret.size()));
        ++writes;
        if (error)
            error->clear();
        return true;
    }

    bool secret(const QString &identifier, QByteArrayView,
                QByteArray *value, QString *error) const override
    {
        if (value)
            value->clear();
        if (!readFailure.isEmpty()) {
            if (error)
                *error = readFailure;
            return false;
        }
        const auto it = values.constFind(identifier);
        if (it == values.cend()) {
            if (error)
                *error = QStringLiteral("The requested secret does not exist");
            return false;
        }
        if (!value) {
            if (error)
                *error = QStringLiteral("A secret output buffer is required");
            return false;
        }
        *value = it.value();
        if (error)
            error->clear();
        return true;
    }

    bool removeSecret(const QString &identifier, QByteArrayView,
                      QString *error) override
    {
        const bool removed = values.remove(identifier) > 0;
        if (!removed && error)
            *error = QStringLiteral("The requested secret does not exist");
        else if (error)
            error->clear();
        return removed;
    }
};

class OmemoMasterKeyStoreTest final : public QObject
{
    Q_OBJECT

private:
    static QString lockPath(const QTemporaryDir &dir, const QString &jid)
    {
        const QString identifier = secretIdentifierForAccount(
            jid, QStringLiteral("xmpp-omemo-master-key"));
        return dir.filePath(QStringLiteral("locks/%1.lock")
                                .arg(QString::fromLatin1(
                                    QCryptographicHash::hash(identifier.toUtf8(),
                                        QCryptographicHash::Sha256).toHex())));
    }

private slots:
    void createsAndThenReloadsStableAccountKey()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        MemorySecretStore provider;
        const QString account = QStringLiteral("alice@example.org");
        QByteArray first;
        OmemoMasterKeyStore::Result result = OmemoMasterKeyStore::Result::Existing;
        QString error;

        QVERIFY2(OmemoMasterKeyStore::loadOrCreate(
                     provider, account, lockPath(dir, account), {}, &first, &result, &error),
                 qPrintable(error));
        QCOMPARE(first.size(), OmemoMasterKeyStore::KeySize);
        QCOMPARE(result, OmemoMasterKeyStore::Result::Created);
        QCOMPARE(provider.writes, 1);

        QByteArray second;
        QVERIFY2(OmemoMasterKeyStore::loadOrCreate(
                     provider, account, lockPath(dir, account), {}, &second, &result, &error),
                 qPrintable(error));
        QCOMPARE(second, first);
        QCOMPARE(result, OmemoMasterKeyStore::Result::Existing);
        QCOMPARE(provider.writes, 1);
    }

    void separatesAccounts()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        MemorySecretStore provider;
        QByteArray aliceKey;
        QByteArray bobKey;
        QString error;

        QVERIFY(OmemoMasterKeyStore::loadOrCreate(
            provider, QStringLiteral("alice@example.org"),
            lockPath(dir, QStringLiteral("alice@example.org")), {},
            &aliceKey, nullptr, &error));
        QVERIFY(OmemoMasterKeyStore::loadOrCreate(
            provider, QStringLiteral("bob@example.org"),
            lockPath(dir, QStringLiteral("bob@example.org")), {},
            &bobKey, nullptr, &error));
        QCOMPARE(aliceKey.size(), OmemoMasterKeyStore::KeySize);
        QCOMPARE(bobKey.size(), OmemoMasterKeyStore::KeySize);
        QVERIFY(aliceKey != bobKey);
    }

    void refusesMalformedExistingKeyWithoutReplacingIt()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        MemorySecretStore provider;
        const QString account = QStringLiteral("alice@example.org");
        const QString identifier = secretIdentifierForAccount(
            account, QStringLiteral("xmpp-omemo-master-key"));
        const QByteArray malformed("not-a-32-byte-key");
        provider.values.insert(identifier, malformed);

        QByteArray output("stale output");
        QString error;
        QVERIFY(!OmemoMasterKeyStore::loadOrCreate(
            provider, account, lockPath(dir, account), {}, &output, nullptr, &error));
        QVERIFY(output.isEmpty());
        QVERIFY(!error.isEmpty());
        QCOMPARE(provider.values.value(identifier), malformed);
        QCOMPARE(provider.writes, 0);
    }

    void doesNotGenerateAfterProviderFailure()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        MemorySecretStore provider;
        provider.readFailure = QStringLiteral("The Secret Service collection is locked");
        const QString account = QStringLiteral("alice@example.org");

        QByteArray output("stale output");
        QString error;
        QVERIFY(!OmemoMasterKeyStore::loadOrCreate(
            provider, account, lockPath(dir, account), {}, &output, nullptr, &error));
        QVERIFY(output.isEmpty());
        QVERIFY(error.contains(QStringLiteral("locked")));
        QVERIFY(provider.values.isEmpty());
        QCOMPARE(provider.writes, 0);
    }

    void verifiesProviderWriteBeforeReturningKey()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        class MismatchingStore final : public MemorySecretStore
        {
        public:
            bool secret(const QString &identifier, QByteArrayView unlock,
                        QByteArray *value, QString *error) const override
            {
                if (!MemorySecretStore::secret(identifier, unlock, value, error))
                    return false;
                if (value && value->size() == OmemoMasterKeyStore::KeySize)
                    (*value)[0] ^= char(0xff);
                return true;
            }
        } provider;

        const QString account = QStringLiteral("alice@example.org");
        QByteArray output("stale output");
        QString error;
        QVERIFY(!OmemoMasterKeyStore::loadOrCreate(
            provider, account, lockPath(dir, account), {}, &output, nullptr, &error));
        QVERIFY(output.isEmpty());
        QVERIFY(error.contains(QStringLiteral("different")));
        QCOMPARE(provider.writes, 1);
    }

    void rejectsBusyAccountLock()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        MemorySecretStore provider;
        const QString account = QStringLiteral("alice@example.org");
        const QString path = lockPath(dir, account);
        QVERIFY(QDir().mkpath(QFileInfo(path).absolutePath()));
        QLockFile heldLock(path);
        QVERIFY(heldLock.tryLock());

        QByteArray output("stale output");
        QString error;
        QVERIFY(!OmemoMasterKeyStore::loadOrCreate(
            provider, account, path, {}, &output, nullptr, &error));
        QVERIFY(output.isEmpty());
        QVERIFY(error.contains(QStringLiteral("lock")));
        QVERIFY(provider.values.isEmpty());
        QCOMPARE(provider.writes, 0);
    }
};

QTEST_GUILESS_MAIN(OmemoMasterKeyStoreTest)
#include "tst_omemomasterkeystore.moc"
