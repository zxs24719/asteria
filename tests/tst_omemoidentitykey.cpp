#include "OmemoIdentityKey.h"

#include <QtTest>

class OmemoIdentityKeyTest final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void decodesExactIdentityKeyBytes();
    void acceptsUppercaseHex();
    void rejectsMalformedHex();
    void rejectsOversizedInput();
};

void OmemoIdentityKeyTest::decodesExactIdentityKeyBytes()
{
    const auto key = Asteria::decodeOmemoIdentityKeyHex(
        QStringLiteral("00112233445566778899aabbccddeeff"));
    QVERIFY(key.has_value());
    QCOMPARE(*key, QByteArray::fromHex("00112233445566778899aabbccddeeff"));
}

void OmemoIdentityKeyTest::acceptsUppercaseHex()
{
    const auto key = Asteria::decodeOmemoIdentityKeyHex(
        QStringLiteral("AABBCCDDEEFF"));
    QVERIFY(key.has_value());
    QCOMPARE(*key, QByteArray::fromHex("aabbccddeeff"));
}

void OmemoIdentityKeyTest::rejectsMalformedHex()
{
    QVERIFY(!Asteria::decodeOmemoIdentityKeyHex(QString()).has_value());
    QVERIFY(!Asteria::decodeOmemoIdentityKeyHex(QStringLiteral("abc")).has_value());
    QVERIFY(!Asteria::decodeOmemoIdentityKeyHex(QStringLiteral("aa:bb")).has_value());
    QVERIFY(!Asteria::decodeOmemoIdentityKeyHex(QStringLiteral("aazz")).has_value());
    QVERIFY(!Asteria::decodeOmemoIdentityKeyHex(QString::fromUtf8("aaé")).has_value());
}

void OmemoIdentityKeyTest::rejectsOversizedInput()
{
    QVERIFY(!Asteria::decodeOmemoIdentityKeyHex(QString(1026, QLatin1Char('a'))).has_value());
}

QTEST_GUILESS_MAIN(OmemoIdentityKeyTest)
#include "tst_omemoidentitykey.moc"
