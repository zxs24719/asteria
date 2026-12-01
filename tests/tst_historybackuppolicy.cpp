#include "HistoryBackupPolicy.h"

#include <QtTest>

class HistoryBackupPolicyTest final : public QObject
{
    Q_OBJECT

private slots:
    void firstBackupIsDue()
    {
        const auto now = QDateTime::fromString(
            QStringLiteral("2026-12-01T12:00:00Z"), Qt::ISODate);
        QVERIFY(Asteria::isScheduledHistoryBackupDue({}, now));
    }

    void backupBecomesDueAtSevenDayBoundary()
    {
        const auto last = QDateTime::fromString(
            QStringLiteral("2026-11-24T12:00:00Z"), Qt::ISODate);
        const auto now = QDateTime::fromString(
            QStringLiteral("2026-12-01T12:00:00Z"), Qt::ISODate);
        QVERIFY(Asteria::isScheduledHistoryBackupDue(last, now));
    }

    void backupIsNotDueBeforeSevenDays()
    {
        const auto last = QDateTime::fromString(
            QStringLiteral("2026-11-24T12:00:00Z"), Qt::ISODate);
        const auto now = QDateTime::fromString(
            QStringLiteral("2026-12-01T11:59:59Z"), Qt::ISODate);
        QVERIFY(!Asteria::isScheduledHistoryBackupDue(last, now));
    }

    void futureTimestampDoesNotTriggerBackup()
    {
        const auto last = QDateTime::fromString(
            QStringLiteral("2026-12-02T12:00:00Z"), Qt::ISODate);
        const auto now = QDateTime::fromString(
            QStringLiteral("2026-12-01T12:00:00Z"), Qt::ISODate);
        QVERIFY(!Asteria::isScheduledHistoryBackupDue(last, now));
    }

    void invalidCurrentTimeDoesNotTriggerBackup()
    {
        QVERIFY(!Asteria::isScheduledHistoryBackupDue({}, {}));
    }

    void retentionCountIsBounded()
    {
        QCOMPARE(Asteria::ScheduledHistoryBackupRetentionCount, 8);
    }
};

QTEST_GUILESS_MAIN(HistoryBackupPolicyTest)
#include "tst_historybackuppolicy.moc"
