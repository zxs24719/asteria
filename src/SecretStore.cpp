#include "SecretStore.h"

#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonValue>
#include <QSaveFile>

#include <sodium.h>

#ifdef Q_OS_UNIX
#include <sys/stat.h>
#endif

namespace {
constexpr auto VaultMagic = "ASTRSECR";
constexpr qsizetype FixedHeaderSize = 10; // 8-byte magic, 1-byte version, 1-byte mode
constexpr qsizetype EncryptedHeaderSize =
    FixedHeaderSize + crypto_pwhash_SALTBYTES + crypto_aead_xchacha20poly1305_ietf_NPUBBYTES;
constexpr qsizetype MaximumFileSize = 16 * 1024 * 1024;
constexpr qsizetype MaximumIdentifierBytes = 512;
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

QByteArray serialiseEntries(const QJsonObject &entries)
{
    const QJsonObject root {
        {QStringLiteral("formatVersion"), static_cast<int>(CurrentFormatVersion)},
        {QStringLiteral("entries"), entries}
    };
    return QJsonDocument(root).toJson(QJsonDocument::Compact);
}

bool parseEntries(const QByteArray &payload, QJsonObject *entries, QString *error)
{
    QJsonParseError parseError;
    const QJsonDocument document = QJsonDocument::fromJson(payload, &parseError);
    if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
        setError(error, QStringLiteral("The secret store payload is malformed"));
        return false;
    }

    const QJsonObject root = document.object();
    if (root.value(QStringLiteral("formatVersion")).toInt(-1) != CurrentFormatVersion
        || !root.value(QStringLiteral("entries")).isObject()) {
        setError(error, QStringLiteral("The secret store payload version is unsupported"));
        return false;
    }

    *entries = root.value(QStringLiteral("entries")).toObject();
    for (auto it = entries->cbegin(); it != entries->cend(); ++it) {
        if (!it.value().isString()) {
            setError(error, QStringLiteral("The secret store contains an invalid entry"));
            return false;
        }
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
    if (mode == ProtectionMode::Passphrase && passphrase.size() < 12) {
        setError(error, QStringLiteral("Use a passphrase containing at least 12 bytes"));
        return false;
    }
    if (mode == ProtectionMode::Plaintext && !passphrase.isEmpty()) {
        setError(error, QStringLiteral("A passphrase must not be supplied for plaintext storage"));
        return false;
    }
    return writeEntries(mode, {}, passphrase, error);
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

    const QByteArray file = input.readAll();
    if (file.size() != input.size()
        || file.left(8) != QByteArray(VaultMagic, 8)
        || static_cast<quint8>(file.at(8)) != CurrentFormatVersion) {
        setError(error, QStringLiteral("The secret-store file is corrupt or unsupported"));
        return false;
    }

    const char storedMode = file.at(9);
    if (storedMode == PlaintextMode) {
        *mode = ProtectionMode::Plaintext;
        *payload = file.mid(FixedHeaderSize);
    } else if (storedMode == PassphraseMode) {
        *mode = ProtectionMode::Passphrase;
        if (unlockCredential.isEmpty()) {
            setError(error, QStringLiteral("The secret store requires its passphrase"));
            return false;
        }
        if (file.size() < EncryptedHeaderSize + crypto_aead_xchacha20poly1305_ietf_ABYTES) {
            setError(error, QStringLiteral("The encrypted secret-store file is truncated"));
            return false;
        }
        if (!ensureSodium(error))
            return false;

        const QByteArray salt = file.mid(FixedHeaderSize, crypto_pwhash_SALTBYTES);
        const QByteArray nonce = file.mid(FixedHeaderSize + crypto_pwhash_SALTBYTES,
                                          crypto_aead_xchacha20poly1305_ietf_NPUBBYTES);
        const QByteArray associatedData = file.left(EncryptedHeaderSize);
        const QByteArray ciphertext = file.mid(EncryptedHeaderSize);

        QByteArray key(crypto_aead_xchacha20poly1305_ietf_KEYBYTES, Qt::Uninitialized);
        const int deriveResult = crypto_pwhash(
            reinterpret_cast<unsigned char *>(key.data()), key.size(),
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

    if (payload->isEmpty() || payload->size() > MaximumFileSize) {
        wipe(payload);
        setError(error, QStringLiteral("The secret-store payload has an invalid size"));
        return false;
    }
    return true;
}

bool FileSecretStore::writeEntries(ProtectionMode mode,
                                   const QJsonObject &entries,
                                   QByteArrayView unlockCredential,
                                   QString *error) const
{
    QByteArray payload = serialiseEntries(entries);
    if (payload.size() > MaximumFileSize) {
        wipe(&payload);
        setError(error, QStringLiteral("The secret store has reached its size limit"));
        return false;
    }

    QByteArray file;
    if (mode == ProtectionMode::Plaintext) {
        if (!unlockCredential.isEmpty()) {
            wipe(&payload);
            setError(error, QStringLiteral("A passphrase must not be supplied for plaintext storage"));
            return false;
        }
        file = makeHeader(PlaintextMode);
        file.append(payload);
        wipe(&payload);
    } else {
        if (unlockCredential.size() < 12) {
            wipe(&payload);
            setError(error, QStringLiteral("The secret store requires its passphrase"));
            return false;
        }
        if (!ensureSodium(error)) {
            wipe(&payload);
            return false;
        }

        QByteArray salt(crypto_pwhash_SALTBYTES, Qt::Uninitialized);
        QByteArray nonce(crypto_aead_xchacha20poly1305_ietf_NPUBBYTES, Qt::Uninitialized);
        randombytes_buf(salt.data(), static_cast<size_t>(salt.size()));
        randombytes_buf(nonce.data(), static_cast<size_t>(nonce.size()));

        file = makeHeader(PassphraseMode);
        file.append(salt);
        file.append(nonce);

        QByteArray key(crypto_aead_xchacha20poly1305_ietf_KEYBYTES, Qt::Uninitialized);
        const int deriveResult = crypto_pwhash(
            reinterpret_cast<unsigned char *>(key.data()), key.size(),
            unlockCredential.data(), static_cast<unsigned long long>(unlockCredential.size()),
            reinterpret_cast<const unsigned char *>(salt.constData()),
            crypto_pwhash_OPSLIMIT_INTERACTIVE,
            crypto_pwhash_MEMLIMIT_INTERACTIVE,
            crypto_pwhash_ALG_ARGON2ID13);
        if (deriveResult != 0) {
            wipe(&key);
            wipe(&payload);
            setError(error, QStringLiteral("The secret store could not derive an encryption key"));
            return false;
        }

        QByteArray ciphertext(payload.size() + crypto_aead_xchacha20poly1305_ietf_ABYTES,
                              Qt::Uninitialized);
        unsigned long long ciphertextSize = 0;
        const int encryptResult = crypto_aead_xchacha20poly1305_ietf_encrypt(
            reinterpret_cast<unsigned char *>(ciphertext.data()), &ciphertextSize,
            reinterpret_cast<const unsigned char *>(payload.constData()),
            static_cast<unsigned long long>(payload.size()),
            reinterpret_cast<const unsigned char *>(file.constData()),
            static_cast<unsigned long long>(file.size()),
            nullptr,
            reinterpret_cast<const unsigned char *>(nonce.constData()),
            reinterpret_cast<const unsigned char *>(key.constData()));
        wipe(&key);
        wipe(&payload);
        if (encryptResult != 0) {
            setError(error, QStringLiteral("The secret store could not encrypt its contents"));
            return false;
        }
        ciphertext.resize(static_cast<qsizetype>(ciphertextSize));
        file.append(ciphertext);
        wipe(&ciphertext);
    }

    const bool written = writeAtomically(m_filePath, file, error);
    wipe(&file);
    return written;
}

bool FileSecretStore::setSecret(const QString &identifier,
                                QByteArrayView secretValue,
                                QByteArrayView unlockCredential,
                                QString *error)
{
    if (!validIdentifier(identifier)) {
        setError(error, QStringLiteral("The secret identifier is invalid"));
        return false;
    }
    if (secretValue.size() > MaximumFileSize / 2) {
        setError(error, QStringLiteral("The secret value exceeds the supported size"));
        return false;
    }

    ProtectionMode mode;
    QByteArray payload;
    if (!readEntries(&mode, unlockCredential, &payload, error))
        return false;

    QJsonObject entries;
    const bool parsed = parseEntries(payload, &entries, error);
    wipe(&payload);
    if (!parsed)
        return false;

    const QByteArray encoded = QByteArray(secretValue.data(), secretValue.size()).toBase64();
    entries.insert(identifier, QString::fromLatin1(encoded));
    return writeEntries(mode, entries, unlockCredential, error);
}

bool FileSecretStore::secret(const QString &identifier,
                             QByteArrayView unlockCredential,
                             QByteArray *value,
                             QString *error) const
{
    if (!validIdentifier(identifier) || !value) {
        setError(error, QStringLiteral("A valid secret identifier and output are required"));
        return false;
    }
    value->clear();

    ProtectionMode mode;
    QByteArray payload;
    if (!readEntries(&mode, unlockCredential, &payload, error))
        return false;

    QJsonObject entries;
    const bool parsed = parseEntries(payload, &entries, error);
    wipe(&payload);
    if (!parsed)
        return false;

    const QJsonValue entry = entries.value(identifier);
    if (!entry.isString()) {
        setError(error, QStringLiteral("The requested secret does not exist"));
        return false;
    }

    const QByteArray encoded = entry.toString().toLatin1();
    const QByteArray decoded = QByteArray::fromBase64(
        encoded, QByteArray::AbortOnBase64DecodingErrors);
    if (decoded.toBase64() != encoded) {
        setError(error, QStringLiteral("The requested secret is malformed"));
        return false;
    }
    *value = decoded;
    return true;
}

bool FileSecretStore::removeSecret(const QString &identifier,
                                   QByteArrayView unlockCredential,
                                   QString *error)
{
    if (!validIdentifier(identifier)) {
        setError(error, QStringLiteral("The secret identifier is invalid"));
        return false;
    }

    ProtectionMode mode;
    QByteArray payload;
    if (!readEntries(&mode, unlockCredential, &payload, error))
        return false;

    QJsonObject entries;
    const bool parsed = parseEntries(payload, &entries, error);
    wipe(&payload);
    if (!parsed)
        return false;

    if (!entries.contains(identifier)) {
        setError(error, QStringLiteral("The requested secret does not exist"));
        return false;
    }
    entries.remove(identifier);
    return writeEntries(mode, entries, unlockCredential, error);
}
