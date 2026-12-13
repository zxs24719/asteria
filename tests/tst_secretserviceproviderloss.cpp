#include "SecretStore.h"
#include "SecretServiceValue.h"

#include <QTemporaryDir>
#include <QTest>

class tst_SecretServiceProviderLoss final : public QObject
{
    Q_OBJECT

private:
    QTemporaryDir m_directory;
    QByteArray m_previousSessionBusAddress;
    bool m_hadSessionBusAddress = false;

private Q_SLOTS:
    void initTestCase()
    {
        QVERIFY(m_directory.isValid());

        m_hadSessionBusAddress = qEnvironmentVariableIsSet("DBUS_SESSION_BUS_ADDRESS");
        m_previousSessionBusAddress = qgetenv("DBUS_SESSION_BUS_ADDRESS");

        const QByteArray unavailableAddress =
            QByteArrayLiteral("unix:path=")
            + m_directory.filePath(QStringLiteral("unavailable-session-bus.sock")).toUtf8();
        QVERIFY(qputenv("DBUS_SESSION_BUS_ADDRESS", unavailableAddress));
    }

    void cleanupTestCase()
    {
        if (m_hadSessionBusAddress)
            qputenv("DBUS_SESSION_BUS_ADDRESS", m_previousSessionBusAddress);
        else
            qunsetenv("DBUS_SESSION_BUS_ADDRESS");
    }

    void base64DecoderWipesEncodedAndRejectedBuffers()
    {
        const QByteArray original = QByteArray::fromHex("0062696e617279ff");
        QByteArray encoded = original.toBase64();
        QByteArray decoded("previous output must be wiped");

        QVERIFY(SecretServiceValue::decodeBase64AndWipeInput(encoded, &decoded));
        QCOMPARE(decoded, original);
        QVERIFY(encoded.isEmpty());

        QByteArray malformed("c2VjcmV0!");
        decoded = QByteArray("stale decoded content");
        QVERIFY(!SecretServiceValue::decodeBase64AndWipeInput(malformed, &decoded));
        QVERIFY(malformed.isEmpty());
        QVERIFY(decoded.isEmpty());
    }

    void base64DecoderWipesInputWhenOutputIsUnavailable()
    {
        QByteArray encoded("c2VjcmV0");

        QVERIFY(!SecretServiceValue::decodeBase64AndWipeInput(encoded, nullptr));
        QVERIFY(encoded.isEmpty());
    }

    void base64DecoderRejectsAliasedBuffersAndWipesInput()
    {
        QByteArray encoded("c2VjcmV0");

        QVERIFY(!SecretServiceValue::decodeBase64AndWipeInput(encoded, &encoded));
        QVERIFY(encoded.isEmpty());
    }

    void base64EncoderWipesInputCopy()
    {
        const QByteArray original = QByteArray::fromHex("0062696e617279ff");
        QByteArray plaintextCopy(original.constData(), original.size());
        QByteArray encoded("previous encoded output");

        QVERIFY(SecretServiceValue::encodeBase64AndWipeInput(plaintextCopy, &encoded));
        QCOMPARE(encoded, original.toBase64());
        QVERIFY(plaintextCopy.isEmpty());
    }

    void base64EncoderWipesInputWhenOutputIsUnavailable()
    {
        QByteArray plaintextCopy("temporary credential copy");

        QVERIFY(!SecretServiceValue::encodeBase64AndWipeInput(plaintextCopy, nullptr));
        QVERIFY(plaintextCopy.isEmpty());
    }

    void base64EncoderRejectsAliasedBuffersAndWipesInput()
    {
        QByteArray plaintextCopy("temporary credential copy");

        QVERIFY(!SecretServiceValue::encodeBase64AndWipeInput(plaintextCopy, &plaintextCopy));
        QVERIFY(plaintextCopy.isEmpty());
    }

    void secretServiceItemStateClassificationDistinguishesMissingLockedAndUnlocked()
    {
        QString error;

        QVERIFY(!SecretServiceValue::matchingItemsAreUnlocked(false, false, &error));
        QCOMPARE(error, QStringLiteral("The secret was not found in the Secret Service provider"));

        error.clear();
        QVERIFY(!SecretServiceValue::matchingItemsAreUnlocked(true, true, &error));
        QVERIFY(error.contains(QStringLiteral("still locked")));
        QVERIFY(error.contains(QStringLiteral("unlock prompt")));
        QVERIFY(error != QStringLiteral("The secret was not found in the Secret Service provider"));

        error = QStringLiteral("stale error");
        QVERIFY(SecretServiceValue::matchingItemsAreUnlocked(true, false, &error));
        QVERIFY(error.isEmpty());
    }

    void unavailableSessionBusFailsClosedForEveryOperation()
    {
        SecretServiceStore store;
        const QString identifier = QStringLiteral("account/provider-loss-test/password");
        QString error;

        QByteArray recovered("stale output must be cleared");
        QVERIFY(!store.secret(identifier, {}, &recovered, &error));
        QVERIFY(recovered.isEmpty());
        QVERIFY(!error.isEmpty());
        QVERIFY(error != QStringLiteral("The secret was not found in the Secret Service provider"));

        error.clear();
        QVERIFY(!store.setSecret(identifier, QByteArray("test-only credential"), {}, &error));
        QVERIFY(!error.isEmpty());

        error.clear();
        QVERIFY(!store.removeSecret(identifier, {}, &error));
        QVERIFY(!error.isEmpty());
    }
};

QTEST_GUILESS_MAIN(tst_SecretServiceProviderLoss)
#include "tst_secretserviceproviderloss.moc"
