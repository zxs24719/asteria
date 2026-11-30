#pragma once

#include <QDateTime>
#include <QString>

#include <optional>

namespace Asteria {

enum class ArchiveDateRangeError {
    None,
    InvalidStartDate,
    InvalidEndDate,
    StartAfterEnd
};

struct ArchiveDateRange final {
    QDateTime startUtc;
    QDateTime endUtc;
};

// Parses optional inclusive UTC date boundaries in strict YYYY-MM-DD form.
// An empty boundary means unbounded. An entirely empty range is valid.
std::optional<ArchiveDateRange> parseArchiveDateRange(
    const QString &startDate, const QString &endDate,
    ArchiveDateRangeError *error = nullptr);

} // namespace Asteria
