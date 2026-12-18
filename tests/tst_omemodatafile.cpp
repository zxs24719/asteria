#include "OmemoDataFile.h"
#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

class OmemoDataFileTest final : public QObject
{
    Q_OBJECT
private:
    static QByteArray key(char fill) { return QByteArray(OmemoDataFile::KeySize, fill); }
    static QXmppOmemoStorage::OmemoData sampleData()
    {
        QXmppOmemoStorage::OmemoData data;
        QXmppOmemoStorage::OwnDevice own;
        own.id = 17;
        own.label = QStringLiteral("Asteria desktop");
        own.privateIdentityKey = QByteArray::fromHex("0102030405060708");
        own.publicIdentityKey = QByteArray::fromHex("1112131415161718");
        own.latestSignedPreKeyId = 21;
        own.latestPreKeyId = 34;
        data.ownDevice = own;
        QXmppOmemoStorage::SignedPreKeyPair signedPair;
        signedPair.creationDate = QDateTime::fromString(
            QStringLiteral("2026-12-18T10:20:30.000Z"), Qt::ISODateWithMs);
        signedPair.data = QByteArray::fromHex("aabbccddeeff");
        data.signedPreKeyPairs.insert(21, signedPair);
        data.preKeyPairs.insert(34, QByteArray::fromHex("0101010202030305"));
        QXmppOmemoStorage::Device phone;
        phone.label = QStringLiteral("Phone");
        phone.keyId = QByteArray::fromHex("cafebabef00d");
        phone.session = QByteArray::fromHex("deadbeef01020304");
        phone.unrespondedSentStanzasCount = 3;
        phone.unrespondedReceivedStanzasCount = 5;
        phone.removalFromDeviceListDate =
            QDateTime::fromString(QStringLiteral("2026-12-17T22:00:00.000Z"), Qt::ISODateWithMs);
        data.devices[QStringLiteral("peer@example.org")].insert(42, phone);
        return data;
    }
    static void compareData(const QXmppOmemoStorage::OmemoData &a,
                            const QXmppOmemoStorage::OmemoData &b)
    {
        QVERIFY(a.ownDevice && b.ownDevice);
        QCOMPARE(a.ownDevice->id, b.ownDevice->id);
        QCOMPARE(a.ownDevice->label, b.ownDevice->label);
        QCOMPARE(a.ownDevice->privateIdentityKey, b.ownDevice->privateIdentityKey);
        QCOMPARE(a.ownDevice->publicIdentityKey, b.ownDevice->publicIdentityKey);
        QCOMPARE(a.ownDevice->latestSignedPreKeyId, b.ownDevice->latestSignedPreKeyId);
        QCOMPARE(a.ownDevice->latestPreKeyId, b.ownDevice->latestPreKeyId);
        QCOMPARE(a.signedPreKeyPairs.size(), b.signedPreKeyPairs.size());
        QCOMPARE(a.signedPreKeyPairs.value(21).creationDate, b.signedPreKeyPairs.value(21).creationDate);
        QCOMPARE(a.signedPreKeyPairs.value(21).data, b.signedPreKeyPairs.value(21).data);
        QCOMPARE(a.preKeyPairs, b.preKeyPairs);
        QCOMPARE(a.devices.size(), b.devices.size());
        const auto x = a.devices.value(QStringLiteral("peer@example.org")).value(42);
        const auto y = b.devices.value(QStringLiteral("peer@example.org")).value(42);
        QCOMPARE(x.label, y.label);
        QCOMPARE(x.keyId, y.keyId);
        QCOMPARE(x.session, y.session);
        QCOMPARE(x.unrespondedSentStanzasCount, y.unrespondedSentStanzasCount);
        QCOMPARE(x.unrespondedReceivedStanzasCount, y.unrespondedReceivedStanzasCount);
        QCOMPARE(x.removalFromDeviceListDate, y.removalFromDeviceListDate);
    }

private Q_SLOTS:
    void roundTripsAllOmemoRecords()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("account.omemo"));
        const OmemoDataFile store(path, QStringLiteral("owner@example.org"));
        const auto expected = sampleData();
        const auto masterKey = key('K');
        QString error;
        QVERIFY2(store.save(expected, masterKey, &error), qPrintable(error));
        QXmppOmemoStorage::OmemoData actual;
        QVERIFY2(store.load(&actual, masterKey, &error), qPrintable(error));
        compareData(actual, expected);
#if defined(Q_OS_UNIX)
        const auto permissions = QFile::permissions(path);
        QVERIFY(permissions.testFlag(QFileDevice::ReadOwner));
        QVERIFY(permissions.testFlag(QFileDevice::WriteOwner));
        QVERIFY(!permissions.testFlag(QFileDevice::ReadGroup));
        QVERIFY(!permissions.testFlag(QFileDevice::ReadOther));
#endif
    }
    void rejectsWrongMasterKeyAndClearsOutput()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const OmemoDataFile store(dir.filePath(QStringLiteral("account.omemo")),
                                  QStringLiteral("owner@example.org"));
        QString error;
        QVERIFY2(store.save(sampleData(), key('A'), &error), qPrintable(error));
        auto actual = sampleData();
        QVERIFY(!store.load(&actual, key('B'), &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!actual.ownDevice);
        QVERIFY(actual.signedPreKeyPairs.isEmpty());
        QVERIFY(actual.preKeyPairs.isEmpty());
        QVERIFY(actual.devices.isEmpty());
    }
    void rejectsCrossAccountFileReuse()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("account.omemo"));
        const auto masterKey = key('C');
        QString error;
        const OmemoDataFile owner(path, QStringLiteral("owner@example.org"));
        QVERIFY2(owner.save(sampleData(), masterKey, &error), qPrintable(error));
        const OmemoDataFile other(path, QStringLiteral("other@example.org"));
        QXmppOmemoStorage::OmemoData actual;
        QVERIFY(!other.load(&actual, masterKey, &error));
        QVERIFY(!actual.ownDevice);
        QVERIFY(!error.isEmpty());
    }
    void rejectsModifiedCiphertext()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("account.omemo"));
        const OmemoDataFile store(path, QStringLiteral("owner@example.org"));
        const auto masterKey = key('D');
        QString error;
        QVERIFY2(store.save(sampleData(), masterKey, &error), qPrintable(error));
        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.seek(file.size() - 1));
        const QByteArray last = file.read(1);
        QCOMPARE(last.size(), 1);
        QVERIFY(file.seek(file.size() - 1));
        const char changed = static_cast<char>(last.at(0) ^ 1);
        QCOMPARE(file.write(&changed, 1), qint64(1));
        file.close();
        QXmppOmemoStorage::OmemoData actual;
        QVERIFY(!store.load(&actual, masterKey, &error));
        QVERIFY(!actual.ownDevice);
        QVERIFY(!error.isEmpty());
    }
    void rejectsTruncatedFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("account.omemo"));
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        QCOMPARE(file.write("ASTOMVLT", 8), qint64(8));
        file.close();
        const OmemoDataFile store(path, QStringLiteral("owner@example.org"));
        QXmppOmemoStorage::OmemoData actual;
        QString error;
        QVERIFY(!store.load(&actual, key('E'), &error));
        QVERIFY(!actual.ownDevice);
        QVERIFY(!error.isEmpty());
    }
    void rejectsInvalidKeyAndAccount()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("account.omemo"));
        QString error;
        const OmemoDataFile valid(path, QStringLiteral("owner@example.org"));
        QVERIFY(!valid.save(sampleData(), QByteArray(12, 'x'), &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!QFileInfo::exists(path));
        error.clear();
        const OmemoDataFile invalid(path, QStringLiteral("owner@example.org/resource"));
        QVERIFY(!invalid.save(sampleData(), key('F'), &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!QFileInfo::exists(path));
    }
    void failedUpdatePreservesPreviousFile()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("account.omemo"));
        const OmemoDataFile store(path, QStringLiteral("owner@example.org"));
        const auto masterKey = key('G');
        QString error;
        QVERIFY2(store.save(sampleData(), masterKey, &error), qPrintable(error));
        QFile beforeFile(path);
        QVERIFY(beforeFile.open(QIODevice::ReadOnly));
        const QByteArray before = beforeFile.readAll();
        beforeFile.close();
        auto invalid = sampleData();
        invalid.ownDevice->id = 0;
        QVERIFY(!store.save(invalid, masterKey, &error));
        QFile afterFile(path);
        QVERIFY(afterFile.open(QIODevice::ReadOnly));
        QCOMPARE(afterFile.readAll(), before);
    }
};

QTEST_GUILESS_MAIN(OmemoDataFileTest)
#include "tst_omemodatafile.moc"
