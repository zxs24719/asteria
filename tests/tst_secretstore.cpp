#include "SecretStore.h"

#include <QCoreApplication>
#include <QDataStream>
#include <QFile>
#include <QFileInfo>
#include <QProcess>
#include <QSaveFile>
#include <QTemporaryDir>
#include <QTest>

#include <cstdlib>

#ifdef Q_OS_UNIX
#include <sys/stat.h>
#endif

class tst_SecretStore final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void identifiersAreScopedByAccountAndPurpose()
    {
        const QString first = secretIdentifierForAccount(
            QStringLiteral("alice@example.org"), QStringLiteral("xmpp-password"));
        QVERIFY(!first.isEmpty());
        QCOMPARE(first, secretIdentifierForAccount(
            QStringLiteral("alice@example.org"), QStringLiteral("xmpp-password")));
        QVERIFY(first != secretIdentifierForAccount(
            QStringLiteral("bob@example.org"), QStringLiteral("xmpp-password")));
        QVERIFY(first != secretIdentifierForAccount(
            QStringLiteral("alice@example.org"), QStringLiteral("omemo-identity")));
        QVERIFY(first.startsWith(QStringLiteral("account/")));
        QVERIFY(!first.contains(QStringLiteral("alice@example.org")));
        QVERIFY(secretIdentifierForAccount(QStringLiteral("alice@example.org/phone"),
                                           QStringLiteral("xmpp-password")).isEmpty());
        QVERIFY(secretIdentifierForAccount(QStringLiteral("alice@example.org"),
                                           QStringLiteral("../password")).isEmpty());
    }

    void sharedVaultKeepsAccountCredentialsIsolated()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("shared-vault.bin"));
        FileSecretStore store(path);
        const QByteArray passphrase("shared account vault test passphrase");

        const QString aliceIdentifier = secretIdentifierForAccount(
            QStringLiteral("alice@example.org"), QStringLiteral("xmpp-password"));
        const QString bobIdentifier = secretIdentifierForAccount(
            QStringLiteral("bob@example.org"), QStringLiteral("xmpp-password"));
        QVERIFY(!aliceIdentifier.isEmpty());
        QVERIFY(!bobIdentifier.isEmpty());
        QVERIFY(aliceIdentifier != bobIdentifier);
        QVERIFY(!aliceIdentifier.contains(QStringLiteral("alice@example.org")));
        QVERIFY(!bobIdentifier.contains(QStringLiteral("bob@example.org")));

        QString error;
        QVERIFY2(store.create(FileSecretStore::ProtectionMode::Passphrase,
                              passphrase, &error), qPrintable(error));
        QVERIFY2(store.setSecret(aliceIdentifier, QByteArray("alice account password"),
                                 passphrase, &error), qPrintable(error));
        QVERIFY2(store.setSecret(bobIdentifier, QByteArray("bob account password"),
                                 passphrase, &error), qPrintable(error));

        QByteArray recovered;
        QVERIFY2(store.secret(aliceIdentifier, passphrase, &recovered, &error),
                 qPrintable(error));
        QCOMPARE(recovered, QByteArray("alice account password"));
        QVERIFY2(store.secret(bobIdentifier, passphrase, &recovered, &error),
                 qPrintable(error));
        QCOMPARE(recovered, QByteArray("bob account password"));
    }

    void missingVaultFailsClosedWithoutCreatingAFile()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("missing-vault.bin"));
        FileSecretStore store(path);
        const QByteArray passphrase("missing vault test passphrase");
        const QString identifier = secretIdentifierForAccount(
            QStringLiteral("alice@example.org"), QStringLiteral("xmpp-password"));

        QString error;
        QByteArray recovered("stale output must be cleared");
        QVERIFY(!store.secret(identifier, passphrase, &recovered, &error));
        QVERIFY(recovered.isEmpty());
        QVERIFY(!error.isEmpty());
        QVERIFY(!QFileInfo::exists(path));

        error.clear();
        QVERIFY(!store.setSecret(identifier, QByteArray("must not create a vault"),
                                 passphrase, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY(!QFileInfo::exists(path));
    }

    void encryptedStoreRoundTripsAndReplacesSecrets()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("vault.bin"));
        FileSecretStore store(path);
        const QByteArray passphrase("a long test-only passphrase");

        QString error;
        QVERIFY2(store.create(FileSecretStore::ProtectionMode::Passphrase,
                              passphrase, &error), qPrintable(error));

        FileSecretStore::ProtectionMode mode = FileSecretStore::ProtectionMode::Plaintext;
        QVERIFY2(store.protectionMode(&mode, &error), qPrintable(error));
        QCOMPARE(mode, FileSecretStore::ProtectionMode::Passphrase);

        const QByteArray token("binary\0credential\xFF", 19);
        QVERIFY2(store.setSecret(QStringLiteral("account/example.org/password"),
                                 token, passphrase, &error), qPrintable(error));
        QVERIFY2(store.setSecret(QStringLiteral("account/example.org/omemo-device"),
                                 QByteArray("private-material"),
                                 passphrase, &error), qPrintable(error));

        QFile encryptedFile(path);
        QVERIFY(encryptedFile.open(QIODevice::ReadOnly));
        const QByteArray encryptedBytes = encryptedFile.readAll();
        QVERIFY(!encryptedBytes.contains(token));

        QByteArray recovered;
        QVERIFY2(store.secret(QStringLiteral("account/example.org/password"),
                              passphrase, &recovered, &error), qPrintable(error));
        QCOMPARE(recovered, token);

        QVERIFY2(store.setSecret(QStringLiteral("account/example.org/password"),
                                 QByteArray("rotated-password"),
                                 passphrase, &error), qPrintable(error));
        QVERIFY2(store.secret(QStringLiteral("account/example.org/password"),
                              passphrase, &recovered, &error), qPrintable(error));
        QCOMPARE(recovered, QByteArray("rotated-password"));

        QVERIFY2(store.removeSecret(QStringLiteral("account/example.org/omemo-device"),
                                    passphrase, &error), qPrintable(error));
        QVERIFY(!store.secret(QStringLiteral("account/example.org/omemo-device"),
                              passphrase, &recovered, &error));
        QVERIFY(recovered.isEmpty());
    }


    void interruptedAtomicReplacementLeavesLastKnownGoodVaultReadable()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("vault.bin"));
        const QString markerPath = directory.filePath(QStringLiteral("child-reached-flush.marker"));
        FileSecretStore store(path);
        const QByteArray passphrase("known good vault passphrase");
        QString error;

        QVERIFY2(store.create(FileSecretStore::ProtectionMode::Passphrase,
                              passphrase, &error), qPrintable(error));
        QVERIFY2(store.setSecret(QStringLiteral("account/secret"),
                                 QByteArray("last known good credential"),
                                 passphrase, &error), qPrintable(error));

        QFile beforeFile(path);
        QVERIFY(beforeFile.open(QIODevice::ReadOnly));
        const QByteArray originalBytes = beforeFile.readAll();
        beforeFile.close();
        QVERIFY(!originalBytes.isEmpty());

        // The child flushes partial replacement data, records that it reached this
        // point, and exits without committing or running QSaveFile's destructor.
        // Whether Qt retains its temporary staging file is platform-dependent.
        QProcess child;
        child.start(QCoreApplication::applicationFilePath(),
                    {QStringLiteral("--leave-uncommitted-save-file"), path, markerPath});
        QVERIFY2(child.waitForStarted(), qPrintable(child.errorString()));
        QVERIFY2(child.waitForFinished(), qPrintable(child.errorString()));
        QCOMPARE(child.exitStatus(), QProcess::NormalExit);
        QCOMPARE(child.exitCode(), 0);

        QFile markerFile(markerPath);
        QVERIFY(markerFile.open(QIODevice::ReadOnly));
        QCOMPARE(markerFile.readAll(), QByteArray("partial-write-flushed"));

        QFile afterCrashFile(path);
        QVERIFY(afterCrashFile.open(QIODevice::ReadOnly));
        QCOMPARE(afterCrashFile.readAll(), originalBytes);
        afterCrashFile.close();

        QByteArray recovered;
        QVERIFY2(store.secret(QStringLiteral("account/secret"), passphrase,
                              &recovered, &error), qPrintable(error));
        QCOMPARE(recovered, QByteArray("last known good credential"));

        QVERIFY2(store.setSecret(QStringLiteral("account/secret"),
                                 QByteArray("replacement after recovery"),
                                 passphrase, &error), qPrintable(error));
        recovered.clear();
        QVERIFY2(store.secret(QStringLiteral("account/secret"), passphrase,
                              &recovered, &error), qPrintable(error));
        QCOMPARE(recovered, QByteArray("replacement after recovery"));
    }

    void wrongPassphraseDoesNotExposeData()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        FileSecretStore store(directory.filePath(QStringLiteral("vault.bin")));
        const QByteArray passphrase("correct horse battery staple");

        QString error;
        QVERIFY2(store.create(FileSecretStore::ProtectionMode::Passphrase,
                              passphrase, &error), qPrintable(error));
        QVERIFY2(store.setSecret(QStringLiteral("account/secret"),
                                 QByteArray("top secret"),
                                 passphrase, &error), qPrintable(error));

        QByteArray recovered("must be cleared");
        QVERIFY(!store.secret(QStringLiteral("account/secret"),
                              QByteArray("incorrect passphrase"),
                              &recovered, &error));
        QVERIFY(recovered.isEmpty());
        QVERIFY(!error.isEmpty());
    }

    void malformedVaultPayloadRecordsAreRejected()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        QList<QByteArray> malformedPayloads;

        // Declares an eight-byte identifier/value body but contains only two bytes.
        {
            QByteArray payload;
            QDataStream stream(&payload, QIODevice::WriteOnly);
            stream.setVersion(QDataStream::Qt_6_0);
            stream.setByteOrder(QDataStream::BigEndian);
            stream << quint32(1) << quint32(5) << quint32(3);
            QCOMPARE(stream.writeRawData("id", 2), 2);
            malformedPayloads.append(payload);
        }

        // Identifier length exceeds the format's documented upper bound.
        {
            QByteArray payload;
            QDataStream stream(&payload, QIODevice::WriteOnly);
            stream.setVersion(QDataStream::Qt_6_0);
            stream.setByteOrder(QDataStream::BigEndian);
            stream << quint32(1) << quint32(513) << quint32(0);
            malformedPayloads.append(payload);
        }

        // Entry count exceeds the bounded number of entries supported by the format.
        {
            QByteArray payload;
            QDataStream stream(&payload, QIODevice::WriteOnly);
            stream.setVersion(QDataStream::Qt_6_0);
            stream.setByteOrder(QDataStream::BigEndian);
            stream << quint32(4097);
            malformedPayloads.append(payload);
        }

        // A payload with no entries must not accept additional trailing bytes.
        {
            QByteArray payload;
            QDataStream stream(&payload, QIODevice::WriteOnly);
            stream.setVersion(QDataStream::Qt_6_0);
            stream.setByteOrder(QDataStream::BigEndian);
            stream << quint32(0);
            QCOMPARE(stream.writeRawData("x", 1), 1);
            malformedPayloads.append(payload);
        }

        // Duplicate identifiers would make the stored credential ambiguous.
        {
            QByteArray payload;
            QDataStream stream(&payload, QIODevice::WriteOnly);
            stream.setVersion(QDataStream::Qt_6_0);
            stream.setByteOrder(QDataStream::BigEndian);
            const QByteArray identifier("account/duplicate");
            stream << quint32(2);
            for (int i = 0; i < 2; ++i) {
                stream << static_cast<quint32>(identifier.size()) << quint32(1);
                QCOMPARE(stream.writeRawData(identifier.constData(),
                                              static_cast<int>(identifier.size())),
                         static_cast<int>(identifier.size()));
                QCOMPARE(stream.writeRawData("x", 1), 1);
            }
            malformedPayloads.append(payload);
        }

        const QString identifier = secretIdentifierForAccount(
            QStringLiteral("alice@example.org"), QStringLiteral("xmpp-password"));
        QVERIFY(!identifier.isEmpty());

        for (qsizetype index = 0; index < malformedPayloads.size(); ++index) {
            const QString path = directory.filePath(
                QStringLiteral("malformed-%1.vault").arg(index));
            QByteArray fileBytes("ASTRSECR", 8);
            fileBytes.append(char(1));
            fileBytes.append('P');
            fileBytes.append(malformedPayloads.at(index));

            QFile file(path);
            QVERIFY(file.open(QIODevice::WriteOnly));
            QCOMPARE(file.write(fileBytes), static_cast<qint64>(fileBytes.size()));
            file.close();

            FileSecretStore store(path);
            QByteArray recovered("stale output must be cleared");
            QString error;
            QVERIFY(!store.secret(identifier, {}, &recovered, &error));
            QVERIFY(recovered.isEmpty());
            QVERIFY(!error.isEmpty());

            QFile unchangedFile(path);
            QVERIFY(unchangedFile.open(QIODevice::ReadOnly));
            QCOMPARE(unchangedFile.readAll(), fileBytes);
        }
    }

    void truncatedVaultHeadersAndCiphertextsAreRejected()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString originalPath = directory.filePath(QStringLiteral("original.vault"));
        const QString truncatedHeaderPath = directory.filePath(QStringLiteral("truncated-header.vault"));
        const QString truncatedCiphertextPath = directory.filePath(QStringLiteral("truncated-ciphertext.vault"));
        FileSecretStore originalStore(originalPath);
        const QByteArray passphrase("truncation regression passphrase");
        const QString identifier = secretIdentifierForAccount(
            QStringLiteral("alice@example.org"), QStringLiteral("xmpp-password"));

        QString error;
        QVERIFY2(originalStore.create(FileSecretStore::ProtectionMode::Passphrase,
                                      passphrase, &error), qPrintable(error));
        QVERIFY2(originalStore.setSecret(identifier, QByteArray("never expose this value"),
                                         passphrase, &error), qPrintable(error));

        QFile originalFile(originalPath);
        QVERIFY(originalFile.open(QIODevice::ReadOnly));
        const QByteArray originalBytes = originalFile.readAll();
        originalFile.close();
        QVERIFY(originalBytes.size() > 64);

        QFile truncatedHeaderFile(truncatedHeaderPath);
        QVERIFY(truncatedHeaderFile.open(QIODevice::WriteOnly));
        QCOMPARE(truncatedHeaderFile.write(originalBytes.left(5)), qint64(5));
        truncatedHeaderFile.close();

        FileSecretStore truncatedHeaderStore(truncatedHeaderPath);
        QByteArray recovered("stale output");
        QVERIFY(!truncatedHeaderStore.secret(identifier, passphrase, &recovered, &error));
        QVERIFY(recovered.isEmpty());
        QVERIFY(!error.isEmpty());

        QFile truncatedCiphertextFile(truncatedCiphertextPath);
        QVERIFY(truncatedCiphertextFile.open(QIODevice::WriteOnly));
        const QByteArray truncatedCiphertext = originalBytes.left(originalBytes.size() - 1);
        QCOMPARE(truncatedCiphertextFile.write(truncatedCiphertext),
                 static_cast<qint64>(truncatedCiphertext.size()));
        truncatedCiphertextFile.close();

        FileSecretStore truncatedCiphertextStore(truncatedCiphertextPath);
        recovered = QByteArray("stale output");
        error.clear();
        QVERIFY(!truncatedCiphertextStore.secret(identifier, passphrase, &recovered, &error));
        QVERIFY(recovered.isEmpty());
        QVERIFY(!error.isEmpty());

        QFile unchangedOriginalFile(originalPath);
        QVERIFY(unchangedOriginalFile.open(QIODevice::ReadOnly));
        QCOMPARE(unchangedOriginalFile.readAll(), originalBytes);
        QByteArray originalRecovered;
        QVERIFY2(originalStore.secret(identifier, passphrase, &originalRecovered, &error),
                 qPrintable(error));
        QCOMPARE(originalRecovered, QByteArray("never expose this value"));
    }

    void ciphertextTamperingIsDetected()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("vault.bin"));
        FileSecretStore store(path);
        const QByteArray passphrase("another long test passphrase");

        QString error;
        QVERIFY2(store.create(FileSecretStore::ProtectionMode::Passphrase,
                              passphrase, &error), qPrintable(error));
        QVERIFY2(store.setSecret(QStringLiteral("account/secret"),
                                 QByteArray("authenticated content"),
                                 passphrase, &error), qPrintable(error));

        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QByteArray bytes = file.readAll();
        QVERIFY(bytes.size() > 64);
        bytes[bytes.size() - 1] = static_cast<char>(bytes.at(bytes.size() - 1) ^ 0x01);
        QVERIFY(file.seek(0));
        QCOMPARE(file.write(bytes), bytes.size());
        QVERIFY(file.resize(bytes.size()));
        file.close();

        QByteArray recovered;
        QVERIFY(!store.secret(QStringLiteral("account/secret"),
                              passphrase, &recovered, &error));
        QVERIFY(recovered.isEmpty());
        QVERIFY(!error.isEmpty());
    }

    void plaintextStoreIsExplicitAndOwnerOnlyOnUnix()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("plaintext.bin"));
        FileSecretStore store(path);

        QString error;
        QVERIFY(!store.create(FileSecretStore::ProtectionMode::Passphrase,
                              QByteArray("short"), &error));
        QVERIFY(!QFileInfo::exists(path));

        QVERIFY2(store.create(FileSecretStore::ProtectionMode::Plaintext, {}, &error),
                 qPrintable(error));
        QVERIFY2(store.setSecret(QStringLiteral("account/plain"),
                                 QByteArray("deliberately plaintext"), {}, &error),
                 qPrintable(error));

        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QByteArray bytes = file.readAll();
        QVERIFY(bytes.contains("deliberately plaintext"));

#ifdef Q_OS_UNIX
        const QFileDevice::Permissions permissions = QFileInfo(path).permissions();
        QVERIFY(permissions.testFlag(QFileDevice::ReadOwner));
        QVERIFY(permissions.testFlag(QFileDevice::WriteOwner));
        QVERIFY(!permissions.testFlag(QFileDevice::ReadGroup));
        QVERIFY(!permissions.testFlag(QFileDevice::WriteGroup));
        QVERIFY(!permissions.testFlag(QFileDevice::ReadOther));
        QVERIFY(!permissions.testFlag(QFileDevice::WriteOther));
#endif

        QByteArray recovered;
        QVERIFY2(store.secret(QStringLiteral("account/plain"), {}, &recovered, &error),
                 qPrintable(error));
        QCOMPARE(recovered, QByteArray("deliberately plaintext"));
        QVERIFY(!store.secret(QStringLiteral("account/plain"),
                              QByteArray("not allowed"), &recovered, &error));
        QVERIFY(recovered.isEmpty());
        QVERIFY(!store.removeSecret(QStringLiteral("account/plain"),
                                    QByteArray("not allowed"), &error));
        QVERIFY2(store.secret(QStringLiteral("account/plain"), {}, &recovered, &error),
                 qPrintable(error));
        QCOMPARE(recovered, QByteArray("deliberately plaintext"));
        QVERIFY(!store.setSecret(QStringLiteral("account/plain"),
                                 QByteArray("must not write with passphrase argument"),
                                 QByteArray("not allowed"), &error));
    }

    void encryptedStorePassphraseCanBeChanged()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("vault.bin"));
        FileSecretStore store(path);
        const QByteArray oldPassphrase("correct old vault passphrase");
        const QByteArray newPassphrase("different new vault passphrase");

        QString error;
        QVERIFY2(store.create(FileSecretStore::ProtectionMode::Passphrase,
                              oldPassphrase, &error), qPrintable(error));
        QVERIFY2(store.setSecret(QStringLiteral("account/first"),
                                 QByteArray("first credential"), oldPassphrase, &error),
                 qPrintable(error));
        QVERIFY2(store.setSecret(QStringLiteral("account/second"),
                                 QByteArray("second credential"), oldPassphrase, &error),
                 qPrintable(error));

        QFile beforeFile(path);
        QVERIFY(beforeFile.open(QIODevice::ReadOnly));
        const QByteArray originalBytes = beforeFile.readAll();
        beforeFile.close();

        QVERIFY2(store.changePassphrase(oldPassphrase, newPassphrase, &error),
                 qPrintable(error));

        QFile afterFile(path);
        QVERIFY(afterFile.open(QIODevice::ReadOnly));
        const QByteArray rotatedBytes = afterFile.readAll();
        QVERIFY(rotatedBytes != originalBytes);

        QByteArray recovered;
        QVERIFY(!store.secret(QStringLiteral("account/first"), oldPassphrase,
                              &recovered, &error));
        QVERIFY(recovered.isEmpty());

        QVERIFY2(store.secret(QStringLiteral("account/first"), newPassphrase,
                              &recovered, &error), qPrintable(error));
        QCOMPARE(recovered, QByteArray("first credential"));
        QVERIFY2(store.secret(QStringLiteral("account/second"), newPassphrase,
                              &recovered, &error), qPrintable(error));
        QCOMPARE(recovered, QByteArray("second credential"));
    }

    void failedPassphraseChangePreservesOriginalVault()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("vault.bin"));
        FileSecretStore store(path);
        const QByteArray passphrase("known good vault passphrase");
        const QByteArray replacement("replacement vault passphrase");

        QString error;
        QVERIFY2(store.create(FileSecretStore::ProtectionMode::Passphrase,
                              passphrase, &error), qPrintable(error));
        QVERIFY2(store.setSecret(QStringLiteral("account/secret"),
                                 QByteArray("do not lose this"), passphrase, &error),
                 qPrintable(error));

        QFile beforeFile(path);
        QVERIFY(beforeFile.open(QIODevice::ReadOnly));
        const QByteArray originalBytes = beforeFile.readAll();
        beforeFile.close();

        QVERIFY(!store.changePassphrase(QByteArray("incorrect old passphrase"),
                                        replacement, &error));
        QVERIFY(!error.isEmpty());

        QVERIFY(!store.changePassphrase(passphrase, QByteArray("short"), &error));
        QVERIFY(!error.isEmpty());

        QFile afterFile(path);
        QVERIFY(afterFile.open(QIODevice::ReadOnly));
        QCOMPARE(afterFile.readAll(), originalBytes);

        QByteArray recovered;
        QVERIFY2(store.secret(QStringLiteral("account/secret"), passphrase,
                              &recovered, &error), qPrintable(error));
        QCOMPARE(recovered, QByteArray("do not lose this"));
        QVERIFY(!store.secret(QStringLiteral("account/secret"), replacement,
                              &recovered, &error));
        QVERIFY(recovered.isEmpty());
    }

    void plaintextStoreCannotBeChangedToPassphraseThroughRotation()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("plaintext.bin"));
        FileSecretStore store(path);

        QString error;
        QVERIFY2(store.create(FileSecretStore::ProtectionMode::Plaintext, {}, &error),
                 qPrintable(error));
        QVERIFY2(store.setSecret(QStringLiteral("account/plain"),
                                 QByteArray("plain value"), {}, &error), qPrintable(error));

        QFile beforeFile(path);
        QVERIFY(beforeFile.open(QIODevice::ReadOnly));
        const QByteArray originalBytes = beforeFile.readAll();
        beforeFile.close();

        QVERIFY(!store.changePassphrase({}, QByteArray("new vault passphrase"), &error));
        QVERIFY(!error.isEmpty());

        QFile afterFile(path);
        QVERIFY(afterFile.open(QIODevice::ReadOnly));
        QCOMPARE(afterFile.readAll(), originalBytes);
        QByteArray recovered;
        QVERIFY2(store.secret(QStringLiteral("account/plain"), {}, &recovered, &error),
                 qPrintable(error));
        QCOMPARE(recovered, QByteArray("plain value"));
    }

    void identifiersAndFormatsAreValidated()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = directory.filePath(QStringLiteral("vault.bin"));
        FileSecretStore store(path);
        QString error;

        QVERIFY2(store.create(FileSecretStore::ProtectionMode::Plaintext, {}, &error),
                 qPrintable(error));
        QVERIFY(!store.setSecret(QString(), QByteArray("value"), {}, &error));
        QVERIFY(!store.setSecret(QString(513, u'x'), QByteArray("value"), {}, &error));

        QFile file(path);
        QVERIFY(file.open(QIODevice::ReadWrite));
        QByteArray bytes = file.readAll();
        QVERIFY(bytes.size() > 10);
        bytes[8] = static_cast<char>(99);
        QVERIFY(file.seek(0));
        QCOMPARE(file.write(bytes), bytes.size());
        QVERIFY(file.resize(bytes.size()));
        file.close();

        QByteArray recovered;
        QVERIFY(!store.secret(QStringLiteral("account/secret"), {}, &recovered, &error));
        QVERIFY(recovered.isEmpty());
    }
};

int main(int argc, char *argv[])
{
    QCoreApplication application(argc, argv);
    const QStringList arguments = application.arguments();
    if (arguments.size() == 4
        && arguments.at(1) == QStringLiteral("--leave-uncommitted-save-file")) {
        QSaveFile interruptedFile(arguments.at(2));
        if (!interruptedFile.open(QIODevice::WriteOnly)) {
            std::_Exit(2);
        }
        const QByteArray partialReplacement("incomplete replacement vault");
        if (interruptedFile.write(partialReplacement) != partialReplacement.size()
            || !interruptedFile.flush()) {
            std::_Exit(3);
        }

        QFile markerFile(arguments.at(3));
        const QByteArray marker("partial-write-flushed");
        if (!markerFile.open(QIODevice::WriteOnly | QIODevice::Truncate)
            || markerFile.write(marker) != marker.size()
            || !markerFile.flush()) {
            std::_Exit(4);
        }
        markerFile.close();

        // Bypass QSaveFile destructor to model abrupt process termination.
        std::_Exit(0);
    }

    tst_SecretStore test;
    return QTest::qExec(&test, argc, argv);
}
#include "tst_secretstore.moc"
