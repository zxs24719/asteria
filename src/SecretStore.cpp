#include "SecretStore.h"

#include <QDataStream>
#include <QCryptographicHash>
#include <QFile>
#include <QFileInfo>
#include <QSaveFile>

#include <sodium.h>

#ifdef Q_OS_UNIX
#include <sys/stat.h>
#endif

#include <utility>

QString secretIdentifierForAccount(const QString &bareJid, const QString &purpose)
{
    const QString account = bareJid.trimmed();
    const QString category = purpose.trimmed();
    if (account.isEmpty() || account.contains(u'/') || account.contains(QChar::Null)
        || account.contains(u' ') || category.isEmpty() || category.size() > 64)
        return {};

    for (const QChar character : category) {
        const ushort value = character.unicode();
        const bool valid = (value >= u'a' && value <= u'z')
            || (value >= u'A' && value <= u'Z')
            || (value >= u'0' && value <= u'9')
            || value == u'-' || value == u'_' || value == u'.';
        if (!valid)
            return {};
    }

    const QByteArray accountDigest = QCryptographicHash::hash(
        account.toUtf8(), QCryptographicHash::Sha256).toHex();
    return QStringLiteral("account/%1/%2").arg(QString::fromLatin1(accountDigest), category);
}

namespace {
constexpr auto VaultMagic = "ASTRSECR";
constexpr qsizetype FixedHeaderSize = 10; // 8-byte magic, 1-byte version, 1-byte mode
constexpr qsizetype EncryptedHeaderSize =
    FixedHeaderSize + crypto_pwhash_SALTBYTES + crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
constexpr qsizetype MaximumFileSize = 16 * 1024 * 1024;
constexpr qsizetype MaximumIdentifierBytes = 512;
constexpr quint32 MaximumEntries = 4096;
constexpr quint8 CurrentFormatVersion = 1;
constexpr char PlaintextMode = 'P';
constexpr char PassphraseMode = 'E';

void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

bool validIdentifier(const QString &identifier)
{
    const QByteArray utf8 = identifier.toUtf8();
    return !identifier.trimmed().isEmpty()
        && !identifier.contains(QChar::Null)
        && !utf8.isEmpty()
        && utf8.size() <= MaximumIdentifierBytes;
}

bool ensureSodium(QString *error)
{
    if (sodium_init() < 0) {
        setError(error, QStringLiteral("The cryptographic library could not be initialised"));
        return false;
    }
    return true;
}

void wipe(QByteArray *bytes)
{
    if (bytes && !bytes->isEmpty())
        sodium_memzero(bytes->data(), static_cast<size_t>(bytes->size()));
    if (bytes)
        bytes->clear();
}

void wipeEntries(QMap<QString, QByteArray> *entries)
{
    if (!entries)
        return;
    for (auto it = entries->begin(); it != entries->end(); ++it)
        wipe(&it.value());
    entries->clear();
}

class WipingByteArray final
{
public:
    ~WipingByteArray() { wipe(&value); }
    QByteArray value;
};

bool serialiseEntries(const QMap<QString, QByteArray> &entries,
                      QByteArray *payload,
                      QString *error)
{
    if (!payload || entries.size() > MaximumEntries) {
        setError(error, QStringLiteral("The secret store contains too many entries"));
        return false;
    }

    QDataStream stream(payload, QIODevice::WriteOnly);
    stream.setVersion(QDataStream::Qt_6_0);
    stream.setByteOrder(QDataStream::BigEndian);
    stream << static_cast<quint32>(entries.size());

    for (auto it = entries.cbegin(); it != entries.cend(); ++it) {
        const QByteArray identifier = it.key().toUtf8();
        if (!validIdentifier(it.key())
            || identifier.size() > MaximumIdentifierBytes
            || it.value().size() > MaximumFileSize / 2) {
            setError(error, QStringLiteral("The secret store contains an invalid entry"));
            return false;
        }

        stream << static_cast<quint32>(identifier.size())
               << static_cast<quint32>(it.value().size());
        if (stream.writeRawData(identifier.constData(), identifier.size()) != identifier.size()
            || stream.writeRawData(it.value().constData(), it.value().size()) != it.value().size()
            || stream.status() != QDataStream::Ok) {
            setError(error, QStringLiteral("The secret store could not serialise its entries"));
            return false;
        }
    }

    if (stream.status() != QDataStream::Ok || payload->size() > MaximumFileSize) {
        setError(error, QStringLiteral("The serialised secret store exceeds its size limit"));
        return false;
    }
    return true;
}

bool parseEntries(const QByteArray &payload,
                  QMap<QString, QByteArray> *entries,
                  QString *error)
{
    if (!entries || payload.size() < static_cast<qsizetype>(sizeof(quint32))
        || payload.size() > MaximumFileSize) {
        setError(error, QStringLiteral("The secret-store payload has an invalid size"));
        return false;
    }

    QDataStream stream(payload);
    stream.setVersion(QDataStream::Qt_6_0);
    stream.setByteOrder(QDataStream::BigEndian);

    quint32 count = 0;
    stream >> count;
    if (stream.status() != QDataStream::Ok || count > MaximumEntries) {
        setError(error, QStringLiteral("The secret-store entry count is invalid"));
        return false;
    }

    for (quint32 index = 0; index < count; ++index) {
        quint32 identifierSize = 0;
        quint32 valueSize = 0;
        stream >> identifierSize >> valueSize;
        if (stream.status() != QDataStream::Ok
            || identifierSize == 0
            || identifierSize > MaximumIdentifierBytes
            || valueSize > static_cast<quint32>(MaximumFileSize / 2)) {
            wipeEntries(entries);
            setError(error, QStringLiteral("The secret-store entry header is invalid"));
            return false;
        }

        const qint64 position = stream.device() ? stream.device()->pos() : -1;
        const qint64 remaining = position >= 0 ? payload.size() - position : -1;
        const quint64 required = static_cast<quint64>(identifierSize) + valueSize;
        if (remaining < 0 || required > static_cast<quint64>(remaining)) {
            wipeEntries(entries);
            setError(error, QStringLiteral("The secret-store entry is truncated"));
            return false;
        }

        QByteArray identifierBytes(static_cast<qsizetype>(identifierSize), Qt::Uninitialized);
        QByteArray secretValue(static_cast<qsizetype>(valueSize), Qt::Uninitialized);
        if (stream.readRawData(identifierBytes.data(), static_cast<int>(identifierSize))
                != static_cast<int>(identifierSize)
            || stream.readRawData(secretValue.data(), static_cast<int>(valueSize))
                != static_cast<int>(valueSize)) {
            wipe(&secretValue);
            wipeEntries(entries);
            setError(error, QStringLiteral("The secret-store entry is truncated"));
            return false;
        }

        const QString identifier = QString::fromUtf8(identifierBytes);
        if (identifier.toUtf8() != identifierBytes || !validIdentifier(identifier)
            || entries->contains(identifier)) {
            wipe(&secretValue);
            wipeEntries(entries);
            setError(error, QStringLiteral("The secret-store identifier is invalid or duplicated"));
            return false;
        }

        entries->insert(identifier, std::move(secretValue));
    }

    if (stream.status() != QDataStream::Ok || !stream.atEnd()) {
        wipeEntries(entries);
        setError(error, QStringLiteral("The secret-store payload contains trailing or invalid data"));
        return false;
    }
    return true;
}

bool writeAtomically(const QString &path, const QByteArray &bytes, QString *error)
{
    QSaveFile output(path);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly)) {
        setError(error, QStringLiteral("Could not open the secret store for writing: %1")
                            .arg(output.errorString()));
        return false;
    }

#ifdef Q_OS_UNIX
    if (!output.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        setError(error, QStringLiteral("Could not restrict secret-store permissions"));
        output.cancelWriting();
        return false;
    }
#endif

    if (output.write(bytes) != bytes.size()) {
        setError(error, QStringLiteral("Could not write the complete secret store: %1")
                            .arg(output.errorString()));
        output.cancelWriting();
        return false;
    }
    if (!output.commit()) {
        setError(error, QStringLiteral("Could not commit the secret store atomically: %1")
                            .arg(output.errorString()));
        return false;
    }
    return true;
}

QByteArray makeHeader(char mode)
{
    QByteArray header(VaultMagic, 8);
    header.append(static_cast<char>(CurrentFormatVersion));
    header.append(mode);
    return header;
}
} // namespace

FileSecretStore::FileSecretStore(QString filePath)
    : m_filePath(std::move(filePath))
{
}

bool FileSecretStore::create(ProtectionMode mode,
                             QByteArrayView passphrase,
                             QString *error) const
{
    if (m_filePath.isEmpty()) {
        setError(error, QStringLiteral("A secret-store file path is required"));
        return false;
    }
    if (QFileInfo::exists(m_filePath)) {
        setError(error, QStringLiteral("The secret-store file already exists"));
        return false;
    }
    if (mode != ProtectionMode::Plaintext && mode != ProtectionMode::Passphrase) {
        setError(error, QStringLiteral("The secret-store protection mode is invalid"));
        return false;
    }
    if (mode == ProtectionMode::Passphrase && passphrase.size() < 12) {
        setError(error, QStringLiteral("Use a passphrase containing at least 12 bytes"));
        return false;
    }
    if (mode == ProtectionMode::Plaintext && !passphrase.isEmpty()) {
        setError(error, QStringLiteral("A passphrase must not be supplied for plaintext storage"));
        return false;
    }
    const QMap<QString, QByteArray> emptyEntries;
    return writeEntries(mode, emptyEntries, passphrase, error);
}

bool FileSecretStore::protectionMode(ProtectionMode *mode, QString *error) const
{
    if (!mode) {
        setError(error, QStringLiteral("A protection-mode output is required"));
        return false;
    }

    QFile input(m_filePath);
    if (!input.open(QIODevice::ReadOnly)) {
        setError(error, QStringLiteral("Could not open the secret store: %1")
                            .arg(input.errorString()));
        return false;
    }
    if (input.size() < FixedHeaderSize || input.size() > MaximumFileSize) {
        setError(error, QStringLiteral("The secret-store file has an invalid size"));
        return false;
    }

    const QByteArray header = input.read(FixedHeaderSize);
    if (header.size() != FixedHeaderSize
        || header.left(8) != QByteArray(VaultMagic, 8)
        || static_cast<quint8>(header.at(8)) != CurrentFormatVersion) {
        setError(error, QStringLiteral("The secret-store header is unsupported or corrupt"));
        return false;
    }

    if (header.at(9) == PlaintextMode) {
        *mode = ProtectionMode::Plaintext;
        return true;
    }
    if (header.at(9) == PassphraseMode) {
        if (input.size() < EncryptedHeaderSize + crypto_aead_xchacha20poly1305_ietf_ABYTES) {
            setError(error, QStringLiteral("The encrypted secret-store file is truncated"));
            return false;
        }
        *mode = ProtectionMode::Passphrase;
        return true;
    }

    setError(error, QStringLiteral("The secret-store protection mode is unknown"));
    return false;
}

bool FileSecretStore::readEntries(ProtectionMode *mode,
                                  QByteArrayView unlockCredential,
                                  QByteArray *payload,
                                  QString *error) const
{
    if (!mode || !payload) {
        setError(error, QStringLiteral("Secret-store output parameters are required"));
        return false;
    }
    payload->clear();

    QFile input(m_filePath);
    if (!input.open(QIODevice::ReadOnly)) {
        setError(error, QStringLiteral("Could not open the secret store: %1")
                            .arg(input.errorString()));
        return false;
    }
    if (input.size() < FixedHeaderSize || input.size() > MaximumFileSize) {
        setError(error, QStringLiteral("The secret-store file has an invalid size"));
        return false;
    }

    WipingByteArray file;
    file.value = input.readAll();
    if (file.value.size() != input.size()
        || file.value.left(8) != QByteArray(VaultMagic, 8)
        || static_cast<quint8>(file.value.at(8)) != CurrentFormatVersion) {
        setError(error, QStringLiteral("The secret-store file is corrupt or unsupported"));
        return false;
    }

    const char storedMode = file.value.at(9);
    if (storedMode == PlaintextMode) {
        if (!unlockCredential.isEmpty()) {
            setError(error, QStringLiteral("This secret store is plaintext and does not accept a passphrase"));
            return false;
        }
        *mode = ProtectionMode::Plaintext;
        *payload = file.value.mid(FixedHeaderSize);
    } else if (storedMode == PassphraseMode) {
        *mode = ProtectionMode::Passphrase;
        if (unlockCredential.isEmpty()) {
            setError(error, QStringLiteral("The secret store requires its passphrase"));
            return false;
        }
        if (file.value.size() < EncryptedHeaderSize + crypto_aead_xchacha20poly1305_ietf_ABYTES) {
            setError(error, QStringLiteral("The encrypted secret-store file is truncated"));
            return false;
        }
        if (!ensureSodium(error))
            return false;

        const QByteArray salt = file.value.mid(FixedHeaderSize, crypto_pwhash_SALTBYTES);
        const QByteArray nonce = file.value.mid(FixedHeaderSize + crypto_pwhash_SALTBYTES,
                                                crypto_aead_xchacha20poly1305_ietf_NPUBBYTES);
        const QByteArray associatedData = file.value.left(EncryptedHeaderSize);
        const QByteArray ciphertext = file.value.mid(EncryptedHeaderSize);

        QByteArray key(crypto_aead_xchacha20poly1305_ietf_KEYBYTES, Qt::Uninitialized);
        const int deriveResult = crypto_pwhash(
            reinterpret_cast<unsigned char *>(key.data()), static_cast<size_t>(key.size()),
            unlockCredential.data(), static_cast<unsigned long long>(unlockCredential.size()),
            reinterpret_cast<const unsigned char *>(salt.constData()),
            crypto_pwhash_OPSLIMIT_INTERACTIVE,
            crypto_pwhash_MEMLIMIT_INTERACTIVE,
            crypto_pwhash_ALG_ARGON2ID13);
        if (deriveResult != 0) {
            wipe(&key);
            setError(error, QStringLiteral("The secret store could not derive an encryption key"));
            return false;
        }

        payload->resize(ciphertext.size() - crypto_aead_xchacha20poly1305_ietf_ABYTES);
        unsigned long long payloadSize = 0;
        const int decryptResult = crypto_aead_xchacha20poly1305_ietf_decrypt(
            reinterpret_cast<unsigned char *>(payload->data()), &payloadSize,
            nullptr,
            reinterpret_cast<const unsigned char *>(ciphertext.constData()),
            static_cast<unsigned long long>(ciphertext.size()),
            reinterpret_cast<const unsigned char *>(associatedData.constData()),
            static_cast<unsigned long long>(associatedData.size()),
            reinterpret_cast<const unsigned char *>(nonce.constData()),
            reinterpret_cast<const unsigned char *>(key.constData()));
        wipe(&key);
        if (decryptResult != 0) {
            wipe(payload);
            setError(error, QStringLiteral("The secret store could not be unlocked; check the passphrase or file integrity"));
            return false;
        }
        payload->resize(static_cast<qsizetype>(payloadSize));
    } else {
        setError(error, QStringLiteral("The secret-store protection mode is unknown"));
        return false;
    }

    if (payload->size() < static_cast<qsizetype>(sizeof(quint32))
        || payload->size() > MaximumFileSize) {
        wipe(payload);
        setError(error, QStringLiteral("The secret-store payload has an invalid size"));
        return false;
    }
    return true;
}

bool FileSecretStore::writeEntries(ProtectionMode mode,
                                   const QMap<QString, QByteArray> &entries,
                                   QByteArrayView unlockCredential,
                                   QString *error) const
{
    WipingByteArray payload;
    if (!serialiseEntries(entries, &payload.value, error)) {
        wipe(&payload.value);
        return false;
    }

    WipingByteArray file;
    if (mode == ProtectionMode::Plaintext) {
        if (!unlockCredential.isEmpty()) {
            setError(error, QStringLiteral("A passphrase must not be supplied for plaintext storage"));
            return false;
        }
        file.value = makeHeader(PlaintextMode);
        file.value.append(payload.value);
    } else if (mode == ProtectionMode::Passphrase) {
        if (unlockCredential.size() < 12) {
            setError(error, QStringLiteral("The secret store requires its passphrase"));
            return false;
        }
        if (!ensureSodium(error))
            return false;

        QByteArray salt(crypto_pwhash_SALTBYTES, Qt::Uninitialized);
        QByteArray nonce(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES, Qt::Uninitialized);
        randombytes_buf(salt.data(), static_cast<size_t>(salt.size()));
        randombytes_buf(nonce.data(), static_cast<size_t>(nonce.size()));

        file.value = makeHeader(PassphraseMode);
        file.value.append(salt);
        file.value.append(nonce);

        QByteArray key(crypto_aead_xchacha20poly1305_ietf_KEYBYTES, Qt::Uninitialized);
        const int deriveResult = crypto_pwhash(
            reinterpret_cast<unsigned char *>(key.data()), static_cast<size_t>(key.size()),
            unlockCredential.data(), static_cast<unsigned long long>(unlockCredential.size()),
            reinterpret_cast<const unsigned char *>(salt.constData()),
            crypto_pwhash_OPSLIMIT_INTERACTIVE,
            crypto_pwhash_MEMLIMIT_INTERACTIVE,
            crypto_pwhash_ALG_ARGON2ID13);
        if (deriveResult != 0) {
            wipe(&key);
            setError(error, QStringLiteral("The secret store could not derive an encryption key"));
            return false;
        }

        QByteArray ciphertext(payload.value.size() + crypto_aead_xchacha20poly1305_ietf_ABYTES,
                              Qt::Uninitialized);
        unsigned long long ciphertextSize = 0;
        const int encryptResult = crypto_aead_xchacha20poly1305_ietf_encrypt(
            reinterpret_cast<unsigned char *>(ciphertext.data()), &ciphertextSize,
            reinterpret_cast<const unsigned char *>(payload.value.constData()),
            static_cast<unsigned long long>(payload.value.size()),
            reinterpret_cast<const unsigned char *>(file.value.constData()),
            static_cast<unsigned long long>(file.value.size()),
            nullptr,
            reinterpret_cast<const unsigned char *>(nonce.constData()),
            reinterpret_cast<const unsigned char *>(key.constData()));
        wipe(&key);
        if (encryptResult != 0) {
            wipe(&ciphertext);
            setError(error, QStringLiteral("The secret store could not encrypt its contents"));
            return false;
        }
        ciphertext.resize(static_cast<qsizetype>(ciphertextSize));
        file.value.append(ciphertext);
        wipe(&ciphertext);
    } else {
        setError(error, QStringLiteral("The secret-store protection mode is invalid"));
        return false;
    }

    if (file.value.size() > MaximumFileSize) {
        setError(error, QStringLiteral("The complete secret-store file exceeds its size limit"));
        return false;
    }
    return writeAtomically(m_filePath, file.value, error);
}

bool FileSecretStore::setSecret(const QString &identifier,
                                QByteArrayView secretValue,
                                QByteArrayView unlockCredential,
                                QString *error)
{
    if (error)
        error->clear();
    if (!validIdentifier(identifier)) {
        setError(error, QStringLiteral("The secret identifier is invalid"));
        return false;
    }
    if (secretValue.size() > MaximumFileSize / 2) {
        setError(error, QStringLiteral("The secret value exceeds the supported size"));
        return false;
    }

    ProtectionMode mode;
    WipingByteArray payload;
    if (!readEntries(&mode, unlockCredential, &payload.value, error))
        return false;

    QMap<QString, QByteArray> entries;
    if (!parseEntries(payload.value, &entries, error)) {
        wipeEntries(&entries);
        return false;
    }
    wipe(&payload.value);

    auto existing = entries.find(identifier);
    if (existing != entries.end())
        wipe(&existing.value());
    entries.insert(identifier, QByteArray(secretValue.data(), secretValue.size()));

    const bool written = writeEntries(mode, entries, unlockCredential, error);
    wipeEntries(&entries);
    return written;
}

bool FileSecretStore::secret(const QString &identifier,
                             QByteArrayView unlockCredential,
                             QByteArray *value,
                             QString *error) const
{
    if (error)
        error->clear();
    if (!validIdentifier(identifier) || !value) {
        setError(error, QStringLiteral("A valid secret identifier and output are required"));
        return false;
    }
    value->clear();

    ProtectionMode mode;
    WipingByteArray payload;
    if (!readEntries(&mode, unlockCredential, &payload.value, error))
        return false;

    QMap<QString, QByteArray> entries;
    if (!parseEntries(payload.value, &entries, error)) {
        wipeEntries(&entries);
        return false;
    }
    wipe(&payload.value);

    auto found = entries.find(identifier);
    if (found == entries.end()) {
        wipeEntries(&entries);
        setError(error, QStringLiteral("The requested secret does not exist"));
        return false;
    }

    *value = std::move(found.value());
    entries.erase(found);
    wipeEntries(&entries);
    return true;
}

bool FileSecretStore::removeSecret(const QString &identifier,
                                   QByteArrayView unlockCredential,
                                   QString *error)
{
    if (error)
        error->clear();
    if (!validIdentifier(identifier)) {
        setError(error, QStringLiteral("The secret identifier is invalid"));
        return false;
    }

    ProtectionMode mode;
    WipingByteArray payload;
    if (!readEntries(&mode, unlockCredential, &payload.value, error))
        return false;

    QMap<QString, QByteArray> entries;
    if (!parseEntries(payload.value, &entries, error)) {
        wipeEntries(&entries);
        return false;
    }
    wipe(&payload.value);

    auto found = entries.find(identifier);
    if (found == entries.end()) {
        wipeEntries(&entries);
        setError(error, QStringLiteral("The requested secret does not exist"));
        return false;
    }
    wipe(&found.value());
    entries.erase(found);

    const bool written = writeEntries(mode, entries, unlockCredential, error);
    wipeEntries(&entries);
    return written;
}

bool FileSecretStore::changePassphrase(QByteArrayView currentPassphrase,
                                           QByteArrayView newPassphrase,
                                           QString *error)
{
    if (error)
        error->clear();
    if (newPassphrase.size() < 12) {
        setError(error, QStringLiteral("Use a passphrase containing at least 12 bytes"));
        return false;
    }

    ProtectionMode mode;
    WipingByteArray payload;
    if (!readEntries(&mode, currentPassphrase, &payload.value, error))
        return false;
    if (mode != ProtectionMode::Passphrase) {
        wipe(&payload.value);
        setError(error, QStringLiteral("A plaintext secret store does not have a passphrase to change"));
        return false;
    }

    QMap<QString, QByteArray> entries;
    if (!parseEntries(payload.value, &entries, error)) {
        wipe(&payload.value);
        wipeEntries(&entries);
        return false;
    }
    wipe(&payload.value);

    const bool written = writeEntries(ProtectionMode::Passphrase, entries,
                                      newPassphrase, error);
    wipeEntries(&entries);
    return written;
}
