#pragma once

#include <QSettings>

namespace Asteria {

inline constexpr auto AutomaticReconnectSettingsKey = "connection/automaticReconnect";

inline bool automaticReconnectEnabled(const QSettings &settings)
{
    return settings.value(QString::fromLatin1(AutomaticReconnectSettingsKey), true).toBool();
}

inline void storeAutomaticReconnectPreference(QSettings &settings, bool enabled)
{
    settings.setValue(QString::fromLatin1(AutomaticReconnectSettingsKey), enabled);
}

} // namespace Asteria
