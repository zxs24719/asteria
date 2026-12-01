#pragma once

#include <QDateTime>

namespace Asteria {

inline constexpr int ScheduledHistoryBackupIntervalDays = 7;
inline constexpr int ScheduledHistoryBackupRetentionCount = 8;

inline bool isScheduledHistoryBackupDue(const QDateTime &lastSuccessfulBackup,
                                       const QDateTime &nowUtc)
{
    if (!nowUtc.isValid())
        return false;
    if (!lastSuccessfulBackup.isValid())
        return true;

    return lastSuccessfulBackup.toUTC().addDays(ScheduledHistoryBackupIntervalDays)
        <= nowUtc.toUTC();
}

} // namespace Asteria
