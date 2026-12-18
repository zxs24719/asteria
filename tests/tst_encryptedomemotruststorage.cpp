#include "EncryptedOmemoTrustStorage.h"
#include "OmemoDataFile.h"
#include <QXmppTrustMessageKeyOwner.h>

#include <QFile>
#include <QFileInfo>
#include <QTemporaryDir>
#include <QtTest>

class EncryptedOmemoTrustStorageTest final : public QObject
{
    Q_OBJECT

private:
    static QByteArray masterKey()
    {
        return QByteArray(OmemoDataFile::KeySize, char(0x62));
    }

    static const QString &encryption()
    {
        static const QString value = QStringLiteral("eu.siacs.conversations.axolotl");
        return value;
    }

private slots:
    void persistsTrustKeysOwnKeyAndPolicy()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("trust.omemo"));
        EncryptedOmemoTrustStorage storage(path, QStringLiteral("alice@example.org"),
                                           masterKey());
        QString error;
        QVERIFY2(storage.open(&error), qPrintable(error));
        QVERIFY(storage.isOpen());

        const QList<QByteArray> keys {
            QByteArray("fingerprint-one"),
            QByteArray("fingerprint-two")
        };
        QVERIFY(storage.addKeys(encryption(), QStringLiteral("bob@example.org"),
                                keys, QXmpp::TrustLevel::AutomaticallyTrusted).isFinished());
        QMultiHash<QString, QByteArray> trustChanges;
        trustChanges.insert(QStringLiteral("carol@example.org"), QByteArray("fingerprint-three"));
        auto trustTask = storage.setTrustLevel(encryption(), trustChanges,
                                               QXmpp::TrustLevel::ManuallyTrusted);
        QVERIFY(trustTask.isFinished());
        const auto changed = trustTask.takeResult();
        QVERIFY(changed.value(encryption()).contains(
            QStringLiteral("carol@example.org"), QByteArray("fingerprint-three")));

        QVERIFY(storage.setOwnKey(encryption(), QByteArray("my-own-fingerprint")).isFinished());
        QVERIFY(storage.setSecurityPolicy(encryption(), QXmpp::Toakafa).isFinished());

        auto ownerTask = storage.keys(
            encryption(), {QStringLiteral("bob@example.org"), QStringLiteral("carol@example.org")});
        const auto ownerKeys = ownerTask.takeResult();
        QCOMPARE(ownerKeys.value(QStringLiteral("bob@example.org")).size(), 2);
        QCOMPARE(ownerKeys.value(QStringLiteral("carol@example.org"))
                     .value(QByteArray("fingerprint-three")),
                 QXmpp::TrustLevel::ManuallyTrusted);

        auto levelTask = storage.keys(encryption());
        const auto levelKeys = levelTask.takeResult();
        QCOMPARE(levelKeys.value(QXmpp::TrustLevel::AutomaticallyTrusted).size(), 2);
        QCOMPARE(levelKeys.value(QXmpp::TrustLevel::ManuallyTrusted).size(), 1);

        auto hasTask = storage.hasKey(
            encryption(), QStringLiteral("bob@example.org"),
            QXmpp::TrustLevel::AutomaticallyTrusted);
        QVERIFY(hasTask.takeResult());
        QCOMPARE(storage.ownKey(encryption()).takeResult(),
                 QByteArray("my-own-fingerprint"));
        QCOMPARE(storage.securityPolicy(encryption()).takeResult(), QXmpp::Toakafa);

        EncryptedOmemoTrustStorage reopened(path, QStringLiteral("alice@example.org"),
                                            masterKey());
        QVERIFY2(reopened.open(&error), qPrintable(error));
        QCOMPARE(reopened.trustLevel(encryption(), QStringLiteral("bob@example.org"),
                                     QByteArray("fingerprint-one")).takeResult(),
                 QXmpp::TrustLevel::AutomaticallyTrusted);
        QCOMPARE(reopened.trustLevel(encryption(), QStringLiteral("carol@example.org"),
                                     QByteArray("fingerprint-three")).takeResult(),
                 QXmpp::TrustLevel::ManuallyTrusted);
        QCOMPARE(reopened.ownKey(encryption()).takeResult(),
                 QByteArray("my-own-fingerprint"));
        QCOMPARE(reopened.securityPolicy(encryption()).takeResult(), QXmpp::Toakafa);
    }

    void updatesAndRemovesTrustLevels()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        EncryptedOmemoTrustStorage storage(
            dir.filePath(QStringLiteral("trust.omemo")),
            QStringLiteral("alice@example.org"), masterKey());
        QString error;
        QVERIFY(storage.open(&error));
        QVERIFY(storage.addKeys(encryption(), QStringLiteral("bob@example.org"),
                                {QByteArray("one"), QByteArray("two")},
                                QXmpp::TrustLevel::AutomaticallyTrusted).isFinished());

        auto changed = storage.setTrustLevel(
            encryption(), {QStringLiteral("bob@example.org")},
            QXmpp::TrustLevel::AutomaticallyTrusted,
            QXmpp::TrustLevel::ManuallyTrusted).takeResult();
        QCOMPARE(changed.value(encryption()).size(), 2);
        QCOMPARE(storage.trustLevel(encryption(), QStringLiteral("bob@example.org"),
                                    QByteArray("one")).takeResult(),
                 QXmpp::TrustLevel::ManuallyTrusted);

        QVERIFY(storage.removeKeys(encryption(), QList<QByteArray>{QByteArray("one")}).isFinished());
        QCOMPARE(storage.trustLevel(encryption(), QStringLiteral("bob@example.org"),
                                    QByteArray("one")).takeResult(),
                 QXmpp::TrustLevel::Undecided);
        QVERIFY(storage.removeKeys(encryption(), QStringLiteral("bob@example.org")).isFinished());
        QVERIFY(!storage.hasKey(encryption(), QStringLiteral("bob@example.org"),
                                QXmpp::TrustLevel::ManuallyTrusted).takeResult());

        QVERIFY(storage.setOwnKey(encryption(), QByteArray("own")).isFinished());
        QVERIFY(storage.setSecurityPolicy(encryption(), QXmpp::Toakafa).isFinished());
        QVERIFY(storage.resetOwnKey(encryption()).isFinished());
        QVERIFY(storage.resetSecurityPolicy(encryption()).isFinished());
        QCOMPARE(storage.ownKey(encryption()).takeResult(), QByteArray{});
        QCOMPARE(storage.securityPolicy(encryption()).takeResult(), QXmpp::NoSecurityPolicy);

        QVERIFY(storage.addKeys(encryption(), QStringLiteral("bob@example.org"),
                                {QByteArray("three")},
                                QXmpp::TrustLevel::ManuallyTrusted).isFinished());
        QVERIFY(storage.resetAll(encryption()).isFinished());
        QCOMPARE(storage.keys(encryption()).takeResult().size(), 0);
        QCOMPARE(storage.ownKey(encryption()).takeResult(), QByteArray{});
    }

    void persistsPostponedAtmDecisionsAndResolvesConflictsToDistrusted()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("trust.omemo"));
        EncryptedOmemoTrustStorage storage(path, QStringLiteral("alice@example.org"),
                                           masterKey());
        QString error;
        QVERIFY(storage.open(&error));

        QXmppTrustMessageKeyOwner owner;
        owner.setJid(QStringLiteral("bob@example.org"));
        owner.setTrustedKeys({QByteArray("trusted-one"), QByteArray("conflict")});
        owner.setDistrustedKeys({QByteArray("conflict"), QByteArray("distrusted-one")});
        QVERIFY(storage.addKeysForPostponedTrustDecisions(
            encryption(), QByteArray("sender-fingerprint"), {owner}).isFinished());

        auto result = storage.keysForPostponedTrustDecisions(encryption()).takeResult();
        QVERIFY(result.value(true).contains(QStringLiteral("bob@example.org"),
                                            QByteArray("trusted-one")));
        QVERIFY(!result.value(true).contains(QStringLiteral("bob@example.org"),
                                             QByteArray("conflict")));
        QVERIFY(result.value(false).contains(QStringLiteral("bob@example.org"),
                                             QByteArray("conflict")));
        QVERIFY(result.value(false).contains(QStringLiteral("bob@example.org"),
                                             QByteArray("distrusted-one")));

        auto filtered = storage.keysForPostponedTrustDecisions(
            encryption(), {QByteArray("another-sender")}).takeResult();
        QVERIFY(filtered.value(true).isEmpty());
        QVERIFY(filtered.value(false).isEmpty());

        EncryptedOmemoTrustStorage reopened(path, QStringLiteral("alice@example.org"),
                                            masterKey());
        QVERIFY2(reopened.open(&error), qPrintable(error));
        result = reopened.keysForPostponedTrustDecisions(encryption()).takeResult();
        QVERIFY(result.value(true).contains(QStringLiteral("bob@example.org"),
                                            QByteArray("trusted-one")));
        QVERIFY(result.value(false).contains(QStringLiteral("bob@example.org"),
                                             QByteArray("conflict")));

        QVERIFY(reopened.removeKeysForPostponedTrustDecisions(
            encryption(), {QByteArray("trusted-one")},
            {QByteArray("conflict"), QByteArray("distrusted-one")}).isFinished());
        result = reopened.keysForPostponedTrustDecisions(encryption()).takeResult();
        QVERIFY(result.value(true).isEmpty());
        QVERIFY(result.value(false).isEmpty());

        QVERIFY(reopened.addKeysForPostponedTrustDecisions(
            encryption(), QByteArray("sender-two"), {owner}).isFinished());
        QVERIFY(reopened.removeKeysForPostponedTrustDecisions(
            encryption(), {QByteArray("sender-two")}).isFinished());
        result = reopened.keysForPostponedTrustDecisions(encryption()).takeResult();
        QVERIFY(result.value(true).isEmpty());
        QVERIFY(result.value(false).isEmpty());
    }

    void rejectsWrongKeyAccountAndTampering()
    {
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString path = dir.filePath(QStringLiteral("trust.omemo"));
        QString error;
        {
            EncryptedOmemoTrustStorage storage(path, QStringLiteral("alice@example.org"),
                                               masterKey());
            QVERIFY(storage.open(&error));
            QVERIFY(storage.addKeys(encryption(), QStringLiteral("bob@example.org"),
                                    {QByteArray("fingerprint")},
                                    QXmpp::TrustLevel::ManuallyTrusted).isFinished());
        }

        EncryptedOmemoTrustStorage wrongKey(
            path, QStringLiteral("alice@example.org"),
            QByteArray(OmemoDataFile::KeySize, char(0x31)));
        QVERIFY(!wrongKey.open(&error));
        QVERIFY(!wrongKey.lastError().isEmpty());

        EncryptedOmemoTrustStorage wrongAccount(
            path, QStringLiteral("mallory@example.org"), masterKey());
        QVERIFY(!wrongAccount.open(&error));
        QVERIFY(!wrongAccount.lastError().isEmpty());

        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QVERIFY(file.seek(file.size() - 1));
        char byte = 0;
        QCOMPARE(file.read(&byte, 1), qint64(1));
        QVERIFY(file.seek(file.size() - 1));
        byte ^= char(0x80);
        QCOMPARE(file.write(&byte, 1), qint64(1));
        file.close();

        EncryptedOmemoTrustStorage tampered(
            path, QStringLiteral("alice@example.org"), masterKey());
        QVERIFY(!tampered.open(&error));
        QVERIFY(!tampered.lastError().isEmpty());
    }
};

QTEST_GUILESS_MAIN(EncryptedOmemoTrustStorageTest)
#include "tst_encryptedomemotruststorage.moc"
