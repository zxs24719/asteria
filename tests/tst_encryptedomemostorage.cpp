#include "EncryptedOmemoStorage.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

class EncryptedOmemoStorageTest final : public QObject
{
    Q_OBJECT

private:
    static QByteArray masterKey()
    {
        return QByteArray(OmemoDataFile::KeySize, char(0x4b));
    }

    static QXmppOmemoStorage::OwnDevice ownDevice()
    {
        QXmppOmemoStorage::OwnDevice device;
        device.id = 42;
        device.label = QStringLiteral("Asteria test device");
        device.privateIdentityKey = QByteArray("private-identity-key");
        device.publicIdentityKey = QByteArray("public-identity-key");
        device.latestSignedPreKeyId = 7;
        device.latestPreKeyId = 9;
        return device;
    }

    static QXmppOmemoStorage::SignedPreKeyPair signedPreKey()
    {
        QXmppOmemoStorage::SignedPreKeyPair key;
        key.creationDate = QDateTime::fromMSecsSinceEpoch(1700000000000LL, Qt::UTC);
        key.data = QByteArray("signed-pre-key-material");
        return key;
    }

    static QXmppOmemoStorage::Device remoteDevice()
    {
        QXmppOmemoStorage::Device device;
        device.label = QStringLiteral("Other device");
        device.keyId = QByteArray("remote-public-key-id");
        device.session = QByteArray("ratchet-session-state");
        device.unrespondedSentStanzasCount = 3;
        device.unrespondedReceivedStanzasCount = 4;
        device.removalFromDeviceListDate =
            QDateTime::fromMSecsSinceEpoch(1700000001000LL, Qt::UTC);
        return device;
    }

private slots:
    void persistsEveryStorageMutation()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("account.omemo"));
        EncryptedOmemoStorage storage(path, QStringLiteral("alice@example.org"),
                                      masterKey());
        QString error;
        QVERIFY2(storage.open(&error), qPrintable(error));
        QVERIFY(storage.isOpen());

        auto ownTask = storage.setOwnDevice(ownDevice());
        QVERIFY(ownTask.isFinished());
        auto signedTask = storage.addSignedPreKeyPair(7, signedPreKey());
        QVERIFY(signedTask.isFinished());
        auto preKeyTask = storage.addPreKeyPairs({
            {9, QByteArray("pre-key-9")},
            {10, QByteArray("pre-key-10")}
        });
        QVERIFY(preKeyTask.isFinished());
        auto deviceTask = storage.addDevice(
            QStringLiteral("bob@example.org"), 123, remoteDevice());
        QVERIFY(deviceTask.isFinished());
        QVERIFY2(storage.lastError().isEmpty(), qPrintable(storage.lastError()));
        QVERIFY(QFileInfo::exists(path));

        auto dataTask = storage.allData();
        QVERIFY(dataTask.isFinished());
        const auto data = dataTask.takeResult();
        QVERIFY(data.ownDevice.has_value());
        QCOMPARE(data.ownDevice->id, 42U);
        QCOMPARE(data.signedPreKeyPairs.value(7).data, QByteArray("signed-pre-key-material"));
        QCOMPARE(data.preKeyPairs.value(9), QByteArray("pre-key-9"));
        QCOMPARE(data.preKeyPairs.value(10), QByteArray("pre-key-10"));
        QCOMPARE(data.devices.value(QStringLiteral("bob@example.org")).value(123).session,
                 QByteArray("ratchet-session-state"));

        EncryptedOmemoStorage reopened(path, QStringLiteral("alice@example.org"),
                                       masterKey());
        QVERIFY2(reopened.open(&error), qPrintable(error));
        auto restoredTask = reopened.allData();
        const auto restored = restoredTask.takeResult();
        QVERIFY(restored.ownDevice.has_value());
        QCOMPARE(restored.ownDevice->latestPreKeyId, 9U);
        QCOMPARE(restored.signedPreKeyPairs.size(), 1);
        QCOMPARE(restored.preKeyPairs.size(), 2);
        QCOMPARE(restored.devices.size(), 1);
    }

    void failedMutationDoesNotChangeCommittedSnapshot()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("account.omemo"));
        QString reportedError;
        EncryptedOmemoStorage storage(
            path, QStringLiteral("alice@example.org"), masterKey(),
            [&reportedError](const QString &message) { reportedError = message; });
        QString error;
        QVERIFY(storage.open(&error));
        QVERIFY(storage.setOwnDevice(ownDevice()).isFinished());

        auto invalidDevice = remoteDevice();
        auto invalidTask = storage.addDevice(
            QStringLiteral("not a jid"), 555, invalidDevice);
        QVERIFY(invalidTask.isFinished());
        QVERIFY(!storage.lastError().isEmpty());
        QCOMPARE(reportedError, storage.lastError());

        auto dataTask = storage.allData();
        const auto data = dataTask.takeResult();
        QVERIFY(data.ownDevice.has_value());
        QVERIFY(data.devices.isEmpty());

        EncryptedOmemoStorage reopened(path, QStringLiteral("alice@example.org"),
                                       masterKey());
        QVERIFY2(reopened.open(&error), qPrintable(error));
        auto restoredTask = reopened.allData();
        const auto restored = restoredTask.takeResult();
        QVERIFY(restored.ownDevice.has_value());
        QVERIFY(restored.devices.isEmpty());
    }

    void rejectsWrongMasterKeyAndAccount()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("account.omemo"));
        QString error;
        {
            EncryptedOmemoStorage storage(path, QStringLiteral("alice@example.org"),
                                          masterKey());
            QVERIFY(storage.open(&error));
            QVERIFY(storage.setOwnDevice(ownDevice()).isFinished());
        }

        EncryptedOmemoStorage wrongKey(path, QStringLiteral("alice@example.org"),
                                       QByteArray(OmemoDataFile::KeySize, char(0x2a)));
        QVERIFY(!wrongKey.open(&error));
        QVERIFY(!wrongKey.lastError().isEmpty());

        EncryptedOmemoStorage wrongAccount(path, QStringLiteral("mallory@example.org"),
                                           masterKey());
        QVERIFY(!wrongAccount.open(&error));
        QVERIFY(!wrongAccount.lastError().isEmpty());
    }

    void supportsRemovalAndReset()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("account.omemo"));
        EncryptedOmemoStorage storage(path, QStringLiteral("alice@example.org"),
                                      masterKey());
        QString error;
        QVERIFY(storage.open(&error));
        QVERIFY(storage.setOwnDevice(ownDevice()).isFinished());
        QVERIFY(storage.addSignedPreKeyPair(7, signedPreKey()).isFinished());
        QVERIFY(storage.addPreKeyPairs({{9, QByteArray("pre-key")}}).isFinished());
        QVERIFY(storage.addDevice(QStringLiteral("bob@example.org"), 123,
                                  remoteDevice()).isFinished());
        QVERIFY(storage.addDevice(QStringLiteral("bob@example.org"), 124,
                                  remoteDevice()).isFinished());

        QVERIFY(storage.removeDevice(QStringLiteral("bob@example.org"), 123).isFinished());
        QVERIFY(storage.removeDevices(QStringLiteral("bob@example.org")).isFinished());
        QVERIFY(storage.removePreKeyPair(9).isFinished());
        QVERIFY(storage.removeSignedPreKeyPair(7).isFinished());
        auto partialTask = storage.allData();
        const auto partial = partialTask.takeResult();
        QVERIFY(partial.devices.isEmpty());
        QVERIFY(partial.preKeyPairs.isEmpty());
        QVERIFY(partial.signedPreKeyPairs.isEmpty());

        QVERIFY(storage.resetAll().isFinished());
        QVERIFY(!QFileInfo::exists(path));
        auto emptyTask = storage.allData();
        const auto empty = emptyTask.takeResult();
        QVERIFY(!empty.ownDevice.has_value());
        QVERIFY(empty.devices.isEmpty());
        QVERIFY(empty.preKeyPairs.isEmpty());
    }
};

QTEST_GUILESS_MAIN(EncryptedOmemoStorageTest)
#include "tst_encryptedomemostorage.moc"
