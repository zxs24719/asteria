#include "EncryptedOmemoTrustStorage.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#include <QSet>
#include <QXmppPromise.h>
#include <sodium.h>

#include <algorithm>
#include <utility>

namespace {
constexpr char Magic[] = "ASTRATM1";
constexpr quint8 FormatVersion = 1;
constexpr qsizetype HeaderSize = 9 + crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
constexpr qsizetype MaximumFileSize = 8 * 1024 * 1024;
constexpr qsizetype MaximumStringSize = 1024;
constexpr qsizetype MaximumKeyIdSize = 4096;
constexpr quint32 MaximumProtocols = 64;
constexpr quint32 MaximumOwners = 4096;
constexpr quint32 MaximumKeysPerOwner = 4096;
constexpr quint32 MaximumTotalKeys = 32768;
constexpr quint32 MaximumPendingSenders = 4096;

void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

bool ensureSodium(QString *error)
{
    if (sodium_init() < 0) {
        setError(error, QStringLiteral("libsodium initialisation failed"));
        return false;
    }
    return true;
}

bool validBareJid(const QString &jid)
{
    const QByteArray encoded = jid.toUtf8();
    return !jid.isEmpty() && jid == jid.trimmed()
        && !jid.contains(u'/') && !jid.contains(QChar::Null)
        && !encoded.isEmpty() && encoded.size() <= MaximumStringSize
        && !jid.contains(QChar::Space);
}

bool validEncryption(const QString &encryption)
{
    const QByteArray encoded = encryption.toUtf8();
    return !encryption.isEmpty() && encryption == encryption.trimmed()
        && !encryption.contains(QChar::Null)
        && !encoded.isEmpty() && encoded.size() <= 256;
}

bool validKeyId(const QByteArray &keyId)
{
    return !keyId.isEmpty() && keyId.size() <= MaximumKeyIdSize;
}

bool validTrustLevel(QXmpp::TrustLevel level)
{
    switch (level) {
    case QXmpp::TrustLevel::Undecided:
    case QXmpp::TrustLevel::AutomaticallyDistrusted:
    case QXmpp::TrustLevel::ManuallyDistrusted:
    case QXmpp::TrustLevel::AutomaticallyTrusted:
    case QXmpp::TrustLevel::ManuallyTrusted:
    case QXmpp::TrustLevel::Authenticated:
        return true;
    }
    return false;
}

bool validTrustPolicy(QXmpp::TrustSecurityPolicy policy)
{
    return policy == QXmpp::NoSecurityPolicy || policy == QXmpp::Toakafa;
}

bool writeBytes(QDataStream &stream, const QByteArray &bytes, qsizetype limit)
{
    if (bytes.size() < 0 || bytes.size() > limit)
        return false;
    stream << static_cast<qint32>(bytes.size());
    if (!bytes.isEmpty() && stream.writeRawData(bytes.constData(),
                                                 static_cast<int>(bytes.size()))
                                != bytes.size())
        return false;
    return stream.status() == QDataStream::Ok;
}

bool readBytes(QDataStream &stream, QByteArray *bytes, qsizetype limit)
{
    qint32 size = -1;
    stream >> size;
    if (stream.status() != QDataStream::Ok || size < 0 || size > limit
        || !stream.device() || stream.device()->bytesAvailable() < size)
        return false;
    bytes->resize(size);
    return size == 0 || stream.readRawData(bytes->data(), size) == size;
}

bool writeString(QDataStream &stream, const QString &value, qsizetype limit = MaximumStringSize)
{
    const QByteArray encoded = value.toUtf8();
    return writeBytes(stream, encoded, limit);
}

bool readString(QDataStream &stream, QString *value, qsizetype limit = MaximumStringSize)
{
    QByteArray encoded;
    if (!readBytes(stream, &encoded, limit))
        return false;
    *value = QString::fromUtf8(encoded);
    return value->toUtf8() == encoded;
}

QByteArray associatedData(const QString &accountBareJid)
{
    QByteArray aad(Magic, 8);
    aad.append(static_cast<char>(FormatVersion));
    aad.append(QCryptographicHash::hash(accountBareJid.toUtf8(),
                                        QCryptographicHash::Sha256));
    return aad;
}

bool ensurePrivateDirectory(const QString &path, QString *error)
{
    QDir directory;
    if (!directory.mkpath(path)) {
        setError(error, QStringLiteral("Could not create the OMEMO trust-storage directory"));
        return false;
    }
#ifdef Q_OS_UNIX
    if (!QFile::setPermissions(path, QFileDevice::ReadOwner | QFileDevice::WriteOwner
                                        | QFileDevice::ExeOwner)) {
        setError(error, QStringLiteral("Could not restrict OMEMO trust-storage directory permissions"));
        return false;
    }
#endif
    return true;
}

bool acquireLock(QLockFile &lock, QString *error)
{
    lock.setStaleLockTime(30000);
    if (!lock.tryLock(5000)) {
        setError(error, QStringLiteral("Could not acquire the OMEMO trust-storage lock"));
        return false;
    }
    return true;
}

template<typename T>
QXmppTask<T> readyTask(T value)
{
    QXmppPromise<T> promise;
    auto task = promise.task();
    promise.finish(std::move(value));
    return task;
}

QXmppTask<void> readyVoidTask()
{
    QXmppPromise<void> promise;
    auto task = promise.task();
    promise.finish();
    return task;
}
} // namespace

EncryptedOmemoTrustStorage::EncryptedOmemoTrustStorage(
    QString filePath, QString accountBareJid, QByteArray masterKey,
    ErrorHandler errorHandler)
    : m_filePath(std::move(filePath)),
      m_accountBareJid(std::move(accountBareJid)),
      m_masterKey(std::move(masterKey)),
      m_errorHandler(std::move(errorHandler))
{
}

EncryptedOmemoTrustStorage::~EncryptedOmemoTrustStorage()
{
    QMutexLocker lock(&m_mutex);
    if (!m_masterKey.isEmpty()) {
        m_masterKey.detach();
        sodium_memzero(m_masterKey.data(), static_cast<size_t>(m_masterKey.size()));
        m_masterKey.clear();
    }
}

bool EncryptedOmemoTrustStorage::open(QString *error)
{
    if (error)
        error->clear();
    QMutexLocker lock(&m_mutex);
    m_open = false;
    m_data = {};
    if (m_masterKey.size() != crypto_aead_xchacha20poly1305_ietf_KEYBYTES
        || m_filePath.trimmed().isEmpty() || !validBareJid(m_accountBareJid)) {
        m_lastError = QStringLiteral("A 32-byte master key, file path and bare account JID are required");
        setError(error, m_lastError);
        return false;
    }
    if (!ensureSodium(&m_lastError)) {
        setError(error, m_lastError);
        return false;
    }
    if (!ensurePrivateDirectory(QFileInfo(m_filePath).absolutePath(), &m_lastError)) {
        setError(error, m_lastError);
        return false;
    }

    Data loaded;
    if (QFileInfo::exists(m_filePath) && !load(&loaded, &m_lastError)) {
        setError(error, m_lastError);
        return false;
    }
    m_data = std::move(loaded);
    m_lastError.clear();
    m_open = true;
    return true;
}

bool EncryptedOmemoTrustStorage::isOpen() const
{
    QMutexLocker lock(&m_mutex);
    return m_open;
}

QString EncryptedOmemoTrustStorage::lastError() const
{
    QMutexLocker lock(&m_mutex);
    return m_lastError;
}

bool EncryptedOmemoTrustStorage::save(const Data &data, QString *error) const
{
    QByteArray payload;
    QDataStream stream(&payload, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    stream.setByteOrder(QDataStream::BigEndian);
    stream << FormatVersion;

    if (data.keys.size() > MaximumProtocols || data.ownKeys.size() > MaximumProtocols
        || data.policies.size() > MaximumProtocols || data.postponed.size() > MaximumProtocols) {
        setError(error, QStringLiteral("The OMEMO trust store contains too many protocol namespaces"));
        return false;
    }

    stream << static_cast<quint32>(data.keys.size());
    quint32 totalKeys = 0;
    for (auto protocol = data.keys.cbegin(); protocol != data.keys.cend(); ++protocol) {
        if (!validEncryption(protocol.key()) || protocol.value().size() > MaximumOwners) {
            setError(error, QStringLiteral("The OMEMO trust store contains an invalid protocol or owner count"));
            return false;
        }
        if (!writeString(stream, protocol.key(), 256)) {
            setError(error, QStringLiteral("Could not serialise an OMEMO protocol namespace"));
            return false;
        }
        stream << static_cast<quint32>(protocol.value().size());
        for (auto owner = protocol.value().cbegin(); owner != protocol.value().cend(); ++owner) {
            if (!validBareJid(owner.key()) || owner.value().size() > MaximumKeysPerOwner) {
                setError(error, QStringLiteral("The OMEMO trust store contains an invalid owner or key count"));
                return false;
            }
            if (!writeString(stream, owner.key())) {
                setError(error, QStringLiteral("Could not serialise an OMEMO key owner"));
                return false;
            }
            stream << static_cast<quint32>(owner.value().size());
            for (auto key = owner.value().cbegin(); key != owner.value().cend(); ++key) {
                if (!validKeyId(key.key()) || !validTrustLevel(key.value())
                    || ++totalKeys > MaximumTotalKeys) {
                    setError(error, QStringLiteral("The OMEMO trust store contains an invalid key"));
                    return false;
                }
                if (!writeBytes(stream, key.key(), MaximumKeyIdSize))
                    return false;
                stream << static_cast<qint32>(key.value());
            }
        }
    }

    stream << static_cast<quint32>(data.ownKeys.size());
    for (auto it = data.ownKeys.cbegin(); it != data.ownKeys.cend(); ++it) {
        if (!validEncryption(it.key()) || !validKeyId(it.value())
            || !writeString(stream, it.key(), 256)
            || !writeBytes(stream, it.value(), MaximumKeyIdSize)) {
            setError(error, QStringLiteral("The OMEMO trust store contains an invalid own key"));
            return false;
        }
    }

    stream << static_cast<quint32>(data.policies.size());
    for (auto it = data.policies.cbegin(); it != data.policies.cend(); ++it) {
        if (!validEncryption(it.key()) || !validTrustPolicy(it.value())
            || !writeString(stream, it.key(), 256)) {
            setError(error, QStringLiteral("The OMEMO trust store contains an invalid security policy"));
            return false;
        }
        stream << static_cast<qint32>(it.value());
    }

    stream << static_cast<quint32>(data.postponed.size());
    for (auto protocol = data.postponed.cbegin(); protocol != data.postponed.cend(); ++protocol) {
        if (!validEncryption(protocol.key()) || protocol.value().size() > MaximumPendingSenders
            || !writeString(stream, protocol.key(), 256)) {
            setError(error, QStringLiteral("The postponed trust store contains an invalid protocol or sender count"));
            return false;
        }
        stream << static_cast<quint32>(protocol.value().size());
        for (auto sender = protocol.value().cbegin(); sender != protocol.value().cend(); ++sender) {
            if (!validKeyId(sender.key()) || sender.value().size() > MaximumOwners
                || !writeBytes(stream, sender.key(), MaximumKeyIdSize)) {
                setError(error, QStringLiteral("The postponed trust store contains an invalid sender or owner count"));
                return false;
            }
            stream << static_cast<quint32>(sender.value().size());
            for (auto owner = sender.value().cbegin(); owner != sender.value().cend(); ++owner) {
                if (!validBareJid(owner.key()) || !writeString(stream, owner.key())) {
                    setError(error, QStringLiteral("The postponed trust store contains an invalid owner"));
                    return false;
                }
                QSet<QByteArray> uniqueKeys;
                for (const QByteArray &key : owner.value().trustedKeys) {
                    if (!validKeyId(key) || uniqueKeys.contains(key)) {
                        setError(error, QStringLiteral("The postponed trust store contains duplicate or invalid trusted keys"));
                        return false;
                    }
                    uniqueKeys.insert(key);
                }
                for (const QByteArray &key : owner.value().distrustedKeys) {
                    if (!validKeyId(key) || uniqueKeys.contains(key)) {
                        setError(error, QStringLiteral("The postponed trust store contains duplicate or conflicting key decisions"));
                        return false;
                    }
                    uniqueKeys.insert(key);
                }
                if (owner.value().trustedKeys.size() + owner.value().distrustedKeys.size()
                    > MaximumKeysPerOwner) {
                    setError(error, QStringLiteral("The postponed trust store contains too many keys for one owner"));
                    return false;
                }
                stream << static_cast<quint32>(owner.value().trustedKeys.size());
                for (const auto &key : owner.value().trustedKeys)
                    writeBytes(stream, key, MaximumKeyIdSize);
                stream << static_cast<quint32>(owner.value().distrustedKeys.size());
                for (const auto &key : owner.value().distrustedKeys)
                    writeBytes(stream, key, MaximumKeyIdSize);
            }
        }
    }

    if (stream.status() != QDataStream::Ok || payload.size() > MaximumFileSize) {
        setError(error, QStringLiteral("The serialised OMEMO trust store exceeds its format limits"));
        return false;
    }

    QByteArray nonce(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES, Qt::Uninitialized);
    randombytes_buf(nonce.data(), static_cast<size_t>(nonce.size()));
    QByteArray header(Magic, 8);
    header.append(static_cast<char>(FormatVersion));
    header.append(nonce);
    const QByteArray aad = associatedData(m_accountBareJid);

    QByteArray ciphertext(payload.size() + crypto_aead_xchacha20poly1305_ietf_ABYTES,
                          Qt::Uninitialized);
    unsigned long long ciphertextSize = 0;
    if (crypto_aead_xchacha20poly1305_ietf_encrypt(
            reinterpret_cast<unsigned char *>(ciphertext.data()), &ciphertextSize,
            reinterpret_cast<const unsigned char *>(payload.constData()),
            static_cast<unsigned long long>(payload.size()),
            reinterpret_cast<const unsigned char *>(aad.constData()),
            static_cast<unsigned long long>(aad.size()), nullptr,
            reinterpret_cast<const unsigned char *>(nonce.constData()),
            reinterpret_cast<const unsigned char *>(m_masterKey.constData())) != 0) {
        sodium_memzero(payload.data(), static_cast<size_t>(payload.size()));
        setError(error, QStringLiteral("Could not encrypt the OMEMO trust store"));
        return false;
    }
    ciphertext.resize(static_cast<qsizetype>(ciphertextSize));
    sodium_memzero(payload.data(), static_cast<size_t>(payload.size()));

    if (header.size() + ciphertext.size() > MaximumFileSize) {
        sodium_memzero(ciphertext.data(), static_cast<size_t>(ciphertext.size()));
        setError(error, QStringLiteral("The encrypted OMEMO trust store exceeds its file-size limit"));
        return false;
    }

    QLockFile lock(m_filePath + QStringLiteral(".lock"));
    if (!acquireLock(lock, error)) {
        sodium_memzero(ciphertext.data(), static_cast<size_t>(ciphertext.size()));
        return false;
    }
    QSaveFile output(m_filePath);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly)) {
        sodium_memzero(ciphertext.data(), static_cast<size_t>(ciphertext.size()));
        setError(error, QStringLiteral("Could not open the encrypted OMEMO trust store: %1")
                            .arg(output.errorString()));
        return false;
    }
#ifdef Q_OS_UNIX
    if (!output.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        sodium_memzero(ciphertext.data(), static_cast<size_t>(ciphertext.size()));
        output.cancelWriting();
        setError(error, QStringLiteral("Could not restrict OMEMO trust-store file permissions"));
        return false;
    }
#endif
    if (output.write(header) != header.size()
        || output.write(ciphertext) != ciphertext.size()) {
        sodium_memzero(ciphertext.data(), static_cast<size_t>(ciphertext.size()));
        output.cancelWriting();
        setError(error, QStringLiteral("Could not write the complete OMEMO trust store"));
        return false;
    }
    sodium_memzero(ciphertext.data(), static_cast<size_t>(ciphertext.size()));
    if (!output.commit()) {
        setError(error, QStringLiteral("Could not commit the OMEMO trust store atomically: %1")
                            .arg(output.errorString()));
        return false;
    }
    return true;
}

bool EncryptedOmemoTrustStorage::load(Data *data, QString *error) const
{
    if (!data) {
        setError(error, QStringLiteral("An OMEMO trust-store output is required"));
        return false;
    }
    *data = {};
    QLockFile lock(m_filePath + QStringLiteral(".lock"));
    if (!acquireLock(lock, error))
        return false;

    QFile input(m_filePath);
    if (!input.open(QIODevice::ReadOnly)) {
        setError(error, QStringLiteral("Could not open the OMEMO trust store: %1").arg(input.errorString()));
        return false;
    }
    if (input.size() < HeaderSize + crypto_aead_xchacha20poly1305_ietf_ABYTES
        || input.size() > MaximumFileSize) {
        setError(error, QStringLiteral("The OMEMO trust store has an invalid size"));
        return false;
    }
    QByteArray file = input.readAll();
    if (input.error() != QFileDevice::NoError || file.size() != input.size()
        || file.left(8) != QByteArray(Magic, 8)
        || static_cast<quint8>(file.at(8)) != FormatVersion) {
        setError(error, QStringLiteral("The OMEMO trust-store header or contents are invalid"));
        return false;
    }

    const QByteArray nonce = file.mid(9, crypto_aead_xchacha20poly1305_ietf_NPUBBYTES);
    const QByteArray ciphertext = file.mid(HeaderSize);
    QByteArray payload(ciphertext.size() - crypto_aead_xchacha20poly1305_ietf_ABYTES,
                       Qt::Uninitialized);
    unsigned long long payloadSize = 0;
    const QByteArray aad = associatedData(m_accountBareJid);
    const int decryptResult = crypto_aead_xchacha20poly1305_ietf_decrypt(
        reinterpret_cast<unsigned char *>(payload.data()), &payloadSize, nullptr,
        reinterpret_cast<const unsigned char *>(ciphertext.constData()),
        static_cast<unsigned long long>(ciphertext.size()),
        reinterpret_cast<const unsigned char *>(aad.constData()),
        static_cast<unsigned long long>(aad.size()),
        reinterpret_cast<const unsigned char *>(nonce.constData()),
        reinterpret_cast<const unsigned char *>(m_masterKey.constData()));
    sodium_memzero(file.data(), static_cast<size_t>(file.size()));
    if (decryptResult != 0) {
        sodium_memzero(payload.data(), static_cast<size_t>(payload.size()));
        setError(error, QStringLiteral("OMEMO trust-store authentication failed: wrong key, account or damaged file"));
        return false;
    }
    payload.resize(static_cast<qsizetype>(payloadSize));

    QDataStream stream(payload);
    stream.setVersion(QDataStream::Qt_6_0);
    stream.setByteOrder(QDataStream::BigEndian);
    quint8 version = 0;
    stream >> version;
    if (version != FormatVersion) {
        sodium_memzero(payload.data(), static_cast<size_t>(payload.size()));
        setError(error, QStringLiteral("The OMEMO trust-store payload version is unsupported"));
        return false;
    }

    Data decoded;
    quint32 protocolCount = 0;
    stream >> protocolCount;
    if (protocolCount > MaximumProtocols)
        stream.setStatus(QDataStream::ReadCorruptData);
    quint32 totalKeys = 0;
    for (quint32 p = 0; p < protocolCount && stream.status() == QDataStream::Ok; ++p) {
        QString encryption;
        quint32 ownerCount = 0;
        if (!readString(stream, &encryption, 256) || !validEncryption(encryption)) {
            stream.setStatus(QDataStream::ReadCorruptData);
            break;
        }
        stream >> ownerCount;
        if (ownerCount > MaximumOwners || decoded.keys.contains(encryption)) {
            stream.setStatus(QDataStream::ReadCorruptData);
            break;
        }
        auto &owners = decoded.keys[encryption];
        for (quint32 o = 0; o < ownerCount && stream.status() == QDataStream::Ok; ++o) {
            QString jid;
            quint32 keyCount = 0;
            if (!readString(stream, &jid) || !validBareJid(jid) || owners.contains(jid)) {
                stream.setStatus(QDataStream::ReadCorruptData);
                break;
            }
            stream >> keyCount;
            if (keyCount > MaximumKeysPerOwner) {
                stream.setStatus(QDataStream::ReadCorruptData);
                break;
            }
            auto &keysForOwner = owners[jid];
            for (quint32 k = 0; k < keyCount && stream.status() == QDataStream::Ok; ++k) {
                QByteArray keyId;
                qint32 trustValue = 0;
                if (!readBytes(stream, &keyId, MaximumKeyIdSize)) {
                    stream.setStatus(QDataStream::ReadCorruptData);
                    break;
                }
                stream >> trustValue;
                const auto level = static_cast<QXmpp::TrustLevel>(trustValue);
                if (!validKeyId(keyId) || !validTrustLevel(level)
                    || keysForOwner.contains(keyId) || ++totalKeys > MaximumTotalKeys) {
                    stream.setStatus(QDataStream::ReadCorruptData);
                    break;
                }
                keysForOwner.insert(keyId, level);
            }
        }
    }

    quint32 ownCount = 0;
    stream >> ownCount;
    if (ownCount > MaximumProtocols)
        stream.setStatus(QDataStream::ReadCorruptData);
    for (quint32 i = 0; i < ownCount && stream.status() == QDataStream::Ok; ++i) {
        QString encryption;
        QByteArray keyId;
        if (!readString(stream, &encryption, 256) || !validEncryption(encryption)
            || !readBytes(stream, &keyId, MaximumKeyIdSize)
            || !validKeyId(keyId) || decoded.ownKeys.contains(encryption)) {
            stream.setStatus(QDataStream::ReadCorruptData);
            break;
        }
        decoded.ownKeys.insert(encryption, keyId);
    }

    quint32 policyCount = 0;
    stream >> policyCount;
    if (policyCount > MaximumProtocols)
        stream.setStatus(QDataStream::ReadCorruptData);
    for (quint32 i = 0; i < policyCount && stream.status() == QDataStream::Ok; ++i) {
        QString encryption;
        qint32 policyValue = 0;
        if (!readString(stream, &encryption, 256) || !validEncryption(encryption)) {
            stream.setStatus(QDataStream::ReadCorruptData);
            break;
        }
        stream >> policyValue;
        const auto policy = static_cast<QXmpp::TrustSecurityPolicy>(policyValue);
        if (!validTrustPolicy(policy) || decoded.policies.contains(encryption)) {
            stream.setStatus(QDataStream::ReadCorruptData);
            break;
        }
        decoded.policies.insert(encryption, policy);
    }

    quint32 postponedProtocolCount = 0;
    stream >> postponedProtocolCount;
    if (postponedProtocolCount > MaximumProtocols)
        stream.setStatus(QDataStream::ReadCorruptData);
    for (quint32 p = 0; p < postponedProtocolCount && stream.status() == QDataStream::Ok; ++p) {
        QString encryption;
        quint32 senderCount = 0;
        if (!readString(stream, &encryption, 256) || !validEncryption(encryption)) {
            stream.setStatus(QDataStream::ReadCorruptData);
            break;
        }
        stream >> senderCount;
        if (senderCount > MaximumPendingSenders || decoded.postponed.contains(encryption)) {
            stream.setStatus(QDataStream::ReadCorruptData);
            break;
        }
        auto &senders = decoded.postponed[encryption];
        for (quint32 s = 0; s < senderCount && stream.status() == QDataStream::Ok; ++s) {
            QByteArray senderKeyId;
            quint32 ownerCount = 0;
            if (!readBytes(stream, &senderKeyId, MaximumKeyIdSize)
                || !validKeyId(senderKeyId) || senders.contains(senderKeyId)) {
                stream.setStatus(QDataStream::ReadCorruptData);
                break;
            }
            stream >> ownerCount;
            if (ownerCount > MaximumOwners) {
                stream.setStatus(QDataStream::ReadCorruptData);
                break;
            }
            auto &owners = senders[senderKeyId];
            for (quint32 o = 0; o < ownerCount && stream.status() == QDataStream::Ok; ++o) {
                QString jid;
                quint32 trustedCount = 0;
                if (!readString(stream, &jid) || !validBareJid(jid) || owners.contains(jid)) {
                    stream.setStatus(QDataStream::ReadCorruptData);
                    break;
                }
                PendingOwner pending;
                stream >> trustedCount;
                if (trustedCount > MaximumKeysPerOwner) {
                    stream.setStatus(QDataStream::ReadCorruptData);
                    break;
                }
                QSet<QByteArray> unique;
                for (quint32 k = 0; k < trustedCount && stream.status() == QDataStream::Ok; ++k) {
                    QByteArray keyId;
                    if (!readBytes(stream, &keyId, MaximumKeyIdSize)
                        || !validKeyId(keyId) || unique.contains(keyId)) {
                        stream.setStatus(QDataStream::ReadCorruptData);
                        break;
                    }
                    unique.insert(keyId);
                    pending.trustedKeys.append(keyId);
                }
                quint32 distrustedCount = 0;
                stream >> distrustedCount;
                if (distrustedCount > MaximumKeysPerOwner - trustedCount) {
                    stream.setStatus(QDataStream::ReadCorruptData);
                    break;
                }
                for (quint32 k = 0; k < distrustedCount && stream.status() == QDataStream::Ok; ++k) {
                    QByteArray keyId;
                    if (!readBytes(stream, &keyId, MaximumKeyIdSize)
                        || !validKeyId(keyId) || unique.contains(keyId)) {
                        stream.setStatus(QDataStream::ReadCorruptData);
                        break;
                    }
                    unique.insert(keyId);
                    pending.distrustedKeys.append(keyId);
                }
                owners.insert(jid, std::move(pending));
            }
        }
    }

    const bool decodedSuccessfully = stream.status() == QDataStream::Ok && stream.atEnd();
    sodium_memzero(payload.data(), static_cast<size_t>(payload.size()));
    if (!decodedSuccessfully) {
        setError(error, QStringLiteral("The encrypted OMEMO trust store contains malformed or trailing data"));
        return false;
    }
    *data = std::move(decoded);
    return true;
}

void EncryptedOmemoTrustStorage::reportError(const QString &message)
{
    if (m_errorHandler)
        m_errorHandler(message);
}

QXmppTask<void> EncryptedOmemoTrustStorage::mutate(
    const std::function<void(Data &)> &mutation)
{
    QString error;
    {
        QMutexLocker lock(&m_mutex);
        if (!m_open) {
            error = QStringLiteral("The encrypted OMEMO trust store is not open");
        } else {
            Data candidate = m_data;
            mutation(candidate);
            if (save(candidate, &error))
                m_data = std::move(candidate);
        }
        m_lastError = error;
    }
    if (!error.isEmpty())
        reportError(error);
    return readyVoidTask();
}

QXmppTask<void> EncryptedOmemoTrustStorage::addKeys(
    const QString &encryption, const QString &keyOwnerJid,
    const QList<QByteArray> &keyIds, QXmpp::TrustLevel level)
{
    if (!validEncryption(encryption) || !validBareJid(keyOwnerJid)
        || !validTrustLevel(level)
        || std::any_of(keyIds.cbegin(), keyIds.cend(),
                       [](const QByteArray &id) { return !validKeyId(id); })) {
        reportError(QStringLiteral("Rejected invalid OMEMO trust-key input"));
        return readyVoidTask();
    }
    return mutate([=](Data &data) {
        auto &ownerKeys = data.keys[encryption][keyOwnerJid];
        for (const auto &keyId : keyIds)
            ownerKeys.insert(keyId, level);
    });
}

QXmppTask<bool> EncryptedOmemoTrustStorage::hasKey(
    const QString &encryption, const QString &keyOwnerJid, QXmpp::TrustLevels levels)
{
    QString error;
    bool found = false;
    {
        QMutexLocker lock(&m_mutex);
        if (!m_open) {
            error = m_lastError = QStringLiteral("The encrypted OMEMO trust store is not open");
        } else {
            const auto owner = m_data.keys.value(encryption).value(keyOwnerJid);
            for (auto it = owner.cbegin(); it != owner.cend(); ++it) {
                if (levels.testFlag(it.value())) {
                    found = true;
                    break;
                }
            }
        }
    }
    if (!error.isEmpty())
        reportError(error);
    return readyTask(found);
}

QXmppTask<QHash<QXmpp::TrustLevel, QMultiHash<QString, QByteArray>>>
EncryptedOmemoTrustStorage::keys(const QString &encryption, QXmpp::TrustLevels levels)
{
    QHash<QXmpp::TrustLevel, QMultiHash<QString, QByteArray>> result;
    QString error;
    {
        QMutexLocker lock(&m_mutex);
        if (!m_open) {
            error = m_lastError = QStringLiteral("The encrypted OMEMO trust store is not open");
        } else {
            const auto owners = m_data.keys.value(encryption);
            for (auto owner = owners.cbegin(); owner != owners.cend(); ++owner) {
                for (auto key = owner.value().cbegin(); key != owner.value().cend(); ++key) {
                    if (levels == QXmpp::TrustLevels{} || levels.testFlag(key.value()))
                        result[key.value()].insert(owner.key(), key.key());
                }
            }
        }
    }
    if (!error.isEmpty())
        reportError(error);
    return readyTask(std::move(result));
}

QXmppTask<QHash<QString, QHash<QByteArray, QXmpp::TrustLevel>>>
EncryptedOmemoTrustStorage::keys(const QString &encryption,
                                 const QList<QString> &keyOwnerJids,
                                 QXmpp::TrustLevels levels)
{
    QHash<QString, QHash<QByteArray, QXmpp::TrustLevel>> result;
    QString error;
    {
        QMutexLocker lock(&m_mutex);
        if (!m_open) {
            error = m_lastError = QStringLiteral("The encrypted OMEMO trust store is not open");
        } else {
            const auto owners = m_data.keys.value(encryption);
            for (const QString &jid : keyOwnerJids) {
                const auto owner = owners.value(jid);
                for (auto key = owner.cbegin(); key != owner.cend(); ++key) {
                    if (levels == QXmpp::TrustLevels{} || levels.testFlag(key.value()))
                        result[jid].insert(key.key(), key.value());
                }
            }
        }
    }
    if (!error.isEmpty())
        reportError(error);
    return readyTask(std::move(result));
}

QXmppTask<QByteArray> EncryptedOmemoTrustStorage::ownKey(const QString &encryption)
{
    QString error;
    QByteArray key;
    {
        QMutexLocker lock(&m_mutex);
        if (!m_open)
            error = m_lastError = QStringLiteral("The encrypted OMEMO trust store is not open");
        else
            key = m_data.ownKeys.value(encryption);
    }
    if (!error.isEmpty())
        reportError(error);
    return readyTask(std::move(key));
}

QXmppTask<void> EncryptedOmemoTrustStorage::removeKeys(const QString &encryption)
{
    return mutate([=](Data &data) { data.keys.remove(encryption); });
}

QXmppTask<void> EncryptedOmemoTrustStorage::removeKeys(
    const QString &encryption, const QList<QByteArray> &keyIds)
{
    const QSet<QByteArray> removeSet(keyIds.cbegin(), keyIds.cend());
    return mutate([=](Data &data) {
        auto protocol = data.keys.find(encryption);
        if (protocol == data.keys.end())
            return;
        for (auto owner = protocol->begin(); owner != protocol->end();) {
            for (auto key = owner->begin(); key != owner->end();) {
                if (removeSet.contains(key.key()))
                    key = owner->erase(key);
                else
                    ++key;
            }
            if (owner->isEmpty())
                owner = protocol->erase(owner);
            else
                ++owner;
        }
        if (protocol->isEmpty())
            data.keys.erase(protocol);
    });
}

QXmppTask<void> EncryptedOmemoTrustStorage::removeKeys(
    const QString &encryption, const QString &keyOwnerJid)
{
    return mutate([=](Data &data) {
        auto protocol = data.keys.find(encryption);
        if (protocol == data.keys.end())
            return;
        protocol->remove(keyOwnerJid);
        if (protocol->isEmpty())
            data.keys.erase(protocol);
    });
}

QXmppTask<void> EncryptedOmemoTrustStorage::resetAll(const QString &encryption)
{
    return mutate([=](Data &data) {
        data.keys.remove(encryption);
        data.ownKeys.remove(encryption);
        data.policies.remove(encryption);
        data.postponed.remove(encryption);
    });
}

QXmppTask<void> EncryptedOmemoTrustStorage::resetOwnKey(const QString &encryption)
{
    return mutate([=](Data &data) { data.ownKeys.remove(encryption); });
}

QXmppTask<void> EncryptedOmemoTrustStorage::resetSecurityPolicy(const QString &encryption)
{
    return mutate([=](Data &data) { data.policies.remove(encryption); });
}

QXmppTask<QXmpp::TrustSecurityPolicy>
EncryptedOmemoTrustStorage::securityPolicy(const QString &encryption)
{
    QString error;
    QXmpp::TrustSecurityPolicy policy = QXmpp::NoSecurityPolicy;
    {
        QMutexLocker lock(&m_mutex);
        if (!m_open)
            error = m_lastError = QStringLiteral("The encrypted OMEMO trust store is not open");
        else
            policy = m_data.policies.value(encryption, QXmpp::NoSecurityPolicy);
    }
    if (!error.isEmpty())
        reportError(error);
    return readyTask(policy);
}

QXmppTask<void> EncryptedOmemoTrustStorage::setOwnKey(
    const QString &encryption, const QByteArray &keyId)
{
    if (!validEncryption(encryption) || !validKeyId(keyId)) {
        reportError(QStringLiteral("Rejected invalid OMEMO own-key input"));
        return readyVoidTask();
    }
    return mutate([=](Data &data) { data.ownKeys.insert(encryption, keyId); });
}

QXmppTask<void> EncryptedOmemoTrustStorage::setSecurityPolicy(
    const QString &encryption, QXmpp::TrustSecurityPolicy policy)
{
    if (!validEncryption(encryption) || !validTrustPolicy(policy)) {
        reportError(QStringLiteral("Rejected invalid OMEMO security policy"));
        return readyVoidTask();
    }
    return mutate([=](Data &data) { data.policies.insert(encryption, policy); });
}

QXmppTask<QHash<QString, QMultiHash<QString, QByteArray>>>
EncryptedOmemoTrustStorage::setTrustLevel(
    const QString &encryption, const QMultiHash<QString, QByteArray> &keyIds,
    QXmpp::TrustLevel level)
{
    QHash<QString, QMultiHash<QString, QByteArray>> result;
    if (!validEncryption(encryption) || !validTrustLevel(level)) {
        reportError(QStringLiteral("Rejected invalid OMEMO trust-level update"));
        return readyTask(std::move(result));
    }
    bool valid = true;
    for (auto it = keyIds.cbegin(); it != keyIds.cend(); ++it) {
        if (!validBareJid(it.key()) || !validKeyId(it.value())) {
            valid = false;
            break;
        }
    }
    if (!valid) {
        reportError(QStringLiteral("Rejected invalid OMEMO trust owner or key ID"));
        return readyTask(std::move(result));
    }

    QString error;
    {
        QMutexLocker lock(&m_mutex);
        if (!m_open) {
            error = QStringLiteral("The encrypted OMEMO trust store is not open");
        } else {
            Data candidate = m_data;
            auto &owners = candidate.keys[encryption];
            for (auto it = keyIds.cbegin(); it != keyIds.cend(); ++it) {
                auto &ownerKeys = owners[it.key()];
                if (!ownerKeys.contains(it.value()) || ownerKeys.value(it.value()) != level) {
                    ownerKeys.insert(it.value(), level);
                    result[encryption].insert(it.key(), it.value());
                }
            }
            if (!save(candidate, &error))
                result.clear();
            else
                m_data = std::move(candidate);
        }
        m_lastError = error;
    }
    if (!error.isEmpty()) {
        reportError(error);
        result.clear();
    }
    return readyTask(std::move(result));
}

QXmppTask<QHash<QString, QMultiHash<QString, QByteArray>>>
EncryptedOmemoTrustStorage::setTrustLevel(
    const QString &encryption, const QList<QString> &keyOwnerJids,
    QXmpp::TrustLevel oldLevel, QXmpp::TrustLevel newLevel)
{
    QHash<QString, QMultiHash<QString, QByteArray>> result;
    if (!validEncryption(encryption) || !validTrustLevel(oldLevel)
        || !validTrustLevel(newLevel)) {
        reportError(QStringLiteral("Rejected invalid OMEMO trust-level transition"));
        return readyTask(std::move(result));
    }

    QString error;
    {
        QMutexLocker lock(&m_mutex);
        if (!m_open) {
            error = QStringLiteral("The encrypted OMEMO trust store is not open");
        } else {
            Data candidate = m_data;
            auto protocol = candidate.keys.find(encryption);
            if (protocol != candidate.keys.end()) {
                for (const QString &jid : keyOwnerJids) {
                    auto owner = protocol->find(jid);
                    if (owner == protocol->end())
                        continue;
                    for (auto key = owner->begin(); key != owner->end(); ++key) {
                        if (oldLevel != newLevel && key.value() == oldLevel) {
                            key.value() = newLevel;
                            result[encryption].insert(jid, key.key());
                        }
                    }
                }
            }
            if (!save(candidate, &error))
                result.clear();
            else
                m_data = std::move(candidate);
        }
        m_lastError = error;
    }
    if (!error.isEmpty()) {
        reportError(error);
        result.clear();
    }
    return readyTask(std::move(result));
}

QXmppTask<QXmpp::TrustLevel> EncryptedOmemoTrustStorage::trustLevel(
    const QString &encryption, const QString &keyOwnerJid, const QByteArray &keyId)
{
    QString error;
    QXmpp::TrustLevel level = QXmpp::TrustLevel::Undecided;
    {
        QMutexLocker lock(&m_mutex);
        if (!m_open)
            error = m_lastError = QStringLiteral("The encrypted OMEMO trust store is not open");
        else
            level = m_data.keys.value(encryption).value(keyOwnerJid).value(
                keyId, QXmpp::TrustLevel::Undecided);
    }
    if (!error.isEmpty())
        reportError(error);
    return readyTask(level);
}

QXmppTask<void> EncryptedOmemoTrustStorage::addKeysForPostponedTrustDecisions(
    const QString &encryption, const QByteArray &senderKeyId,
    const QList<QXmppTrustMessageKeyOwner> &keyOwners)
{
    if (!validEncryption(encryption) || !validKeyId(senderKeyId)) {
        reportError(QStringLiteral("Rejected invalid postponed OMEMO trust decision"));
        return readyVoidTask();
    }
    for (const auto &owner : keyOwners) {
        const auto trustedKeys = owner.trustedKeys();
        const auto distrustedKeys = owner.distrustedKeys();
        if (!validBareJid(owner.jid())
            || std::any_of(trustedKeys.cbegin(), trustedKeys.cend(),
                           [](const QByteArray &id) { return !validKeyId(id); })
            || std::any_of(distrustedKeys.cbegin(), distrustedKeys.cend(),
                           [](const QByteArray &id) { return !validKeyId(id); })) {
            reportError(QStringLiteral("Rejected invalid postponed OMEMO owner or key ID"));
            return readyVoidTask();
        }
    }
    return mutate([=](Data &data) {
        auto &senderRecords = data.postponed[encryption][senderKeyId];
        for (const auto &owner : keyOwners) {
            QSet<QByteArray> distrusted;
            for (const auto &id : owner.distrustedKeys())
                distrusted.insert(id);
            auto &pending = senderRecords[owner.jid()];
            for (const auto &id : owner.trustedKeys()) {
                if (distrusted.contains(id)) {
                    pending.trustedKeys.removeAll(id);
                    if (!pending.distrustedKeys.contains(id))
                        pending.distrustedKeys.append(id);
                } else {
                    pending.distrustedKeys.removeAll(id);
                    if (!pending.trustedKeys.contains(id))
                        pending.trustedKeys.append(id);
                }
            }
            for (const auto &id : owner.distrustedKeys()) {
                pending.trustedKeys.removeAll(id);
                if (!pending.distrustedKeys.contains(id))
                    pending.distrustedKeys.append(id);
            }
        }
    });
}

QXmppTask<QHash<bool, QMultiHash<QString, QByteArray>>>
EncryptedOmemoTrustStorage::keysForPostponedTrustDecisions(
    const QString &encryption, const QList<QByteArray> &senderKeyIds)
{
    QHash<bool, QMultiHash<QString, QByteArray>> result;
    QMutexLocker lock(&m_mutex);
    if (!m_open) {
        m_lastError = QStringLiteral("The encrypted OMEMO trust store is not open");
        reportError(m_lastError);
        return readyTask(std::move(result));
    }
    const auto senders = m_data.postponed.value(encryption);
    const QSet<QByteArray> filter(senderKeyIds.cbegin(), senderKeyIds.cend());
    for (auto sender = senders.cbegin(); sender != senders.cend(); ++sender) {
        if (!filter.isEmpty() && !filter.contains(sender.key()))
            continue;
        for (auto owner = sender.value().cbegin(); owner != sender.value().cend(); ++owner) {
            for (const auto &id : owner.value().trustedKeys)
                result[true].insert(owner.key(), id);
            for (const auto &id : owner.value().distrustedKeys)
                result[false].insert(owner.key(), id);
        }
    }
    return readyTask(std::move(result));
}

QXmppTask<void> EncryptedOmemoTrustStorage::removeKeysForPostponedTrustDecisions(
    const QString &encryption)
{
    return mutate([=](Data &data) { data.postponed.remove(encryption); });
}

QXmppTask<void> EncryptedOmemoTrustStorage::removeKeysForPostponedTrustDecisions(
    const QString &encryption, const QList<QByteArray> &senderKeyIds)
{
    const QSet<QByteArray> removeSet(senderKeyIds.cbegin(), senderKeyIds.cend());
    return mutate([=](Data &data) {
        auto protocol = data.postponed.find(encryption);
        if (protocol == data.postponed.end())
            return;
        for (const auto &senderKeyId : removeSet)
            protocol->remove(senderKeyId);
        if (protocol->isEmpty())
            data.postponed.erase(protocol);
    });
}

QXmppTask<void> EncryptedOmemoTrustStorage::removeKeysForPostponedTrustDecisions(
    const QString &encryption, const QList<QByteArray> &keyIdsForAuthentication,
    const QList<QByteArray> &keyIdsForDistrusting)
{
    const QSet<QByteArray> authSet(keyIdsForAuthentication.cbegin(),
                                   keyIdsForAuthentication.cend());
    const QSet<QByteArray> distrustSet(keyIdsForDistrusting.cbegin(),
                                       keyIdsForDistrusting.cend());
    return mutate([=](Data &data) {
        auto protocol = data.postponed.find(encryption);
        if (protocol == data.postponed.end())
            return;
        for (auto sender = protocol->begin(); sender != protocol->end();) {
            for (auto owner = sender->begin(); owner != sender->end();) {
                for (const auto &id : authSet)
                    owner->trustedKeys.removeAll(id);
                for (const auto &id : distrustSet)
                    owner->distrustedKeys.removeAll(id);
                if (owner->trustedKeys.isEmpty() && owner->distrustedKeys.isEmpty())
                    owner = sender->erase(owner);
                else
                    ++owner;
            }
            if (sender->isEmpty())
                sender = protocol->erase(sender);
            else
                ++sender;
        }
        if (protocol->isEmpty())
            data.postponed.erase(protocol);
    });
}
