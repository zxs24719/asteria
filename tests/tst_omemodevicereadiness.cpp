#include "OmemoDeviceReadiness.h"

#include <QtTest>

class OmemoDeviceReadinessTest final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void beginsOnlyOnce();
    void completesOnlyCurrentRequest();
    void recordsBoundedFailures();
    void invalidationMakesOldCallbacksStale();
    void resetClearsAllPeers();
};

void OmemoDeviceReadinessTest::beginsOnlyOnce()
{
    Asteria::OmemoDeviceReadiness readiness;
    QVERIFY(readiness.beginPreparation(QString()) == 0);
    QVERIFY(readiness.beginPreparation(QStringLiteral("alice@example.org")) != 0);
    QCOMPARE(readiness.phase(QStringLiteral("alice@example.org")),
             Asteria::OmemoDeviceReadiness::Phase::Preparing);
    QVERIFY(readiness.beginPreparation(QStringLiteral("alice@example.org")) == 0);
}

void OmemoDeviceReadinessTest::completesOnlyCurrentRequest()
{
    Asteria::OmemoDeviceReadiness readiness;
    const QString peer = QStringLiteral("alice@example.org");
    const quint64 token = readiness.beginPreparation(peer);
    QVERIFY(token != 0);
    QVERIFY(readiness.completePreparation(peer, token));
    QCOMPARE(readiness.phase(peer), Asteria::OmemoDeviceReadiness::Phase::Ready);
    QVERIFY(!readiness.completePreparation(peer, token));
    QCOMPARE(readiness.error(peer), QString());
}

void OmemoDeviceReadinessTest::recordsBoundedFailures()
{
    Asteria::OmemoDeviceReadiness readiness;
    const QString peer = QStringLiteral("alice@example.org");
    const quint64 token = readiness.beginPreparation(peer);
    QVERIFY(readiness.failPreparation(peer, token, QString(600, QLatin1Char('x'))));
    QCOMPARE(readiness.phase(peer), Asteria::OmemoDeviceReadiness::Phase::Failed);
    QCOMPARE(readiness.error(peer).size(), 512);
    QVERIFY(readiness.beginPreparation(peer) == 0);
}

void OmemoDeviceReadinessTest::invalidationMakesOldCallbacksStale()
{
    Asteria::OmemoDeviceReadiness readiness;
    const QString peer = QStringLiteral("alice@example.org");
    const quint64 oldToken = readiness.beginPreparation(peer);
    QVERIFY(oldToken != 0);

    readiness.invalidate(peer);
    const quint64 newToken = readiness.beginPreparation(peer);
    QVERIFY(newToken != 0);
    QVERIFY(newToken != oldToken);
    QVERIFY(!readiness.isCurrent(peer, oldToken));
    QVERIFY(!readiness.completePreparation(peer, oldToken));
    QVERIFY(readiness.isCurrent(peer, newToken));
    QVERIFY(readiness.completePreparation(peer, newToken));
}

void OmemoDeviceReadinessTest::resetClearsAllPeers()
{
    Asteria::OmemoDeviceReadiness readiness;
    const quint64 first = readiness.beginPreparation(QStringLiteral("alice@example.org"));
    const quint64 second = readiness.beginPreparation(QStringLiteral("bob@example.org"));
    QVERIFY(first != 0);
    QVERIFY(second != 0);

    readiness.reset();
    QCOMPARE(readiness.phase(QStringLiteral("alice@example.org")),
             Asteria::OmemoDeviceReadiness::Phase::Unknown);
    QCOMPARE(readiness.phase(QStringLiteral("bob@example.org")),
             Asteria::OmemoDeviceReadiness::Phase::Unknown);
    QVERIFY(!readiness.isCurrent(QStringLiteral("alice@example.org"), first));
}

QTEST_GUILESS_MAIN(OmemoDeviceReadinessTest)
#include "tst_omemodevicereadiness.moc"
