#pragma once

#include <QHash>
#include <QString>

namespace Asteria {

class OmemoDeviceReadiness final
{
public:
    enum class Phase {
        Unknown,
        Preparing,
        Ready,
        Failed,
    };

    quint64 beginPreparation(const QString &peer)
    {
        if (peer.trimmed().isEmpty() || phase(peer) != Phase::Unknown)
            return 0;

        ++m_nextToken;
        if (m_nextToken == 0)
            ++m_nextToken;

        m_entries.insert(peer, Entry{Phase::Preparing, m_nextToken, {}});
        return m_nextToken;
    }

    bool completePreparation(const QString &peer, quint64 token)
    {
        auto it = m_entries.find(peer);
        if (it == m_entries.end() || it->phase != Phase::Preparing || it->token != token)
            return false;

        it->phase = Phase::Ready;
        it->error.clear();
        return true;
    }

    bool failPreparation(const QString &peer, quint64 token, const QString &error)
    {
        auto it = m_entries.find(peer);
        if (it == m_entries.end() || it->phase != Phase::Preparing || it->token != token)
            return false;

        it->phase = Phase::Failed;
        it->error = error.simplified().left(512);
        if (it->error.isEmpty())
            it->error = QStringLiteral("OMEMO device preparation failed");
        return true;
    }

    void invalidate(const QString &peer)
    {
        m_entries.remove(peer);
    }

    void reset()
    {
        m_entries.clear();
    }

    Phase phase(const QString &peer) const
    {
        const auto it = m_entries.constFind(peer);
        return it == m_entries.cend() ? Phase::Unknown : it->phase;
    }

    bool isCurrent(const QString &peer, quint64 token) const
    {
        const auto it = m_entries.constFind(peer);
        return it != m_entries.cend()
            && it->phase == Phase::Preparing
            && it->token == token;
    }

    QString error(const QString &peer) const
    {
        return m_entries.value(peer).error;
    }

private:
    struct Entry {
        Phase phase = Phase::Unknown;
        quint64 token = 0;
        QString error;
    };

    QHash<QString, Entry> m_entries;
    quint64 m_nextToken = 0;
};

} // namespace Asteria
