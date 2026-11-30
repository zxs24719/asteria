#include "ArchiveDateRange.h"

#include <QtTest>

using Asteria::ArchiveDateRangeError;
using Asteria::parseArchiveDateRange;

class ArchiveDateRangeTest final : public QObject
{
    Q_OBJECT

private slots:
    void parsesInclusiveUtcBoundaries()
    {
        ArchiveDateRangeError error;
        const auto range = parseArchiveDateRange(QStringLiteral("2026-06-01"),
                                                 QStringLiteral("2026-06-30"),
                                                 &error);
        QVERIFY(range.has_value());
        QCOMPARE(error, ArchiveDateRangeError::None);
        QCOMPARE(range->startUtc,
                 QDateTime::fromString(QStringLiteral("2026-06-01T00:00:00.000Z"),
                                       Qt::ISODateWithMs));
        QCOMPARE(range->endUtc,
                 QDateTime::fromString(QStringLiteral("2026-06-30T23:59:59.999Z"),
                                       Qt::ISODateWithMs));
        QCOMPARE(range->startUtc.timeSpec(), Qt::UTC);
        QCOMPARE(range->endUtc.timeSpec(), Qt::UTC);
    }

    void supportsEitherOpenBoundaryAndNoFilter()
    {
        const auto startOnly = parseArchiveDateRange(QStringLiteral("2026-01-02"), {});
        QVERIFY(startOnly.has_value());
        QVERIFY(startOnly->startUtc.isValid());
        QVERIFY(!startOnly->endUtc.isValid());

        const auto endOnly = parseArchiveDateRange({}, QStringLiteral("2026-01-03"));
        QVERIFY(endOnly.has_value());
        QVERIFY(!endOnly->startUtc.isValid());
        QVERIFY(endOnly->endUtc.isValid());

        const auto unrestricted = parseArchiveDateRange({}, {});
        QVERIFY(unrestricted.has_value());
        QVERIFY(!unrestricted->startUtc.isValid());
        QVERIFY(!unrestricted->endUtc.isValid());
    }

    void rejectsInvalidStartAndEndDates()
    {
        ArchiveDateRangeError error;
        QVERIFY(!parseArchiveDateRange(QStringLiteral("2026-02-30"), {}, &error).has_value());
        QCOMPARE(error, ArchiveDateRangeError::InvalidStartDate);

        QVERIFY(!parseArchiveDateRange({}, QStringLiteral("2026/02/28"), &error).has_value());
        QCOMPARE(error, ArchiveDateRangeError::InvalidEndDate);
    }

    void rejectsStartAfterEnd()
    {
        ArchiveDateRangeError error;
        QVERIFY(!parseArchiveDateRange(QStringLiteral("2026-07-01"),
                                       QStringLiteral("2026-06-30"), &error).has_value());
        QCOMPARE(error, ArchiveDateRangeError::StartAfterEnd);
    }

    void trimsWhitespaceButRequiresCanonicalIsoDates()
    {
        const auto range = parseArchiveDateRange(QStringLiteral(" 2026-03-01 "),
                                                 QStringLiteral("2026-03-02 "));
        QVERIFY(range.has_value());
        QVERIFY(!parseArchiveDateRange(QStringLiteral("2026-3-1"), {}).has_value());
    }
};

QTEST_GUILESS_MAIN(ArchiveDateRangeTest)
#include "tst_archivedaterange.moc"
