#include "OmemoIdentityKey.h"

#include <QtTest>

class OmemoIdentityKeyTest final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void decodesExactIdentityKeyBytes();
    void acceptsUppercaseHex();
    void formatsFingerprintAsEightGroups();
    void rejectsMalformedHex();
    void rejectsWrongIdentityKeyLengths();
};

void OmemoIdentityKeyTest::decodesExactIdentityKeyBytes()
{
    const auto key = Asteria::decodeOmemoIdentityKeyHex(
        QStringLiteral("00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"));
    QVERIFY(key.has_value());
    QCOMPARE(key->size(), 32);
    QCOMPARE(*key, QByteArray::fromHex(
                       "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"));
}

void OmemoIdentityKeyTest::acceptsUppercaseHex()
{
    const auto key = Asteria::decodeOmemoIdentityKeyHex(
        QStringLiteral("00112233445566778899AABBCCDDEEFF00112233445566778899AABBCCDDEEFF"));
    QVERIFY(key.has_value());
    QCOMPARE(key->size(), 32);
    QCOMPARE(*key, QByteArray::fromHex(
                       "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff"));
}

void OmemoIdentityKeyTest::formatsFingerprintAsEightGroups()
{
    const QByteArray key = QByteArray::fromHex(
        "00112233445566778899aabbccddeeff00112233445566778899aabbccddeeff");
    QCOMPARE(Asteria::formatOmemoIdentityKeyFingerprint(key),
             QStringLiteral("00112233 44556677 8899aabb ccddeeff "
                            "00112233 44556677 8899aabb ccddeeff"));
    QCOMPARE(Asteria::formatOmemoIdentityKeyFingerprint(QByteArray(31, char(0))), QString());
}

void OmemoIdentityKeyTest::rejectsMalformedHex()
{
    QVERIFY(!Asteria::decodeOmemoIdentityKeyHex(QString()).has_value());
    QVERIFY(!Asteria::decodeOmemoIdentityKeyHex(QStringLiteral("abc")).has_value());
    QVERIFY(!Asteria::decodeOmemoIdentityKeyHex(QStringLiteral("aa:bb")).has_value());
    QVERIFY(!Asteria::decodeOmemoIdentityKeyHex(QStringLiteral("aazz")).has_value());
    QVERIFY(!Asteria::decodeOmemoIdentityKeyHex(QString::fromUtf8("aaé")).has_value());
}

void OmemoIdentityKeyTest::rejectsWrongIdentityKeyLengths()
{
    QVERIFY(!Asteria::decodeOmemoIdentityKeyHex(QString(32, QLatin1Char('a'))).has_value());
    QVERIFY(!Asteria::decodeOmemoIdentityKeyHex(QString(66, QLatin1Char('a'))).has_value());
}

QTEST_GUILESS_MAIN(OmemoIdentityKeyTest)
#include "tst_omemoidentitykey.moc"
