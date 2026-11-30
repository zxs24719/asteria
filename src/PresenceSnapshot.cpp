#include "PresenceSnapshot.h"

#include <algorithm>
#include <QStringList>

namespace Asteria {

QVariantMap buildPresenceSnapshot(QVariantList resources)
{
    std::sort(resources.begin(), resources.end(), [](const QVariant &left, const QVariant &right) {
        const QVariantMap a = left.toMap();
        const QVariantMap b = right.toMap();
        const int aPriority = a.value(QStringLiteral("priority")).toInt();
        const int bPriority = b.value(QStringLiteral("priority")).toInt();
        if (aPriority != bPriority)
            return aPriority > bPriority;
        return a.value(QStringLiteral("resource")).toString()
            < b.value(QStringLiteral("resource")).toString();
    });

    QString state = QStringLiteral("offline");
    QString statusText;
    QStringList descriptions;
    if (!resources.isEmpty()) {
        const QVariantMap primary = resources.constFirst().toMap();
        state = primary.value(QStringLiteral("state")).toString();
        statusText = primary.value(QStringLiteral("statusText")).toString();
        for (const QVariant &entry : resources) {
            const QVariantMap resource = entry.toMap();
            const QString displayState = resource.value(QStringLiteral("displayState")).toString();
            const QString state = displayState.isEmpty()
                ? resource.value(QStringLiteral("state")).toString() : displayState;
            QString description = resource.value(QStringLiteral("resource")).toString()
                + QStringLiteral(": ") + state;
            const QString resourceText = resource.value(QStringLiteral("statusText")).toString();
            if (!resourceText.isEmpty())
                description += QStringLiteral(" · ") + resourceText;
            descriptions.append(description);
        }
    }

    return {
        {QStringLiteral("state"), state},
        {QStringLiteral("statusText"), statusText},
        {QStringLiteral("resourceCount"), resources.size()},
        {QStringLiteral("resourceSummary"), descriptions.join(QStringLiteral("  |  "))},
        {QStringLiteral("resources"), resources}
    };
}

} // namespace Asteria
