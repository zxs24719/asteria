#include "CredentialVaultFileLock.h"

#include <QFileInfo>
#include <QTemporaryDir>
#include <QTest>

class tst_CredentialVaultFileLock final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void sameVaultCannotBeLockedTwice()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString vaultPath = directory.filePath(QStringLiteral("credentials.vault"));
        const QString lockPath = vaultPath + QStringLiteral(".lock"));

        {
            CredentialVaultFileLock first(vaultPath, 0);
            QVERIFY2(first.isLocked(), qPrintable(first.errorString()));
            QVERIFY(QFileInfo::exists(lockPath));

            CredentialVaultFileLock second(vaultPath, 25);
            QVERIFY(!second.isLocked());
            QCOMPARE(second.error(), QLockFile::LockFailedError);
            QVERIFY(!second.errorString().isEmpty());
        }

        QVERIFY(!QFileInfo::exists(lockPath));

        CredentialVaultFileLock afterRelease(vaultPath, 0);
        QVERIFY2(afterRelease.isLocked(), qPrintable(afterRelease.errorString()));
    }

    void differentVaultsHaveIndependentLocks()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString firstPath = directory.filePath(QStringLiteral("first.vault"));
        const QString secondPath = directory.filePath(QStringLiteral("second.vault"));

        CredentialVaultFileLock first(firstPath, 0);
        CredentialVaultFileLock second(secondPath, 0);
        QVERIFY2(first.isLocked(), qPrintable(first.errorString()));
        QVERIFY2(second.isLocked(), qPrintable(second.errorString()));
    }
};

QTEST_GUILESS_MAIN(tst_CredentialVaultFileLock)
#include "tst_credentialvaultfilelock.moc"
