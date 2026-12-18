#include "OmemoDataFile.h"

#include <QCryptographicHash>
#include <QDataStream>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QLockFile>
#include <QSaveFile>
#include <QStringList>
#include <sodium.h>
#include <algorithm>
#include <utility>

namespace {
constexpr char Magic[] = "ASTOMVLT";
constexpr quint8 Version = 1;
constexpr qsizetype HeaderSize = 9 + crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
constexpr qsizetype MaxFile = 16 * 1024 * 1024;
constexpr qsizetype MaxPayload = MaxFile - HeaderSize - crypto_aead_xchacha20poly1305_ietf_ABYTES;
constexpr quint32 MaxSignedKeys = 4096;
constexpr quint32 MaxPreKeys = 8192;
constexpr quint32 MaxOwners = 4096;
constexpr quint32 MaxDevicesPerOwner = 1024;
constexpr quint64 MaxTotalDevices = 32768;
constexpr quint32 MaxDeviceId = 0x7fffffffU;
constexpr quint32 MaxText = 1024;
constexpr quint32 MaxIdentityKey = 64 * 1024;
constexpr quint32 MaxPreKey = 64 * 1024;
constexpr quint32 MaxKeyId = 4096;
constexpr quint32 MaxSession = 1024 * 1024;

void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}
bool initSodium(QString *error)
{
    if (sodium_init() < 0) {
        setError(error, QStringLiteral("libsodium could not be initialised"));
        return false;
    }
    return true;
}
void wipe(QByteArray *value)
{
    if (value && !value->isEmpty())
        sodium_memzero(value->data(), static_cast<size_t>(value->size()));
    if (value)
        value->clear();
}
struct WipingBytes
{
    QByteArray value;
    ~WipingBytes() { wipe(&value); }
};
bool validBareJid(const QString &jid)
{
    return !jid.isEmpty() && jid == jid.trimmed()
        && !jid.contains(u'/') && !jid.contains(u' ')
        && !jid.contains(QChar::Null);
}
bool validKey(QByteArrayView key, QString *error)
{
    if (key.size() != OmemoDataFile::KeySize) {
        setError(error, QStringLiteral("The OMEMO master key must contain exactly 32 bytes"));
        return false;
    }
    return true;
}
bool writeBytes(QDataStream &s, QByteArrayView bytes, quint32 maximum, bool allowEmpty = true)
{
    if (bytes.size() < 0 || static_cast<quint64>(bytes.size()) > maximum
        || (!allowEmpty && bytes.isEmpty()))
        return false;
    s << static_cast<quint32>(bytes.size());
    return s.status() == QDataStream::Ok
        && (bytes.isEmpty() || s.writeRawData(bytes.data(), static_cast<int>(bytes.size())) == bytes.size())
        && s.status() == QDataStream::Ok;
}
bool writeString(QDataStream &s, const QString &value, quint32 maximum)
{
    if (value.contains(QChar::Null))
        return false;
    return writeBytes(s, value.toUtf8(), maximum);
}
bool readBytes(QDataStream &s, QByteArray *bytes, quint32 maximum, bool allowEmpty = true)
{
    if (!bytes)
        return false;
    quint32 size = 0;
    s >> size;
    if (s.status() != QDataStream::Ok || size > maximum || (!allowEmpty && size == 0))
        return false;
    QByteArray value(static_cast<qsizetype>(size), Qt::Uninitialized);
    if (size && s.readRawData(value.data(), static_cast<int>(size)) != static_cast<int>(size)) {
        wipe(&value);
        return false;
    }
    if (s.status() != QDataStream::Ok) {
        wipe(&value);
        return false;
    }
    *bytes = std::move(value);
    return true;
}
bool readString(QDataStream &s, QString *value, quint32 maximum)
{
    QByteArray utf8;
    if (!readBytes(s, &utf8, maximum))
        return false;
    const QString decoded = QString::fromUtf8(utf8);
    if (decoded.toUtf8() != utf8 || decoded.contains(QChar::Null))
        return false;
    *value = decoded;
    return true;
}
bool writeDate(QDataStream &s, const QDateTime &value, bool required)
{
    if (required && !value.isValid())
        return false;
    const quint8 valid = value.isValid() ? 1 : 0;
    s << valid;
    if (valid)
        s << static_cast<qint64>(value.toUTC().toMSecsSinceEpoch());
    return s.status() == QDataStream::Ok;
}
bool readDate(QDataStream &s, QDateTime *value, bool required)
{
    quint8 valid = 0;
    s >> valid;
    if (s.status() != QDataStream::Ok || valid > 1 || (required && !valid))
        return false;
    if (!valid) {
        *value = {};
        return true;
    }
    qint64 ms = 0;
    s >> ms;
    if (s.status() != QDataStream::Ok)
        return false;
    *value = QDateTime::fromMSecsSinceEpoch(ms, Qt::UTC);
    return value->isValid();
}
QByteArray associatedData(const QString &account)
{
    QByteArray aad(Magic, 8);
    aad.append(static_cast<char>(Version));
    aad.append(QCryptographicHash::hash(account.toUtf8(), QCryptographicHash::Sha256));
    return aad;
}
bool serialize(const QXmppOmemoStorage::OmemoData &data, QByteArray *out, QString *error)
{
    WipingBytes payload;
    QDataStream s(&payload.value, QIODevice::WriteOnly);
    s.setVersion(QDataStream::Qt_6_0);
    s.setByteOrder(QDataStream::BigEndian);
    s << static_cast<quint8>(data.ownDevice.has_value());
    if (data.ownDevice) {
        const auto &d = *data.ownDevice;
        if (!d.id || d.id > MaxDeviceId || !d.latestSignedPreKeyId
            || d.latestSignedPreKeyId > MaxDeviceId || !d.latestPreKeyId
            || d.latestPreKeyId > MaxDeviceId || d.privateIdentityKey.isEmpty()
            || d.publicIdentityKey.isEmpty() || !writeString(s, d.label, MaxText)
            || !writeBytes(s, d.privateIdentityKey, MaxIdentityKey, false)
            || !writeBytes(s, d.publicIdentityKey, MaxIdentityKey, false)) {
            setError(error, QStringLiteral("The OMEMO own-device record is invalid"));
            return false;
        }
        s << d.id << d.latestSignedPreKeyId << d.latestPreKeyId;
    }
    if (data.signedPreKeyPairs.size() > MaxSignedKeys || data.preKeyPairs.size() > MaxPreKeys
        || data.devices.size() > MaxOwners) {
        setError(error, QStringLiteral("The OMEMO data exceeds its record-count limits"));
        return false;
    }
    auto signedIds = data.signedPreKeyPairs.keys();
    std::sort(signedIds.begin(), signedIds.end());
    s << static_cast<quint32>(signedIds.size());
    for (const auto id : signedIds) {
        const auto &pair = data.signedPreKeyPairs.value(id);
        if (!id || id > MaxDeviceId || pair.data.isEmpty()
            || !writeDate(s, pair.creationDate, true) || !writeBytes(s, pair.data, MaxPreKey, false)) {
            setError(error, QStringLiteral("An OMEMO signed-pre-key record is invalid"));
            return false;
        }
        s << id;
    }
    auto preIds = data.preKeyPairs.keys();
    std::sort(preIds.begin(), preIds.end());
    s << static_cast<quint32>(preIds.size());
    for (const auto id : preIds) {
        const auto &pair = data.preKeyPairs.value(id);
        if (!id || id > MaxDeviceId || pair.isEmpty() || !writeBytes(s, pair, MaxPreKey, false)) {
            setError(error, QStringLiteral("An OMEMO pre-key record is invalid"));
            return false;
        }
        s << id;
    }
    QStringList owners = data.devices.keys();
    std::sort(owners.begin(), owners.end());
    s << static_cast<quint32>(owners.size());
    quint64 total = 0;
    for (const auto &owner : owners) {
        if (!validBareJid(owner)) {
            setError(error, QStringLiteral("An OMEMO device-owner JID is invalid"));
            return false;
        }
        const auto &devices = data.devices.value(owner);
        if (devices.size() > MaxDevicesPerOwner) {
            setError(error, QStringLiteral("An OMEMO device owner has too many devices"));
            return false;
        }
        total += static_cast<quint64>(devices.size());
        if (total > MaxTotalDevices || !writeString(s, owner, MaxText)) {
            setError(error, QStringLiteral("The OMEMO device list exceeds its limits"));
            return false;
        }
        auto ids = devices.keys();
        std::sort(ids.begin(), ids.end());
        s << static_cast<quint32>(ids.size());
        for (const auto id : ids) {
            const auto &d = devices.value(id);
            if (!id || id > MaxDeviceId || d.unrespondedSentStanzasCount < 0
                || d.unrespondedReceivedStanzasCount < 0 || !writeString(s, d.label, MaxText)
                || !writeBytes(s, d.keyId, MaxKeyId, false)
                || !writeBytes(s, d.session, MaxSession)
                || !writeDate(s, d.removalFromDeviceListDate, false)) {
                setError(error, QStringLiteral("An OMEMO contact-device record is invalid"));
                return false;
            }
            s << id << static_cast<qint32>(d.unrespondedSentStanzasCount)
              << static_cast<qint32>(d.unrespondedReceivedStanzasCount);
        }
    }
    if (s.status() != QDataStream::Ok || payload.value.size() > MaxPayload) {
        setError(error, QStringLiteral("The serialised OMEMO data exceeds its size limit"));
        return false;
    }
    *out = std::move(payload.value);
    return true;
}
bool deserialize(const QByteArray &payload, QXmppOmemoStorage::OmemoData *out, QString *error)
{
    if (!out || payload.isEmpty() || payload.size() > MaxPayload) {
        setError(error, QStringLiteral("The encrypted OMEMO payload has an invalid size"));
        return false;
    }
    QDataStream s(payload);
    s.setVersion(QDataStream::Qt_6_0);
    s.setByteOrder(QDataStream::BigEndian);
    QXmppOmemoStorage::OmemoData data;
    quint8 hasOwn = 0;
    s >> hasOwn;
    if (s.status() != QDataStream::Ok || hasOwn > 1) {
        setError(error, QStringLiteral("The OMEMO own-device flag is invalid"));
        return false;
    }
    if (hasOwn) {
        QXmppOmemoStorage::OwnDevice d;
        if (!readString(s, &d.label, MaxText) || !readBytes(s, &d.privateIdentityKey, MaxIdentityKey, false)
            || !readBytes(s, &d.publicIdentityKey, MaxIdentityKey, false)) {
            setError(error, QStringLiteral("The OMEMO own-device record is truncated or invalid"));
            return false;
        }
        s >> d.id >> d.latestSignedPreKeyId >> d.latestPreKeyId;
        if (s.status() != QDataStream::Ok || !d.id || d.id > MaxDeviceId
            || !d.latestSignedPreKeyId || d.latestSignedPreKeyId > MaxDeviceId
            || !d.latestPreKeyId || d.latestPreKeyId > MaxDeviceId) {
            setError(error, QStringLiteral("The OMEMO own-device identifiers are invalid"));
            return false;
        }
        data.ownDevice = std::move(d);
    }
    quint32 count = 0;
    s >> count;
    if (s.status() != QDataStream::Ok || count > MaxSignedKeys) {
        setError(error, QStringLiteral("The OMEMO signed-pre-key count is invalid"));
        return false;
    }
    data.signedPreKeyPairs.reserve(static_cast<qsizetype>(count));
    for (quint32 i = 0; i < count; ++i) {
        QXmppOmemoStorage::SignedPreKeyPair pair;
        uint32_t id = 0;
        if (!readDate(s, &pair.creationDate, true) || !readBytes(s, &pair.data, MaxPreKey, false)) {
            setError(error, QStringLiteral("An OMEMO signed-pre-key record is invalid"));
            return false;
        }
        s >> id;
        if (s.status() != QDataStream::Ok || !id || id > MaxDeviceId || data.signedPreKeyPairs.contains(id)) {
            setError(error, QStringLiteral("An OMEMO signed-pre-key identifier is invalid or duplicated"));
            return false;
        }
        data.signedPreKeyPairs.insert(id, std::move(pair));
    }
    s >> count;
    if (s.status() != QDataStream::Ok || count > MaxPreKeys) {
        setError(error, QStringLiteral("The OMEMO pre-key count is invalid"));
        return false;
    }
    data.preKeyPairs.reserve(static_cast<qsizetype>(count));
    for (quint32 i = 0; i < count; ++i) {
        QByteArray pair;
        uint32_t id = 0;
        if (!readBytes(s, &pair, MaxPreKey, false)) {
            setError(error, QStringLiteral("An OMEMO pre-key record is invalid"));
            return false;
        }
        s >> id;
        if (s.status() != QDataStream::Ok || !id || id > MaxDeviceId || data.preKeyPairs.contains(id)) {
            wipe(&pair);
            setError(error, QStringLiteral("An OMEMO pre-key identifier is invalid or duplicated"));
            return false;
        }
        data.preKeyPairs.insert(id, std::move(pair));
    }
    s >> count;
    if (s.status() != QDataStream::Ok || count > MaxOwners) {
        setError(error, QStringLiteral("The OMEMO device-owner count is invalid"));
        return false;
    }
    data.devices.reserve(static_cast<qsizetype>(count));
    quint64 total = 0;
    for (quint32 i = 0; i < count; ++i) {
        QString owner;
        if (!readString(s, &owner, MaxText) || !validBareJid(owner) || data.devices.contains(owner)) {
            setError(error, QStringLiteral("An OMEMO device-owner JID is invalid or duplicated"));
            return false;
        }
        quint32 n = 0;
        s >> n;
        if (s.status() != QDataStream::Ok || n > MaxDevicesPerOwner) {
            setError(error, QStringLiteral("An OMEMO per-owner device count is invalid"));
            return false;
        }
        total += n;
        if (total > MaxTotalDevices) {
            setError(error, QStringLiteral("The OMEMO device list exceeds its total limit"));
            return false;
        }
        QHash<uint32_t, QXmppOmemoStorage::Device> devices;
        devices.reserve(static_cast<qsizetype>(n));
        for (quint32 j = 0; j < n; ++j) {
            QXmppOmemoStorage::Device d;
            uint32_t id = 0;
            qint32 sent = 0, received = 0;
            if (!readString(s, &d.label, MaxText) || !readBytes(s, &d.keyId, MaxKeyId, false)
                || !readBytes(s, &d.session, MaxSession) || !readDate(s, &d.removalFromDeviceListDate, false)) {
                setError(error, QStringLiteral("An OMEMO contact-device record is invalid"));
                return false;
            }
            s >> id >> sent >> received;
            if (s.status() != QDataStream::Ok || !id || id > MaxDeviceId
                || sent < 0 || received < 0 || devices.contains(id)) {
                setError(error, QStringLiteral("An OMEMO contact-device ID or counter is invalid"));
                return false;
            }
            d.unrespondedSentStanzasCount = sent;
            d.unrespondedReceivedStanzasCount = received;
            devices.insert(id, std::move(d));
        }
        data.devices.insert(owner, std::move(devices));
    }
    if (s.status() != QDataStream::Ok || !s.atEnd()) {
        setError(error, QStringLiteral("The OMEMO payload contains trailing or invalid data"));
        return false;
    }
    *out = std::move(data);
    return true;
}
bool acquireLock(QLockFile &lock, QString *error)
{
    lock.setStaleLockTime(30000);
    if (!lock.tryLock(5000)) {
        setError(error, QStringLiteral("Could not lock the OMEMO data file (lock error %1)")
                            .arg(static_cast<int>(lock.error())));
        return false;
    }
    return true;
}
bool ensurePrivateDirectory(const QString &dir, QString *error)
{
    if (!QDir().mkpath(dir)) {
        setError(error, QStringLiteral("The OMEMO data directory could not be created"));
        return false;
    }
#if defined(Q_OS_UNIX)
    constexpr auto perms = QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
    if (!QFile::setPermissions(dir, perms)) {
        setError(error, QStringLiteral("Could not restrict OMEMO data-directory permissions"));
        return false;
    }
#endif
    return true;
}
} // namespace

OmemoDataFile::OmemoDataFile(QString filePath, QString accountBareJid)
    : m_filePath(std::move(filePath)), m_accountBareJid(std::move(accountBareJid))
{
}

bool OmemoDataFile::save(const QXmppOmemoStorage::OmemoData &data,
                         QByteArrayView masterKey, QString *error) const
{
    if (error)
        error->clear();
    if (m_filePath.trimmed().isEmpty() || !validBareJid(m_accountBareJid)) {
        setError(error, QStringLiteral("A file path and bare account JID are required"));
        return false;
    }
    if (!validKey(masterKey, error) || !initSodium(error))
        return false;
    WipingBytes plain;
    if (!serialize(data, &plain.value, error))
        return false;
    if (!ensurePrivateDirectory(QFileInfo(m_filePath).absolutePath(), error))
        return false;
    QLockFile lock(m_filePath + QStringLiteral(".lock"));
    if (!acquireLock(lock, error))
        return false;

    QByteArray nonce(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES, Qt::Uninitialized);
    randombytes_buf(nonce.data(), static_cast<size_t>(nonce.size()));
    const QByteArray aad = associatedData(m_accountBareJid);
    WipingBytes cipher;
    cipher.value.resize(plain.value.size() + crypto_aead_xchacha20poly1305_ietf_ABYTES);
    unsigned long long cipherSize = 0;
    if (crypto_aead_xchacha20poly1305_ietf_encrypt(
            reinterpret_cast<unsigned char *>(cipher.value.data()), &cipherSize,
            reinterpret_cast<const unsigned char *>(plain.value.constData()),
            static_cast<unsigned long long>(plain.value.size()),
            reinterpret_cast<const unsigned char *>(aad.constData()),
            static_cast<unsigned long long>(aad.size()), nullptr,
            reinterpret_cast<const unsigned char *>(nonce.constData()),
            reinterpret_cast<const unsigned char *>(masterKey.data())) != 0) {
        setError(error, QStringLiteral("OMEMO data encryption failed"));
        return false;
    }
    cipher.value.resize(static_cast<qsizetype>(cipherSize));

    QSaveFile output(m_filePath);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly)) {
        setError(error, QStringLiteral("Could not open the OMEMO data file: %1").arg(output.errorString()));
        return false;
    }
#if defined(Q_OS_UNIX)
    if (!output.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        setError(error, QStringLiteral("Could not restrict OMEMO data-file permissions"));
        output.cancelWriting();
        return false;
    }
#endif
    QByteArray header(Magic, 8);
    header.append(static_cast<char>(Version));
    header.append(nonce);
    if (output.write(header) != header.size() || output.write(cipher.value) != cipher.value.size()) {
        setError(error, QStringLiteral("Could not write the complete OMEMO data file"));
        output.cancelWriting();
        return false;
    }
    if (!output.commit()) {
        setError(error, QStringLiteral("Could not commit the OMEMO data file atomically: %1").arg(output.errorString()));
        return false;
    }
    return true;
}

bool OmemoDataFile::load(QXmppOmemoStorage::OmemoData *data,
                         QByteArrayView masterKey, QString *error) const
{
    if (error)
        error->clear();
    if (data)
        *data = {};
    if (!data || m_filePath.trimmed().isEmpty() || !validBareJid(m_accountBareJid)) {
        setError(error, QStringLiteral("An OMEMO data output, file path and bare account JID are required"));
        return false;
    }
    if (!validKey(masterKey, error) || !initSodium(error))
        return false;
    if (!ensurePrivateDirectory(QFileInfo(m_filePath).absolutePath(), error))
        return false;
    QLockFile lock(m_filePath + QStringLiteral(".lock"));
    if (!acquireLock(lock, error))
        return false;

    QFile input(m_filePath);
    if (!input.open(QIODevice::ReadOnly)) {
        setError(error, QStringLiteral("Could not open the OMEMO data file: %1").arg(input.errorString()));
        return false;
    }
    if (input.size() < HeaderSize + crypto_aead_xchacha20poly1305_ietf_ABYTES || input.size() > MaxFile) {
        setError(error, QStringLiteral("The OMEMO data file has an invalid size"));
        return false;
    }
    const QByteArray file = input.readAll();
    if (input.error() != QFileDevice::NoError || file.size() != input.size()) {
        setError(error, QStringLiteral("Could not read the complete OMEMO data file"));
        return false;
    }
    if (file.left(8) != QByteArray(Magic, 8) || static_cast<quint8>(file.at(8)) != Version) {
        setError(error, QStringLiteral("The OMEMO data-file header is invalid or unsupported"));
        return false;
    }
    const QByteArray nonce = file.mid(9, crypto_aead_xchacha20poly1305_ietf_NPUBBYTES);
    const QByteArray encrypted = file.mid(HeaderSize);
    WipingBytes plain;
    plain.value.resize(encrypted.size() - crypto_aead_xchacha20poly1305_ietf_ABYTES);
    unsigned long long plainSize = 0;
    const QByteArray aad = associatedData(m_accountBareJid);
    if (crypto_aead_xchacha20poly1305_ietf_decrypt(
            reinterpret_cast<unsigned char *>(plain.value.data()), &plainSize, nullptr,
            reinterpret_cast<const unsigned char *>(encrypted.constData()),
            static_cast<unsigned long long>(encrypted.size()),
            reinterpret_cast<const unsigned char *>(aad.constData()),
            static_cast<unsigned long long>(aad.size()),
            reinterpret_cast<const unsigned char *>(nonce.constData()),
            reinterpret_cast<const unsigned char *>(masterKey.data())) != 0) {
        setError(error, QStringLiteral("OMEMO data authentication failed: wrong key, account or damaged file"));
        return false;
    }
    plain.value.resize(static_cast<qsizetype>(plainSize));
    QXmppOmemoStorage::OmemoData decoded;
    if (!deserialize(plain.value, &decoded, error))
        return false;
    *data = std::move(decoded);
    return true;
}

bool OmemoDataFile::remove(QString *error) const
{
    if (error)
        error->clear();
    if (m_filePath.trimmed().isEmpty() || !validBareJid(m_accountBareJid)) {
        setError(error, QStringLiteral("A file path and bare account JID are required"));
        return false;
    }
    if (!ensurePrivateDirectory(QFileInfo(m_filePath).absolutePath(), error))
        return false;
    QLockFile lock(m_filePath + QStringLiteral(".lock"));
    if (!acquireLock(lock, error))
        return false;
    if (!QFileInfo::exists(m_filePath))
        return true;
    if (!QFile::remove(m_filePath)) {
        setError(error, QStringLiteral("Could not remove the OMEMO data file"));
        return false;
    }
    return true;
}
