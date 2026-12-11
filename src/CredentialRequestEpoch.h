#pragma once

#include <QtGlobal>

namespace Asteria {

// Invalidates asynchronous credential lookups when their UI or configuration
// context changes, preventing an old result from being applied to a new one.
class CredentialRequestEpoch final
{
public:
    [[nodiscard]] quint64 begin() noexcept
    {
        advance();
        return m_generation;
    }

    void invalidate() noexcept
    {
        advance();
    }

    [[nodiscard]] bool isCurrent(quint64 generation) const noexcept
    {
        return generation != 0 && generation == m_generation;
    }

private:
    void advance() noexcept
    {
        ++m_generation;
        if (m_generation == 0)
            ++m_generation;
    }

    quint64 m_generation = 0;
};

} // namespace Asteria
