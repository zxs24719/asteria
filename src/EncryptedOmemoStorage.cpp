#include "EncryptedOmemoStorage.h"

#include <QFileInfo>
#include <QMutexLocker>
#include <QXmppPromise.h>
#include <sodium.h>

#include <utility>

namespace {
QXmppTask<void> completedTask()
{
    QXmppPromise<void> promise;
    auto task = promise.task();
    promise.finish();
    return task;
}

QXmppTask<QXmppOmemoStorage::OmemoData> completedDataTask(
    QXmppOmemoStorage::OmemoData data)
{
    QXmppPromise<QXmppOmemoStorage::OmemoData> promise;
    auto task = promise.task();
    promise.finish(std::move(data));
    return task;
}

void wipeBytes(QByteArray *bytes)
{
    if (!bytes || bytes->isEmpty())
        return;
    bytes->detach();
    sodium_memzero(bytes->data(), static_cast<size_t>(bytes->size()));
    bytes->clear();
}
} // namespace

EncryptedOmemoStorage::EncryptedOmemoStorage(QString filePath,
                                             QString accountBareJid,
                                             QByteArray masterKey,
                                             ErrorHandler errorHandler)
    : m_file(std::move(filePath), std::move(accountBareJid)),
      m_masterKey(std::move(masterKey)),
      m_errorHandler(std::move(errorHandler))
{
}

EncryptedOmemoStorage::~EncryptedOmemoStorage()
{
    QMutexLocker lock(&m_mutex);
    wipeBytes(&m_masterKey);
    wipeData(&m_data);
}

bool EncryptedOmemoStorage::open(QString *error)
{
    if (error)
        error->clear();

    QMutexLocker lock(&m_mutex);
    m_open = false;
    wipeData(&m_data);

    if (m_masterKey.size() != OmemoDataFile::KeySize) {
        m_lastError = QStringLiteral("The OMEMO master key must contain exactly 32 bytes");
        if (error)
            *error = m_lastError;
        return false;
    }

    OmemoData loaded;
    if (QFileInfo::exists(m_file.filePath())) {
        if (!m_file.load(&loaded, m_masterKey, &m_lastError)) {
            if (error)
                *error = m_lastError;
            wipeData(&loaded);
            return false;
        }
    }

    m_data = std::move(loaded);
    m_lastError.clear();
    m_open = true;
    return true;
}

bool EncryptedOmemoStorage::isOpen() const
{
    QMutexLocker lock(&m_mutex);
    return m_open;
}

QString EncryptedOmemoStorage::lastError() const
{
    QMutexLocker lock(&m_mutex);
    return m_lastError;
}

QXmppTask<QXmppOmemoStorage::OmemoData> EncryptedOmemoStorage::allData()
{
    QMutexLocker lock(&m_mutex);
    if (!m_open) {
        m_lastError = QStringLiteral("The encrypted OMEMO storage is not open");
        return completedDataTask({});
    }
    m_lastError.clear();
    return completedDataTask(m_data);
}

QXmppTask<void> EncryptedOmemoStorage::setOwnDevice(
    const std::optional<OwnDevice> &device)
{
    return mutate([&device](OmemoData &data) {
        data.ownDevice = device;
    });
}

QXmppTask<void> EncryptedOmemoStorage::addSignedPreKeyPair(
    uint32_t keyId, const SignedPreKeyPair &keyPair)
{
    return mutate([keyId, &keyPair](OmemoData &data) {
        data.signedPreKeyPairs.insert(keyId, keyPair);
    });
}

QXmppTask<void> EncryptedOmemoStorage::removeSignedPreKeyPair(uint32_t keyId)
{
    return mutate([keyId](OmemoData &data) {
        data.signedPreKeyPairs.remove(keyId);
    });
}

QXmppTask<void> EncryptedOmemoStorage::addPreKeyPairs(
    const QHash<uint32_t, QByteArray> &keyPairs)
{
    return mutate([&keyPairs](OmemoData &data) {
        for (auto it = keyPairs.cbegin(); it != keyPairs.cend(); ++it)
            data.preKeyPairs.insert(it.key(), it.value());
    });
}

QXmppTask<void> EncryptedOmemoStorage::removePreKeyPair(uint32_t keyId)
{
    return mutate([keyId](OmemoData &data) {
        data.preKeyPairs.remove(keyId);
    });
}

QXmppTask<void> EncryptedOmemoStorage::addDevice(
    const QString &jid, uint32_t deviceId, const Device &device)
{
    return mutate([&jid, deviceId, &device](OmemoData &data) {
        data.devices[jid].insert(deviceId, device);
    });
}

QXmppTask<void> EncryptedOmemoStorage::removeDevice(
    const QString &jid, uint32_t deviceId)
{
    return mutate([&jid, deviceId](OmemoData &data) {
        auto owner = data.devices.find(jid);
        if (owner == data.devices.end())
            return;
        owner->remove(deviceId);
        if (owner->isEmpty())
            data.devices.erase(owner);
    });
}

QXmppTask<void> EncryptedOmemoStorage::removeDevices(const QString &jid)
{
    return mutate([&jid](OmemoData &data) {
        data.devices.remove(jid);
    });
}

QXmppTask<void> EncryptedOmemoStorage::resetAll()
{
    QString error;
    {
        QMutexLocker lock(&m_mutex);
        if (!m_open) {
            m_lastError = QStringLiteral("The encrypted OMEMO storage is not open");
            error = m_lastError;
        } else if (!m_file.remove(&error)) {
            m_lastError = error;
        } else {
            wipeData(&m_data);
            m_data = {};
            m_lastError.clear();
        }
    }
    if (!error.isEmpty())
        reportError(error);
    return completedTask();
}

template<typename Mutation>
QXmppTask<void> EncryptedOmemoStorage::mutate(Mutation &&mutation)
{
    QString error;
    {
        QMutexLocker lock(&m_mutex);
        if (!m_open) {
            error = QStringLiteral("The encrypted OMEMO storage is not open");
        } else {
            OmemoData candidate = m_data;
            std::forward<Mutation>(mutation)(candidate);
            if (!m_file.save(candidate, m_masterKey, &error)) {
                wipeData(&candidate);
            } else {
                wipeData(&m_data);
                m_data = std::move(candidate);
            }
        }
        m_lastError = error;
    }
    if (!error.isEmpty())
        reportError(error);
    return completedTask();
}

void EncryptedOmemoStorage::reportError(const QString &message)
{
    if (m_errorHandler)
        m_errorHandler(message);
}

void EncryptedOmemoStorage::wipeData(OmemoData *data)
{
    if (!data)
        return;
    if (data->ownDevice) {
        wipeBytes(&data->ownDevice->privateIdentityKey);
        wipeBytes(&data->ownDevice->publicIdentityKey);
    }
    for (auto it = data->signedPreKeyPairs.begin();
         it != data->signedPreKeyPairs.end(); ++it)
        wipeBytes(&it.value().data);
    for (auto it = data->preKeyPairs.begin(); it != data->preKeyPairs.end(); ++it)
        wipeBytes(&it.value());
    for (auto owner = data->devices.begin(); owner != data->devices.end(); ++owner) {
        for (auto device = owner->begin(); device != owner->end(); ++device) {
            wipeBytes(&device.value().keyId);
            wipeBytes(&device.value().session);
        }
    }
    *data = {};
}
