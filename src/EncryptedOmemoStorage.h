#pragma once

#include "OmemoDataFile.h"

#include <QMutex>
#include <QXmppOmemoStorage.h>

#include <functional>
#include <utility>

class EncryptedOmemoStorage final : public QXmppOmemoStorage
{
public:
    using ErrorHandler = std::function<void(const QString &)>;

    EncryptedOmemoStorage(QString filePath, QString accountBareJid,
                          QByteArray masterKey, ErrorHandler errorHandler = {});
    ~EncryptedOmemoStorage() override;

    EncryptedOmemoStorage(const EncryptedOmemoStorage &) = delete;
    EncryptedOmemoStorage &operator=(const EncryptedOmemoStorage &) = delete;

    // Loads an existing account-bound file, or opens an empty state for a new
    // account. A wrong key or damaged file prevents the storage from opening.
    bool open(QString *error = nullptr);
    bool isOpen() const;
    QString lastError() const;

    QXmppTask<OmemoData> allData() override;
    QXmppTask<void> setOwnDevice(const std::optional<OwnDevice> &device) override;
    QXmppTask<void> addSignedPreKeyPair(uint32_t keyId,
                                        const SignedPreKeyPair &keyPair) override;
    QXmppTask<void> removeSignedPreKeyPair(uint32_t keyId) override;
    QXmppTask<void> addPreKeyPairs(const QHash<uint32_t, QByteArray> &keyPairs) override;
    QXmppTask<void> removePreKeyPair(uint32_t keyId) override;
    QXmppTask<void> addDevice(const QString &jid, uint32_t deviceId,
                              const Device &device) override;
    QXmppTask<void> removeDevice(const QString &jid, uint32_t deviceId) override;
    QXmppTask<void> removeDevices(const QString &jid) override;
    QXmppTask<void> resetAll() override;

private:
    template<typename Mutation>
    QXmppTask<void> mutate(Mutation &&mutation);

    void reportError(const QString &message);
    static void wipeData(OmemoData *data);

    mutable QMutex m_mutex;
    OmemoDataFile m_file;
    QByteArray m_masterKey;
    OmemoData m_data;
    ErrorHandler m_errorHandler;
    QString m_lastError;
    bool m_open = false;
};
