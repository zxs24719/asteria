#include "MessageRetryPolicy.h"

#include <QtTest>

class MessageRetryPolicyTest final : public QObject
{
    Q_OBJECT

private slots:
    void retryDelayUsesBoundedBackoff()
    {
        QCOMPARE(Asteria::automaticMessageRetryDelayMs(1), 2000);
        QCOMPARE(Asteria::automaticMessageRetryDelayMs(2), 5000);
        QCOMPARE(Asteria::automaticMessageRetryDelayMs(3), 15000);
        QCOMPARE(Asteria::automaticMessageRetryDelayMs(4), 30000);
        QCOMPARE(Asteria::automaticMessageRetryDelayMs(5), 30000);
    }

    void automaticRetryLimitIsEnforced()
    {
        QVERIFY(!Asteria::isAutomaticMessageRetryAllowed(0));
        QVERIFY(Asteria::isAutomaticMessageRetryAllowed(1));
        QVERIFY(Asteria::isAutomaticMessageRetryAllowed(4));
        QVERIFY(!Asteria::isAutomaticMessageRetryAllowed(5));
    }

    void onlyExplicitDisconnectionPausesRetries()
    {
        QVERIFY(Asteria::shouldPauseAutomaticMessageRetries(
            Asteria::NetworkReachabilityHint::Disconnected));
        QVERIFY(!Asteria::shouldPauseAutomaticMessageRetries(
            Asteria::NetworkReachabilityHint::Unknown));
        QVERIFY(!Asteria::shouldPauseAutomaticMessageRetries(
            Asteria::NetworkReachabilityHint::Local));
        QVERIFY(!Asteria::shouldPauseAutomaticMessageRetries(
            Asteria::NetworkReachabilityHint::Site));
        QVERIFY(!Asteria::shouldPauseAutomaticMessageRetries(
            Asteria::NetworkReachabilityHint::Online));
    }
};

QTEST_GUILESS_MAIN(MessageRetryPolicyTest)
#include "tst_messageretrypolicy.moc"
