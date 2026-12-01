#pragma once

#include <QLockFile>
#include <QString>

// Serialises short-lived access to one credential-vault file across processes.
// The lock is released automatically when this object leaves scope.
class CredentialVaultFileLock final
{
public:
    explicit CredentialVaultFileLock(const QString &vaultFilePath,
                                     int timeoutMs = 5000)
        : m_lock(vaultFilePath + QStringLiteral(".lock"))
    {
        m_lock.setStaleLockTime(30000);
        m_acquired = m_lock.tryLock(timeoutMs < 0 ? 0 : timeoutMs);
    }

    bool isLocked() const noexcept { return m_acquired; }
    QLockFile::LockError error() const noexcept { return m_lock.error(); }

    QString errorString() const
    {
        switch (m_lock.error()) {
        case QLockFile::NoError:
            return {};
        case QLockFile::LockFailedError:
            return QStringLiteral("The credential vault is busy in another Asteria process");
        case QLockFile::PermissionError:
            return QStringLiteral("The credential vault lock file cannot be created because of permissions");
        case QLockFile::UnknownError:
            return QStringLiteral("The credential vault lock file could not be created");
        }
        return QStringLiteral("The credential vault lock file could not be created");
    }

private:
    QLockFile m_lock;
    bool m_acquired = false;
};
