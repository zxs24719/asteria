#pragma once

#include <QSet>
#include <QString>

namespace Asteria {

// Limits automatic MAM traffic to one initial request per direct peer and
// connection session. Explicit manual refreshes remain available.
class ArchiveAutoFetchPolicy final
{
public:
    bool shouldFetch(const QString &peer, bool connected, bool directConversation,
                     bool mamAvailable, bool historyBusy, bool hasDateFilter) const
    {
        const QString barePeer = peer.trimmed().section(u'/', 0, 0);
        return connected && directConversation && mamAvailable && !historyBusy
            && !hasDateFilter && !barePeer.isEmpty()
            && !m_attemptedPeers.contains(barePeer);
    }

    void markAttempted(const QString &peer)
    {
        const QString barePeer = peer.trimmed().section(u'/', 0, 0);
        if (!barePeer.isEmpty())
            m_attemptedPeers.insert(barePeer);
    }

    void reset() { m_attemptedPeers.clear(); }

private:
    QSet<QString> m_attemptedPeers;
};

} // namespace Asteria
