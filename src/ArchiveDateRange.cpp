#include "ArchiveDateRange.h"

#include <QDate>
#include <QTime>

namespace Asteria {
namespace {

bool parseIsoDate(const QString &text, QDate *date)
{
    if (text.size() != 10 || text.at(4) != u'-' || text.at(7) != u'-')
        return false;

    for (qsizetype i = 0; i < text.size(); ++i) {
        if (i == 4 || i == 7)
            continue;
        if (!text.at(i).isDigit())
            return false;
    }

    *date = QDate::fromString(text, Qt::ISODate);
    return date->isValid() && date->toString(Qt::ISODate) == text;
}

QDateTime utcBoundary(const QDate &date, bool endOfDay)
{
    const QString time = endOfDay
        ? QStringLiteral("T23:59:59.999Z")
        : QStringLiteral("T00:00:00.000Z");
    return QDateTime::fromString(date.toString(Qt::ISODate) + time,
                                 Qt::ISODateWithMs);
}

} // namespace

std::optional<ArchiveDateRange> parseArchiveDateRange(
    const QString &startDate, const QString &endDate,
    ArchiveDateRangeError *error)
{
    if (error)
        *error = ArchiveDateRangeError::None;

    const QString startText = startDate.trimmed();
    const QString endText = endDate.trimmed();

    ArchiveDateRange range;
    if (!startText.isEmpty()) {
        QDate date;
        if (!parseIsoDate(startText, &date)) {
            if (error)
                *error = ArchiveDateRangeError::InvalidStartDate;
            return std::nullopt;
        }
        range.startUtc = utcBoundary(date, false);
        if (!range.startUtc.isValid()) {
            if (error)
                *error = ArchiveDateRangeError::InvalidStartDate;
            return std::nullopt;
        }
    }

    if (!endText.isEmpty()) {
        QDate date;
        if (!parseIsoDate(endText, &date)) {
            if (error)
                *error = ArchiveDateRangeError::InvalidEndDate;
            return std::nullopt;
        }
        range.endUtc = utcBoundary(date, true);
        if (!range.endUtc.isValid()) {
            if (error)
                *error = ArchiveDateRangeError::InvalidEndDate;
            return std::nullopt;
        }
    }

    if (range.startUtc.isValid() && range.endUtc.isValid()
        && range.startUtc > range.endUtc) {
        if (error)
            *error = ArchiveDateRangeError::StartAfterEnd;
        return std::nullopt;
    }

    return range;
}

} // namespace Asteria
