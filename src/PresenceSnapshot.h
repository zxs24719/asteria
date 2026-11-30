#pragma once

#include <QVariantList>
#include <QVariantMap>

namespace Asteria {

/// Builds a deterministic, resource-aware snapshot for one bare JID.
/// Each resource map must contain resource, state, statusText and priority.
QVariantMap buildPresenceSnapshot(QVariantList resources);

} // namespace Asteria
