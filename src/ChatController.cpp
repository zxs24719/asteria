#include "ChatController.h"
#include "ConnectionPreferences.h"
#include "ArchiveDateRange.h"
#include "LanguageCatalog.h"
#include "HistoryBackupPolicy.h"
#include "MessageSendFailure.h"
#include "MessageRetryPolicy.h"
#include "PresenceSnapshot.h"
#include "SecretStore.h"
#include "OmemoMasterKeyStore.h"
#if ASTERIA_WITH_QXMPP_OMEMO
#include "OmemoIdentityKey.h"
#endif
#if ASTERIA_WITH_QXMPP_OMEMO
#include "EncryptedOmemoStorage.h"
#include "EncryptedOmemoTrustStorage.h"
#include "OmemoReceiveStatus.h"
#endif
#include "SecretStoreMigration.h"
#include "CredentialVaultFileLock.h"

#include <QCoreApplication>
#include <QPair>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFutureWatcher>
#include <QDateTime>
#include <QFileInfo>
#include <QNetworkAccessManager>
#include <QNetworkInformation>
#include <QNetworkCookie>
#include <QNetworkCookieJar>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QMetaObject>
#include <QPointer>
#include <QSaveFile>
#include <QSettings>
#include <QSysInfo>
#include <QStandardPaths>
#include <QMutexLocker>
#include <QLocale>
#include <QQmlEngine>
#include <QUrl>
#include <QtConcurrent/QtConcurrentRun>
#include <sodium.h>
#include <algorithm>
#include <optional>
#include <functional>
#include <memory>
#include <QUuid>

#if ASTERIA_WITH_QXMPP
#include <QXmppCarbonManagerV2.h>
#include <QXmppClient.h>
#include <QXmppClientExtension.h>
#include <QXmppConfiguration.h>
#include <QXmppDiscoveryManager.h>
#include <QXmppDiscoveryIq.h>
#include <QXmppError.h>
#include <QXmppHttpUploadManager.h>
#include <QXmppMamManager.h>
#include <QXmppResultSet.h>
#include <QXmppMessage.h>
#include <QXmppTrustMessageElement.h>
#include <QXmppMessageReceiptManager.h>
#include <QXmppMucManagerV2.h>
#include <QXmppPresence.h>
#include <QXmppRosterIq.h>
#include <QXmppRosterManager.h>
#include <QXmppVersionManager.h>
#if ASTERIA_WITH_QXMPP_OMEMO
#include <QXmppAtmManager.h>
#include <QXmppOmemoManager.h>
#include <QXmppPubSubManager.h>
#include <QXmppPubSubNodeConfig.h>
#endif
#endif

#include <utility>
#include <variant>

namespace {
constexpr qint64 MaxDownloadBytes = 256LL * 1024 * 1024;

struct HistoryBackupResult {
    bool success = false;
    QString filePath;
    QString error;
    QString cleanupWarning;
    QDateTime completedAtUtc;
};

void wipeQString(QString *value);

struct SecretTaskResult {
    QString accountJid;
    QString password;
    QString error;
    bool success = false;
    bool found = false;
    int migratedCount = 0;

    ~SecretTaskResult()
    {
        wipeQString(&password);
    }
};

struct SecureSecretBytes {
    QByteArray value;
    ~SecureSecretBytes()
    {
        if (!value.isEmpty())
            sodium_memzero(value.data(), static_cast<size_t>(value.size()));
    }
};

void wipeQString(QString *value)
{
    if (!value || value->isEmpty())
        return;
    value->detach();
    sodium_memzero(value->data(), static_cast<size_t>(value->size()) * sizeof(QChar));
    value->clear();
}

QMutex credentialVaultMutex;

QString credentialVaultFilePath()
{
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    return appData.isEmpty() ? QString() : QDir(appData).filePath(QStringLiteral("credentials.vault"));
}

void setCredentialError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

bool ensureCredentialVaultDirectory(const QString &path, QString *error)
{
    if (QDir().mkpath(QFileInfo(path).absolutePath()))
        return true;
    setCredentialError(error, QStringLiteral("The application credential directory could not be created"));
    return false;
}

bool loadAccountPassword(const QString &provider, const QString &account,
                         QByteArrayView unlockCredential, QByteArray *password,
                         bool *found, QString *error,
                         const QString &collectionObjectPath = {})
{
    if (!password || !found) {
        setCredentialError(error, QStringLiteral("Credential output parameters are required"));
        return false;
    }
    password->clear();
    *found = false;
    const QString identifier = secretIdentifierForAccount(
        account, QStringLiteral("xmpp-password"));
    if (identifier.isEmpty()) {
        setCredentialError(error, QStringLiteral("The account credential identifier is invalid"));
        return false;
    }

    if (provider == QStringLiteral("system-keyring")) {
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
        SecretServiceStore store(collectionObjectPath);
        if (!store.secret(identifier, {}, password, error)) {
            if (error && *error == QStringLiteral("The secret was not found in the Secret Service provider")) {
                error->clear();
                return true;
            }
            return false;
        }
        *found = true;
        return true;
#else
        setCredentialError(error, QStringLiteral("The Secret Service provider is unavailable in this build"));
        return false;
#endif
    }

    if (provider == QStringLiteral("passphrase-vault")) {
        QMutexLocker locker(&credentialVaultMutex);
        const QString path = credentialVaultFilePath();
        if (path.isEmpty()) {
            setCredentialError(error, QStringLiteral("The application data directory is unavailable"));
            return false;
        }
        if (!ensureCredentialVaultDirectory(path, error))
            return false;
        CredentialVaultFileLock fileLock(path);
        if (!fileLock.isLocked()) {
            setCredentialError(error, fileLock.errorString());
            return false;
        }
        if (!QFileInfo::exists(path))
            return true;

        FileSecretStore store(path);
        if (!store.secret(identifier, unlockCredential, password, error)) {
            if (error && *error == QStringLiteral("The requested secret does not exist")) {
                error->clear();
                return true;
            }
            return false;
        }
        *found = true;
        return true;
    }

    setCredentialError(error, QStringLiteral("Account password storage is disabled"));
    return false;
}

bool saveAccountPassword(const QString &provider, const QString &account,
                         QByteArrayView password, QByteArrayView unlockCredential,
                         QString *error, const QString &collectionObjectPath = {})
{
    const QString identifier = secretIdentifierForAccount(
        account, QStringLiteral("xmpp-password"));
    if (identifier.isEmpty()) {
        setCredentialError(error, QStringLiteral("The account credential identifier is invalid"));
        return false;
    }

    if (provider == QStringLiteral("system-keyring")) {
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
        SecretServiceStore store(collectionObjectPath);
        return store.setSecret(identifier, password, {}, error);
#else
        setCredentialError(error, QStringLiteral("The Secret Service provider is unavailable in this build"));
        return false;
#endif
    }

    if (provider == QStringLiteral("passphrase-vault")) {
        QMutexLocker locker(&credentialVaultMutex);
        if (unlockCredential.size() < 12) {
            setCredentialError(error, QStringLiteral("Use a vault passphrase containing at least 12 bytes"));
            return false;
        }
        const QString path = credentialVaultFilePath();
        if (path.isEmpty()) {
            setCredentialError(error, QStringLiteral("The application data directory is unavailable"));
            return false;
        }
        if (!ensureCredentialVaultDirectory(path, error))
            return false;
        CredentialVaultFileLock fileLock(path);
        if (!fileLock.isLocked()) {
            setCredentialError(error, fileLock.errorString());
            return false;
        }

        FileSecretStore store(path);
        if (QFileInfo::exists(path)) {
            FileSecretStore::ProtectionMode mode;
            if (!store.protectionMode(&mode, error))
                return false;
            if (mode != FileSecretStore::ProtectionMode::Passphrase) {
                setCredentialError(error, QStringLiteral("The existing credential file is not passphrase-encrypted"));
                return false;
            }
        } else if (!store.create(FileSecretStore::ProtectionMode::Passphrase,
                                 unlockCredential, error)) {
            return false;
        }
        return store.setSecret(identifier, password, unlockCredential, error);
    }

    setCredentialError(error, QStringLiteral("Account password storage is disabled"));
    return false;
}

bool removeAccountPassword(const QString &provider, const QString &account,
                           QByteArrayView unlockCredential, QString *error,
                           const QString &collectionObjectPath = {})
{
    const QString identifier = secretIdentifierForAccount(
        account, QStringLiteral("xmpp-password"));
    if (identifier.isEmpty()) {
        setCredentialError(error, QStringLiteral("The account credential identifier is invalid"));
        return false;
    }

    if (provider == QStringLiteral("system-keyring")) {
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
        SecretServiceStore store(collectionObjectPath);
        if (store.removeSecret(identifier, {}, error))
            return true;
        if (error && *error == QStringLiteral("The secret was not found in the Secret Service provider")) {
            error->clear();
            return true;
        }
        return false;
#else
        setCredentialError(error, QStringLiteral("The Secret Service provider is unavailable in this build"));
        return false;
#endif
    }

    if (provider == QStringLiteral("passphrase-vault")) {
        QMutexLocker locker(&credentialVaultMutex);
        const QString path = credentialVaultFilePath();
        if (path.isEmpty()) {
            setCredentialError(error, QStringLiteral("The application data directory is unavailable"));
            return false;
        }
        if (!ensureCredentialVaultDirectory(path, error))
            return false;
        CredentialVaultFileLock fileLock(path);
        if (!fileLock.isLocked()) {
            setCredentialError(error, fileLock.errorString());
            return false;
        }
        if (!QFileInfo::exists(path))
            return true;
        FileSecretStore store(path);
        if (store.removeSecret(identifier, unlockCredential, error))
            return true;
        if (error && *error == QStringLiteral("The requested secret does not exist")) {
            error->clear();
            return true;
        }
        return false;
    }

    setCredentialError(error, QStringLiteral("Account password storage is disabled"));
    return false;
}

bool isSecretServiceMissingEntry(const QString &error)
{
    return error == QStringLiteral("The secret was not found in the Secret Service provider");
}

bool isFileVaultMissingEntry(const QString &error)
{
    return error == QStringLiteral("The requested secret does not exist");
}

#if ASTERIA_WITH_QXMPP_OMEMO
struct OmemoPreparationResult
{
    bool success = false;
    bool needsSetup = false;
    QString error;
    std::shared_ptr<EncryptedOmemoStorage> dataStorage;
    std::shared_ptr<EncryptedOmemoTrustStorage> trustStorage;
};

OmemoPreparationResult prepareOmemoStorage(
    const QString &account,
    const std::function<void(const QString &)> &errorHandler)
{
    OmemoPreparationResult result;
    const QString appData = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    if (appData.isEmpty()) {
        result.error = QStringLiteral("The application data directory is unavailable");
        return result;
    }

    const QByteArray accountDigest = QCryptographicHash::hash(
        account.toUtf8(), QCryptographicHash::Sha256).toHex();
    const QString keyLockPath = QDir(appData).filePath(
        QStringLiteral("omemo/locks/%1-master-key.lock")
            .arg(QString::fromLatin1(accountDigest)));

    SecureSecretBytes masterKey;
    QString error;
    bool keyReady = false;
    OmemoMasterKeyStore::Result keyResult = OmemoMasterKeyStore::Result::Existing;

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    // OMEMO key storage is intentionally independent of the user's XMPP
    // password-saving preference and the selected password collection.
    // A provider change must never silently create a second device identity.
    SecretServiceStore store;
    keyReady = OmemoMasterKeyStore::loadOrCreate(
        store, account, keyLockPath, {}, &masterKey.value, &keyResult, &error);
#else
    result.error = QStringLiteral(
        "A protected platform key store for OMEMO is not available in this build");
    return result;
#endif

    if (!keyReady) {
        result.error = error.isEmpty()
            ? QStringLiteral("The protected OMEMO master-key provider failed")
            : error;
        return result;
    }

    const QString accountDirectory = QDir(appData).filePath(
        QStringLiteral("omemo/%1").arg(QString::fromLatin1(accountDigest)));
    const QString recordFile = QDir(accountDirectory).filePath(QStringLiteral("records.omemo"));
    const QString trustFile = QDir(accountDirectory).filePath(QStringLiteral("trust.omemo"));
    const bool hasRecordFile = QFileInfo::exists(recordFile);
    const bool hasTrustFile = QFileInfo::exists(trustFile);
    if (hasRecordFile != hasTrustFile) {
        result.error = QStringLiteral(
            "The OMEMO record and trust stores are incomplete; refusing to create a replacement identity");
        return result;
    }
    if (!hasRecordFile && keyResult == OmemoMasterKeyStore::Result::Existing) {
        result.error = QStringLiteral(
            "The existing OMEMO master key has no matching local record stores; refusing to create a replacement identity");
        return result;
    }
    result.needsSetup = !hasRecordFile;
    auto dataStorage = std::make_shared<EncryptedOmemoStorage>(
        recordFile, account, masterKey.value, errorHandler);
    auto trustStorage = std::make_shared<EncryptedOmemoTrustStorage>(
        trustFile, account, masterKey.value, errorHandler);

    if (!dataStorage->open(&error)) {
        result.error = QStringLiteral("The encrypted OMEMO record store could not be opened: %1")
                           .arg(error);
        return result;
    }
    if (!trustStorage->open(&error)) {
        result.error = QStringLiteral("The encrypted OMEMO trust store could not be opened: %1")
                           .arg(error);
        return result;
    }

    result.dataStorage = std::move(dataStorage);
    result.trustStorage = std::move(trustStorage);
    result.success = true;
    return result;
}
#endif

SecretMigrationOutcome migrateAccountPasswordsBetweenProviders(
    const QString &sourceProvider, const QString &targetProvider,
    const QStringList &accounts, QByteArrayView sourceUnlockCredential,
    QByteArrayView targetUnlockCredential, int *migratedCount,
    QString *error, const QString &collectionObjectPath)
{
    if (error)
        error->clear();
    if (migratedCount)
        *migratedCount = 0;

    const bool sourceUsesVault = sourceProvider == QStringLiteral("passphrase-vault");
    const bool targetUsesVault = targetProvider == QStringLiteral("passphrase-vault");
    const bool sourceUsesKeyring = sourceProvider == QStringLiteral("system-keyring");
    const bool targetUsesKeyring = targetProvider == QStringLiteral("system-keyring");
    if (sourceUsesVault == targetUsesVault || sourceUsesKeyring == targetUsesKeyring) {
        setCredentialError(error, QStringLiteral(
            "Migration requires two different supported credential providers"));
        return SecretMigrationOutcome::Failed;
    }
#if !defined(Q_OS_LINUX) || defined(Q_OS_ANDROID)
    if (sourceUsesKeyring || targetUsesKeyring) {
        setCredentialError(error, QStringLiteral(
            "The Secret Service provider is unavailable in this build"));
        return SecretMigrationOutcome::Failed;
    }
#endif
    if (accounts.isEmpty()) {
        setCredentialError(error, QStringLiteral("There are no known accounts to migrate"));
        return SecretMigrationOutcome::Failed;
    }

    QStringList candidateIdentifiers;
    candidateIdentifiers.reserve(accounts.size());
    for (const QString &account : accounts) {
        const QString identifier = secretIdentifierForAccount(
            account.trimmed().section(u'/', 0, 0), QStringLiteral("xmpp-password"));
        if (identifier.isEmpty()) {
            setCredentialError(error, QStringLiteral(
                "A known account has an invalid credential identifier"));
            return SecretMigrationOutcome::Failed;
        }
        if (!candidateIdentifiers.contains(identifier))
            candidateIdentifiers.append(identifier);
    }

    QMutexLocker locker(&credentialVaultMutex);
    QString path;
    std::unique_ptr<CredentialVaultFileLock> fileLock;
    if (sourceUsesVault || targetUsesVault) {
        path = credentialVaultFilePath();
        if (path.isEmpty()) {
            setCredentialError(error, QStringLiteral(
                "The application data directory is unavailable"));
            return SecretMigrationOutcome::Failed;
        }
        if (!ensureCredentialVaultDirectory(path, error))
            return SecretMigrationOutcome::Failed;
        fileLock = std::make_unique<CredentialVaultFileLock>(path);
        if (!fileLock->isLocked()) {
            setCredentialError(error, fileLock->errorString());
            return SecretMigrationOutcome::Failed;
        }
    }

    FileSecretStore vault(path);
    if (sourceUsesVault && !QFileInfo::exists(path)) {
        setCredentialError(error, QStringLiteral("The source credential vault does not exist"));
        return SecretMigrationOutcome::Failed;
    }
    if (QFileInfo::exists(path) && (sourceUsesVault || targetUsesVault)) {
        FileSecretStore::ProtectionMode mode;
        if (!vault.protectionMode(&mode, error))
            return SecretMigrationOutcome::Failed;
        if (mode != FileSecretStore::ProtectionMode::Passphrase) {
            setCredentialError(error, QStringLiteral(
                "Provider migration only accepts a passphrase-encrypted vault"));
            return SecretMigrationOutcome::Failed;
        }
    }

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
    SecretServiceStore keyring(collectionObjectPath);
    SecretStore *sourceStore = sourceUsesVault
        ? static_cast<SecretStore *>(&vault)
        : static_cast<SecretStore *>(&keyring);
    SecretStore *targetStore = targetUsesVault
        ? static_cast<SecretStore *>(&vault)
        : static_cast<SecretStore *>(&keyring);
#else
    SecretStore *sourceStore = &vault;
    SecretStore *targetStore = &vault;
#endif

    const MissingSecretErrorPredicate sourceMissing =
        sourceUsesVault ? isFileVaultMissingEntry : isSecretServiceMissingEntry;
    QStringList existingIdentifiers;
    if (!collectExistingSecretIdentifiers(
            *sourceStore, sourceUnlockCredential, candidateIdentifiers,
            sourceMissing, &existingIdentifiers, error))
        return SecretMigrationOutcome::Failed;

    if (existingIdentifiers.isEmpty()) {
        setCredentialError(error, QStringLiteral(
            "No saved account passwords were found among the known accounts; "
            "the selected provider was not changed"));
        return SecretMigrationOutcome::Failed;
    }

    // Do not create an empty destination vault until there is at least one
    // real source credential to migrate.
    if (targetUsesVault && !QFileInfo::exists(path)) {
        if (!vault.create(FileSecretStore::ProtectionMode::Passphrase,
                          targetUnlockCredential, error))
            return SecretMigrationOutcome::Failed;
    }

    const MissingSecretErrorPredicate destinationMissing =
        targetUsesVault ? isFileVaultMissingEntry : isSecretServiceMissingEntry;
    const SecretMigrationOutcome outcome = migrateSecrets(
        *sourceStore, sourceUnlockCredential, *targetStore, targetUnlockCredential,
        existingIdentifiers, destinationMissing, nullptr, error);
    if (outcome == SecretMigrationOutcome::Migrated && migratedCount)
        *migratedCount = existingIdentifiers.size();
    return outcome;
}

QString bareAccountJid(const QString &jid)
{
    return jid.trimmed().section(u'/', 0, 0);
}

class NoCookieJar final : public QNetworkCookieJar
{
protected:
    QList<QNetworkCookie> cookiesForUrl(const QUrl &) const override
    {
        return {};
    }

    bool setCookiesFromUrl(const QList<QNetworkCookie> &, const QUrl &) override
    {
        return false;
    }
};

#if ASTERIA_WITH_QXMPP
class ChatMarkersFeatureExtension final : public QXmppClientExtension
{
public:
    QStringList discoveryFeatures() const override
    {
        return {
            QStringLiteral("urn:xmpp:chat-markers:0"),
            QStringLiteral("urn:xmpp:message-correct:0"),
            QStringLiteral("urn:xmpp:reply:0")
        };
    }
};
#endif

#if ASTERIA_WITH_QXMPP
QString presenceStateName(const QXmppPresence &presence)
{
    if (presence.type() == QXmppPresence::Unavailable)
        return QStringLiteral("offline");

    switch (presence.availableStatusType()) {
    case QXmppPresence::Chat: return QStringLiteral("chat");
    case QXmppPresence::Online: return QStringLiteral("online");
    case QXmppPresence::Away: return QStringLiteral("away");
    case QXmppPresence::XA: return QStringLiteral("xa");
    case QXmppPresence::DND: return QStringLiteral("dnd");
    case QXmppPresence::Invisible: return QStringLiteral("invisible");
    }
    return QStringLiteral("online");
}

QString subscriptionTypeName(QXmppRosterIq::Item::SubscriptionType type)
{
    switch (type) {
    case QXmppRosterIq::Item::None: return QStringLiteral("none");
    case QXmppRosterIq::Item::From: return QStringLiteral("from");
    case QXmppRosterIq::Item::To: return QStringLiteral("to");
    case QXmppRosterIq::Item::Both: return QStringLiteral("both");
    case QXmppRosterIq::Item::Remove: return QStringLiteral("remove");
    case QXmppRosterIq::Item::NotSet: return QStringLiteral("not-set");
    }
    return QStringLiteral("none");
}

std::optional<QXmppPresence::AvailableStatusType> parseAvailabilityStatus(const QString &status)
{
    if (status == QStringLiteral("online")) return QXmppPresence::Online;
    if (status == QStringLiteral("chat")) return QXmppPresence::Chat;
    if (status == QStringLiteral("away")) return QXmppPresence::Away;
    if (status == QStringLiteral("xa")) return QXmppPresence::XA;
    if (status == QStringLiteral("dnd")) return QXmppPresence::DND;
    return std::nullopt;
}
#endif
}

ChatController::ChatController(QObject *parent)
    : QObject(parent), m_messages(this), m_historySearchResults(this)
{
    m_networkAccessManager = new QNetworkAccessManager(this);
    m_messageRetryClock.start();
    m_messageRetryTimer.setSingleShot(true);
    m_localChatStatePauseTimer.setSingleShot(true);
    connect(&m_localChatStatePauseTimer, &QTimer::timeout, this, [this] {
        const auto next = Asteria::chatStateForPauseTimeout(m_localChatState);
        if (!next)
            return;
        m_localChatState = *next;
        sendChatState(m_localChatStatePeer, *next);
    });
    m_remoteChatStateExpiryTimer.setSingleShot(true);
    connect(&m_remoteChatStateExpiryTimer, &QTimer::timeout, this, [this] {
        if (m_remoteComposingPeer.isEmpty())
            return;
        m_remoteComposingPeer.clear();
        emit chatStateChanged();
    });
    connect(&m_messageRetryTimer, &QTimer::timeout,
            this, &ChatController::flushQueuedMessages);
    m_historyBackupTimer.setInterval(6 * 60 * 60 * 1000);
    connect(&m_historyBackupTimer, &QTimer::timeout,
            this, &ChatController::runScheduledHistoryBackup);
    m_historyBackupTimer.start();

    QNetworkInformation::loadDefaultBackend();
    m_networkInformation = QNetworkInformation::instance();
    if (m_networkInformation
        && m_networkInformation->supports(QNetworkInformation::Feature::Reachability)) {
        connect(m_networkInformation, &QNetworkInformation::reachabilityChanged,
                this, [this](QNetworkInformation::Reachability reachability) {
                    if (reachability == QNetworkInformation::Reachability::Disconnected) {
                        m_messageRetryTimer.stop();
                    } else {
                        rescheduleAutomaticMessageRetries();
                    }
                });
    }
    m_automaticReconnectEnabled = Asteria::automaticReconnectEnabled(QSettings());
    m_sendDisplayedMarkersEnabled = QSettings().value(
        QStringLiteral("privacy/sendDisplayedMarkers"), false).toBool();
    m_shareOperatingSystemInfo = QSettings().value(
        QStringLiteral("privacy/shareOperatingSystemInfo"), false).toBool();
    QSettings credentialSettings;
    const QString credentialProviderKey = QStringLiteral("security/credentialProvider");
    const QString defaultCredentialProvider = systemKeyringSupported()
        ? QStringLiteral("system-keyring") : QStringLiteral("disabled");
    const bool hasExplicitCredentialProvider = credentialSettings.contains(credentialProviderKey);
    m_credentialProviderChoiceRequired =
        Asteria::requiresFirstRunCredentialProviderChoice(
            hasExplicitCredentialProvider, systemKeyringSupported());
    m_credentialProvider = credentialSettings.value(
        credentialProviderKey, defaultCredentialProvider).toString();
    if ((m_credentialProvider == QStringLiteral("system-keyring") && !systemKeyringSupported())
        || (m_credentialProvider != QStringLiteral("system-keyring")
            && m_credentialProvider != QStringLiteral("passphrase-vault")
            && m_credentialProvider != QStringLiteral("disabled"))) {
        m_credentialProvider = defaultCredentialProvider;
        if (systemKeyringSupported())
            credentialSettings.setValue(credentialProviderKey, m_credentialProvider);
        else {
            credentialSettings.remove(credentialProviderKey);
            m_credentialProviderChoiceRequired = true;
        }
    }
    m_secretServiceCollectionPath = QSettings().value(
        QStringLiteral("security/secretServiceCollectionPath")).toString();
    m_secretServiceCollections = {
        QVariantMap{
            {QStringLiteral("label"), tr("Default collection")},
            {QStringLiteral("objectPath"), QString()},
            {QStringLiteral("locked"), false},
            {QStringLiteral("unavailable"), false}
        }
    };
    m_rememberAccountPassword = QSettings().value(
        QStringLiteral("security/rememberAccountPassword"), false).toBool();
    if (m_credentialProvider == QStringLiteral("disabled")) {
        m_rememberAccountPassword = false;
        QSettings().setValue(QStringLiteral("security/rememberAccountPassword"), false);
    }
    m_lastAccountJid = QSettings().value(QStringLiteral("accounts/lastJid")).toString();
    const QStringList unencryptedChats = QSettings().value(
        QStringLiteral("messaging/unencryptedSendingChats")).toStringList();
    for (const QString &key : unencryptedChats) {
        if (key.count(QChar(0x1f)) == 1)
            m_unencryptedSendingChatKeys.insert(key);
    }
    m_scheduledHistoryBackupEnabled = QSettings().value(
        QStringLiteral("history/scheduledBackupEnabled"), false).toBool();
    m_scheduledHistoryBackupDirectory = QSettings().value(
        QStringLiteral("history/scheduledBackupDirectory")).toString();
    const int storedRetention = QSettings().value(
        QStringLiteral("history/retentionDays"), 0).toInt();
    m_historyRetentionDays = storedRetention == 30 || storedRetention == 90
        || storedRetention == 365 ? storedRetention : 0;
    QString historyError;
    if (!m_historyStore.openDefault(&historyError)) {
        setStatus(tr("Local history is unavailable: %1").arg(historyError));
    } else if (m_historyRetentionDays > 0) {
        qint64 removed = 0;
        if (!m_historyStore.pruneMessagesBefore(
                QDateTime::currentDateTimeUtc().addDays(-m_historyRetentionDays),
                &removed, &historyError))
            setStatus(tr("Could not apply local history retention: %1").arg(historyError));
    }
    m_networkAccessManager->setCookieJar(new NoCookieJar);
#if ASTERIA_WITH_QXMPP
    m_client = new QXmppClient(this);
    m_rosterManager = m_client->findExtension<QXmppRosterManager>();

    // QXmpp enables Service Discovery and Software Version managers by default.
    // Reuse those managers rather than registering duplicate disco responders.
    m_discoveryManager = m_client->findExtension<QXmppDiscoveryManager>();
    if (!m_discoveryManager)
        m_discoveryManager = m_client->addNewExtension<QXmppDiscoveryManager>();
    m_versionManager = m_client->findExtension<QXmppVersionManager>();

    // Identify the application itself, not the underlying QXmpp library.
#if defined(Q_OS_ANDROID)
    const QString clientDeviceType = QStringLiteral("phone");
#else
    const QString clientDeviceType = QStringLiteral("pc");
#endif
    if (m_discoveryManager) {
        m_discoveryManager->setIdentities({QXmppDiscoIdentity(
            QStringLiteral("client"), clientDeviceType, QStringLiteral("Asteria"))});
    }
    if (m_versionManager) {
        m_versionManager->setClientName(QStringLiteral("Asteria"));
        m_versionManager->setClientVersion(QCoreApplication::applicationVersion());
        m_versionManager->setClientOs(m_shareOperatingSystemInfo
            ? QSysInfo::prettyProductName() : QString());
    }
    m_client->addNewExtension<ChatMarkersFeatureExtension>();
    m_carbonManager = m_client->addNewExtension<QXmppCarbonManagerV2>();
    m_carbonEnabledNotifier = m_carbonManager->enabled().addNotifier(
        [this] { emit carbonEnabledChanged(); });
    m_mamManager = m_client->addNewExtension<QXmppMamManager>();
    m_receiptManager = m_client->addNewExtension<QXmppMessageReceiptManager>();
    m_mucManager = m_client->addNewExtension<QXmppMucManagerV2>();
    m_httpUploadManager = m_client->addNewExtension<QXmppHttpUploadManager>();

    connect(m_client, &QXmppClient::connected, this, [this] {
        m_connectedAccountJid = m_ownJid;
        setConnecting(false);
        setConnected(true);
        maybeFetchRecentArchiveHistory();
        emit knownAccountJidsChanged();
        refreshMucServices();
        persistPendingAccountPassword();
        runScheduledHistoryBackup();

#if ASTERIA_WITH_QXMPP_OMEMO
        if (m_omemoStorageFailed || !m_omemoManager) {
            setOmemoReady(false);
            setStatus(m_omemoFailureReason.isEmpty()
                ? tr("Connected, but OMEMO storage is unavailable; direct messages are blocked")
                : tr("Connected, but OMEMO is unavailable: %1").arg(m_omemoFailureReason));
            return;
        }

        if (m_omemoNeedsSetup) {
            const quint64 connectionRequest = m_accountConnectionRequest;
            setOmemoReady(false);
            setStatus(tr("Connected; setting up this device's OMEMO identity…"));
            m_omemoManager->setUp(QStringLiteral("Asteria")).then(
                this, [this, connectionRequest](bool success) {
                    if (connectionRequest != m_accountConnectionRequest
                        || !m_client || !m_client->isConnected())
                        return;
                    const QString dataError = m_omemoStorage
                        ? m_omemoStorage->lastError() : tr("The OMEMO record store is unavailable");
                    const QString trustError = m_omemoTrustStorage
                        ? m_omemoTrustStorage->lastError() : tr("The OMEMO trust store is unavailable");
                    if (!success || m_omemoStorageFailed
                        || !dataError.isEmpty() || !trustError.isEmpty()) {
                        m_omemoStorageFailed = true;
                        m_omemoFailureReason = !dataError.isEmpty() ? dataError
                            : !trustError.isEmpty() ? trustError
                            : tr("The server could not initialise this device's OMEMO identity");
                        setOmemoReady(false);
                        m_client->setEncryptionExtension(nullptr);
                        setStatus(tr("Connected, but OMEMO setup failed; direct messages are blocked: %1")
                                      .arg(m_omemoFailureReason));
                        return;
                    }

                    m_omemoNeedsSetup = false;
                    m_omemoManager->setSecurityPolicy(QXmpp::Toakafa).then(
                        this, [this, connectionRequest]() {
                            if (connectionRequest != m_accountConnectionRequest
                                || !m_client || !m_client->isConnected())
                                return;
                            const QString trustError = m_omemoTrustStorage
                                ? m_omemoTrustStorage->lastError() : tr("The OMEMO trust store is unavailable");
                            const QString dataError = m_omemoStorage
                                ? m_omemoStorage->lastError() : tr("The OMEMO record store is unavailable");
                            if (m_omemoStorageFailed || !trustError.isEmpty()
                                || !dataError.isEmpty()) {
                                m_omemoStorageFailed = true;
                                m_omemoFailureReason = !trustError.isEmpty()
                                    ? trustError : dataError;
                                setOmemoReady(false);
                                m_client->setEncryptionExtension(nullptr);
                                setStatus(tr("Connected, but OMEMO storage failed; direct messages are blocked: %1")
                                              .arg(m_omemoFailureReason));
                                return;
                            }
                            setOmemoReady(true);
                            refreshOmemoDeviceListSubscriptions();
                            checkOwnOmemoPublication();
                            setStatus(tr("Connected · OMEMO engine ready"));
                            flushQueuedMessages();
                        });
                });
            return;
        }

        const QString dataError = m_omemoStorage
            ? m_omemoStorage->lastError() : tr("The OMEMO record store is unavailable");
        const QString trustError = m_omemoTrustStorage
            ? m_omemoTrustStorage->lastError() : tr("The OMEMO trust store is unavailable");
        if (m_omemoStorageFailed || !dataError.isEmpty() || !trustError.isEmpty()) {
            m_omemoStorageFailed = true;
            m_omemoFailureReason = !dataError.isEmpty() ? dataError : trustError;
            setOmemoReady(false);
            m_client->setEncryptionExtension(nullptr);
            setStatus(tr("Connected, but OMEMO storage failed; direct messages are blocked: %1")
                          .arg(m_omemoFailureReason));
            return;
        }
        setOmemoReady(true);
        refreshOmemoDeviceListSubscriptions();
        checkOwnOmemoPublication();
        setStatus(tr("Connected · OMEMO engine ready"));
        flushQueuedMessages();
#else
        setOmemoReady(false);
        setStatus(tr("Connected; this build has no OMEMO support, so direct messages are blocked"));
#endif
    });
    connect(m_client, &QXmppClient::disconnected, this, [this] {
        ++m_sessionGeneration;
        resetChatStates(false);
        ++m_omemoTrustDecisionRequestSerial;
        m_omemoTrustDecisionLoading = false;
        emit omemoDevicesChanged();
        for (const QString &jid : m_omemoDeviceListSubscriptionsInFlight)
            m_omemoDeviceListSubscriptionErrors.remove(jid);
        m_omemoDeviceListSubscriptionsInFlight.clear();
        m_omemoDeviceListSubscriptions.clear();
        m_omemoDeviceReadiness.reset();
        m_omemoDeviceListSubscriptionErrors.clear();
        if (!m_connectedAccountJid.isEmpty())
            requeueSendingMessages(m_connectedAccountJid);
        m_connectedAccountJid.clear();
        m_outgoingSendGenerations.clear();
        m_displayedMarkerInFlight.clear();
        m_messageCorrectionsInFlight.clear();
        setConnecting(false);
        setConnected(false);
        setHistoryLoading(false);
        if (!m_subscriptionRequests.isEmpty()) {
            m_subscriptionRequests.clear();
            emit subscriptionRequestsChanged();
        }
        // Keep the upload handle alive until its finished signal confirms
        // cancellation; its callback owns the final state transition.
        if (m_activeUpload)
            m_activeUpload->cancel();
        ++m_historyRequestSerial;
        m_archiveBeforeCursor.clear();
        m_archiveHasMoreByPeer.clear();
        m_archiveStartByPeer.clear();
        m_archiveEndByPeer.clear();
        m_archiveAutoFetchPolicy.reset();
        emit archiveDateFiltersChanged();
        setHistoryHasMore(false);
        setHistoryLoading(false);
        m_joinedRooms.clear();
        m_roomNicknames.clear();
        m_pendingRoomPasswords.clear();
        m_pendingRoomInviters.clear();
        m_roomInvitations.clear();
        emit roomInvitationsChanged();
        m_mucServices.clear();
        m_discoveredRooms.clear();
        emit mucDirectoryChanged();
        setSelectedIsRoom(false);
        QVariantMap offlinePresence;
        for (const QString &jid : m_contacts) {
            if (m_knownRoomJids.contains(jid))
                continue;
            QVariantMap value = Asteria::buildPresenceSnapshot({});
            value.insert(QStringLiteral("summary"), tr("Offline"));
            value.insert(QStringLiteral("resourceSummary"), tr("No active resources"));
            offlinePresence.insert(jid, std::move(value));
        }
        if (m_contactPresence != offlinePresence) {
            m_contactPresence = std::move(offlinePresence);
            emit contactPresenceChanged();
        }
        rescheduleAutomaticMessageRetries();
        setStatus(tr("Disconnected"));
    });
    connect(m_client, &QXmppClient::error, this, [this](QXmppClient::Error error) {
        ++m_sessionGeneration;
        resetChatStates(false);
        ++m_omemoTrustDecisionRequestSerial;
        m_omemoTrustDecisionLoading = false;
        emit omemoDevicesChanged();
        for (const QString &jid : m_omemoDeviceListSubscriptionsInFlight)
            m_omemoDeviceListSubscriptionErrors.remove(jid);
        m_omemoDeviceListSubscriptionsInFlight.clear();
        m_omemoDeviceListSubscriptions.clear();
        m_omemoDeviceReadiness.reset();
        m_omemoDeviceListSubscriptionErrors.clear();
        if (!m_connectedAccountJid.isEmpty())
            requeueSendingMessages(m_connectedAccountJid);
        m_connectedAccountJid.clear();
        m_outgoingSendGenerations.clear();
        m_displayedMarkerInFlight.clear();
        m_messageCorrectionsInFlight.clear();
        setConnecting(false);
        setConnected(false);
        setHistoryLoading(false);
        m_archiveAutoFetchPolicy.reset();
        clearPendingAccountPassword();
        if (!m_subscriptionRequests.isEmpty()) {
            m_subscriptionRequests.clear();
            emit subscriptionRequestsChanged();
        }
        rescheduleAutomaticMessageRetries();
        setStatus(tr("XMPP connection error (%1)").arg(static_cast<int>(error)));
    });
    connect(m_client, &QXmppClient::messageReceived,
            this, &ChatController::handleIncomingMessage);
    if (m_mucManager) {
        m_mucServicesNotifier = m_mucManager->mucServices().addNotifier(
            [this] { refreshMucServices(); });
        connect(m_mucManager, &QXmppMucManagerV2::invitationReceived,
                this, [this](const QString &roomJid, const QXmpp::Muc::Invite &invite,
                             const QString &password) {
                    const QString cleanRoom = roomJid.section(u'/', 0, 0);
                    m_pendingRoomPasswords.insert(cleanRoom, password);
                    m_pendingRoomInviters.insert(cleanRoom, invite.from());
                    QVariantMap entry {
                        {QStringLiteral("roomJid"), cleanRoom},
                        {QStringLiteral("inviter"), invite.from()},
                        {QStringLiteral("reason"), invite.reason()}
                    };
                    for (qsizetype i = 0; i < m_roomInvitations.size(); ++i) {
                        if (m_roomInvitations.at(i).toMap().value(QStringLiteral("roomJid")).toString() == cleanRoom) {
                            m_roomInvitations[i] = entry;
                            emit roomInvitationsChanged();
                            setStatus(tr("Updated invitation to %1").arg(cleanRoom));
                            return;
                        }
                    }
                    m_roomInvitations.append(entry);
                    emit roomInvitationsChanged();
                    setStatus(tr("New group chat invitation from %1").arg(invite.from()));
                });
        connect(m_mucManager, &QXmppMucManagerV2::messageReceived,
                this, &ChatController::handleRoomMessage);
        connect(m_mucManager, &QXmppMucManagerV2::participantJoined,
                this, [this](const QString &roomJid, const QXmppMucParticipant &) {
                    if (roomJid == m_selectedPeer)
                        refreshRoomState();
                });
        connect(m_mucManager, &QXmppMucManagerV2::participantLeft,
                this, [this](const QString &roomJid, const QXmppMucParticipant &,
                             QXmpp::Muc::LeaveReason) {
                    if (roomJid == m_selectedPeer)
                        refreshRoomState();
                });
        connect(m_mucManager, &QXmppMucManagerV2::removedFromRoom,
                this, [this](const QString &roomJid, QXmpp::Muc::LeaveReason,
                             const std::optional<QXmpp::Muc::Destroy> &) {
                    m_joinedRooms.remove(roomJid);
                    m_roomNicknames.remove(roomJid);
                    if (roomJid == m_selectedPeer) {
                        setSelectedIsRoom(false);
                        setRoomParticipants({});
                        setRoomDetails({}, {}, false, false);
                    }
                    emit contactsChanged();
                });
    }

    if (m_receiptManager) {
        connect(m_receiptManager, &QXmppMessageReceiptManager::messageDelivered,
                this, [this](const QString &jid, const QString &id) {
                    const bool visibleMessageUpdated = m_messages.markDelivered(jid, id);
                    m_historySearchResults.markDelivered(jid, id);
                    QString historyError;
                    const QString receiptAccount = m_connectedAccountJid.isEmpty()
                        ? m_ownJid : m_connectedAccountJid;
                    if (!m_historyStore.isOpen()) {
                        setStatus(tr("Message delivered, but local history is unavailable"));
                    } else if (!m_historyStore.markDelivered(receiptAccount, jid, id, &historyError)) {
                        setStatus(tr("Message delivered, but local history could not be updated: %1")
                                      .arg(historyError));
                    } else if (visibleMessageUpdated) {
                        setStatus(tr("Message delivered"));
                    }
                });
    }

    if (m_rosterManager) {
        connect(m_rosterManager, &QXmppRosterManager::rosterReceived,
                this, &ChatController::refreshRoster);
        connect(m_rosterManager, &QXmppRosterManager::itemAdded,
                this, [this](const QString &) { refreshRoster(); });
        connect(m_rosterManager, &QXmppRosterManager::itemRemoved,
                this, [this](const QString &) { refreshRoster(); });
        connect(m_rosterManager, &QXmppRosterManager::itemChanged,
                this, [this](const QString &) { refreshRoster(); });
        connect(m_rosterManager, &QXmppRosterManager::presenceChanged,
                this, [this](const QString &bareJid, const QString &) {
                    refreshContactPresence(bareJid);
                });
        connect(m_rosterManager, &QXmppRosterManager::subscriptionRequestReceived,
                this, [this](const QString &bareJid, const QXmppPresence &presence) {
                    const QString cleanJid = bareJid.section(u'/', 0, 0);
                    QVariantMap request {
                        {QStringLiteral("jid"), cleanJid},
                        {QStringLiteral("statusText"), presence.statusText()},
                        {QStringLiteral("oldJid"), presence.oldJid()}
                    };
                    bool replaced = false;
                    for (qsizetype i = 0; i < m_subscriptionRequests.size(); ++i) {
                        if (m_subscriptionRequests.at(i).toMap()
                                .value(QStringLiteral("jid")).toString() == cleanJid) {
                            m_subscriptionRequests[i] = request;
                            replaced = true;
                            break;
                        }
                    }
                    if (!replaced)
                        m_subscriptionRequests.append(request);
                    emit subscriptionRequestsChanged();
                    setStatus(tr("Presence subscription request from %1").arg(cleanJid));
                });
    } else {
        setStatus(tr("QXmpp did not provide a roster manager"));
    }
#else
    setStatus(tr("Built without QXmpp support"));
#endif
    if (systemKeyringSupported())
        refreshSecretServiceCollections();
    // en_GB is deliberately the initial language, independent of the OS locale.
}

ChatController::~ChatController()
{
    clearOmemoExtensions();
    clearPendingAccountPassword();
    cancelFileDownload();
    if (QCoreApplication::instance())
        QCoreApplication::removeTranslator(&m_translator);
}

void ChatController::sendChatState(const QString &peer, Asteria::LocalChatState state)
{
#if ASTERIA_WITH_QXMPP
    if (!m_client || !m_client->isConnected() || peer.isEmpty()
        || peer == m_ownJid || m_knownRoomJids.contains(peer)
        || state == Asteria::LocalChatState::None) {
        return;
    }

    QXmppMessage stanza;
    stanza.setTo(peer);
    stanza.setType(QXmppMessage::Chat);
    stanza.addHint(QXmppMessage::NoStore);
    stanza.addHint(QXmppMessage::NoPermanentStore);
    switch (state) {
    case Asteria::LocalChatState::Active:
        stanza.setState(QXmppMessage::Active);
        break;
    case Asteria::LocalChatState::Composing:
        stanza.setState(QXmppMessage::Composing);
        break;
    case Asteria::LocalChatState::Paused:
        stanza.setState(QXmppMessage::Paused);
        break;
    case Asteria::LocalChatState::Gone:
        stanza.setState(QXmppMessage::Gone);
        break;
    case Asteria::LocalChatState::None:
        return;
    }

    const quint64 generation = m_sessionGeneration;
    m_client->send(std::move(stanza)).then(
        this, [this, generation](auto result) {
            if (generation != m_sessionGeneration)
                return;
            if (const auto *error = std::get_if<QXmppError>(&result)) {
                setStatus(tr("Could not send chat-state notification: %1")
                              .arg(error->description.simplified().left(256)));
            }
        });
#else
    Q_UNUSED(peer)
    Q_UNUSED(state)
#endif
}

void ChatController::notifyComposing()
{
    if (!m_client || !m_client->isConnected() || m_selectedPeer.isEmpty()
        || m_selectedIsRoom || m_knownRoomJids.contains(m_selectedPeer)) {
        return;
    }

    if (m_localChatStatePeer != m_selectedPeer) {
        m_localChatStatePeer = m_selectedPeer;
        m_localChatState = Asteria::LocalChatState::None;
    }

    if (const auto next = Asteria::chatStateForComposerChange(m_localChatState, true)) {
        m_localChatState = *next;
        sendChatState(m_selectedPeer, *next);
    }
    m_localChatStatePauseTimer.start(5000);
}

void ChatController::notifyActive()
{
    m_localChatStatePauseTimer.stop();
    const auto next = Asteria::chatStateForComposerChange(m_localChatState, false);
    if (next) {
        const QString peer = m_localChatStatePeer;
        m_localChatState = *next;
        sendChatState(peer, *next);
    }
}

void ChatController::updateRemoteChatState(const QString &peer, int state)
{
#if ASTERIA_WITH_QXMPP
    if (peer.isEmpty() || peer == m_ownJid || peer != m_selectedPeer || m_selectedIsRoom)
        return;

    const auto chatState = static_cast<QXmppMessage::State>(state);
    if (chatState == QXmppMessage::Composing) {
        m_remoteComposingPeer = peer;
        m_remoteChatStateExpiryTimer.start(30'000);
        emit chatStateChanged();
        return;
    }

    if (chatState == QXmppMessage::Active || chatState == QXmppMessage::Paused
        || chatState == QXmppMessage::Inactive || chatState == QXmppMessage::Gone) {
        if (m_remoteComposingPeer == peer) {
            m_remoteChatStateExpiryTimer.stop();
            m_remoteComposingPeer.clear();
            emit chatStateChanged();
        }
    }
#else
    Q_UNUSED(peer)
    Q_UNUSED(state)
#endif
}

void ChatController::resetChatStates(bool notifyPeer)
{
    m_localChatStatePauseTimer.stop();
    if (notifyPeer && m_localChatState != Asteria::LocalChatState::None)
        sendChatState(m_localChatStatePeer, Asteria::LocalChatState::Gone);
    m_localChatState = Asteria::LocalChatState::None;
    m_localChatStatePeer.clear();

    m_remoteChatStateExpiryTimer.stop();
    if (!m_remoteComposingPeer.isEmpty()) {
        m_remoteComposingPeer.clear();
        emit chatStateChanged();
    }
}

void ChatController::setQmlEngine(QQmlEngine *engine)
{
    m_engine = engine;
}

QVariantList ChatController::languages() const
{
    return asteriaLanguageCatalog();
}

void ChatController::clearOmemoDevices(const QString &status)
{
    ++m_omemoDeviceRequestSerial;
    m_omemoDevices.clear();
    m_omemoDevicesLoading = false;
    m_omemoDevicesStatus = status;
    emit omemoDevicesChanged();
}

void ChatController::setOmemoReady(bool ready)
{
    if (m_omemoReady == ready)
        return;
    m_omemoReady = ready;
    emit omemoReadyChanged();
    emit omemoDevicesChanged();
    if (ready)
        maybeFetchRecentArchiveHistory();
}

QString ChatController::omemoConversationStatus() const
{
    if (m_selectedPeer.isEmpty())
        return tr("Select a contact to view its OMEMO readiness");
    if (m_selectedIsRoom)
        return tr("Group-chat messages are not end-to-end encrypted by Asteria");
    if (!m_connected)
        return tr("Offline; outgoing direct messages remain queued");
    if (!m_omemoReady || !m_omemoManager || m_omemoStorageFailed)
        return tr("This account's OMEMO engine is unavailable; direct sends are blocked");
    if (m_omemoTrustDecisionLoading)
        return tr("Updating this contact's OMEMO trust decisions…");

    switch (m_omemoDeviceReadiness.phase(m_selectedPeer)) {
    case Asteria::OmemoDeviceReadiness::Phase::Unknown:
        return tr("Recipient devices and sessions have not been checked yet");
    case Asteria::OmemoDeviceReadiness::Phase::Preparing:
        return tr("Preparing recipient OMEMO devices and sessions…");
    case Asteria::OmemoDeviceReadiness::Phase::Ready:
        return tr("Recipient devices and sessions are prepared; outgoing direct messages require OMEMO encryption");
    case Asteria::OmemoDeviceReadiness::Phase::Failed:
        return tr("OMEMO preparation failed for this contact: %1")
            .arg(m_omemoDeviceReadiness.error(m_selectedPeer));
    }
    return tr("Recipient OMEMO readiness is unknown");
}

void ChatController::clearOmemoExtensions()
{
#if ASTERIA_WITH_QXMPP_OMEMO
    if (m_client) {
        m_client->setEncryptionExtension(nullptr);
        if (m_omemoManager) {
            m_client->removeExtension(m_omemoManager);
            m_omemoManager = nullptr;
        }
        if (m_atmManager) {
            m_client->removeExtension(m_atmManager);
            m_atmManager = nullptr;
        }
    }
    m_omemoStorage.reset();
    m_omemoTrustStorage.reset();
#endif
    m_omemoNeedsSetup = false;
    m_omemoStorageFailed = false;
    m_omemoFailureReason.clear();
    setOmemoReady(false);
    ++m_omemoTrustDecisionRequestSerial;
    m_omemoTrustDecisionLoading = false;
    clearOmemoDevices(tr("OMEMO devices are unavailable until the protected engine is ready"));
    m_omemoDeviceReadiness.reset();
    emit omemoDevicesChanged();
    m_omemoDeviceListSubscriptions.clear();
    m_omemoDeviceListSubscriptionsInFlight.clear();
    m_omemoDeviceListSubscriptionErrors.clear();
    ++m_ownOmemoPublicationRequestSerial;
    m_ownOmemoPublicationLoading = false;
    m_ownOmemoPublicationChecked = false;
    m_ownOmemoBundlePublished = false;
    m_ownOmemoDeviceListNodeExists = false;
    m_ownOmemoDeviceListPublished = false;
    m_ownOmemoPublicationStatus.clear();
    emit omemoDevicesChanged();
}

void ChatController::setStatus(const QString &status)
{
    if (m_status == status)
        return;
    m_status = status;
    emit statusChanged();
}

bool ChatController::carbonEnabled() const
{
#if ASTERIA_WITH_QXMPP
    return m_connected && m_carbonManager && m_carbonManager->enabled().value();
#else
    return false;
#endif
}

void ChatController::setSendDisplayedMarkersEnabled(bool enabled)
{
    if (m_sendDisplayedMarkersEnabled == enabled)
        return;
    m_sendDisplayedMarkersEnabled = enabled;
    QSettings().setValue(QStringLiteral("privacy/sendDisplayedMarkers"), enabled);
    emit sendDisplayedMarkersEnabledChanged();
}

void ChatController::setShareOperatingSystemInfo(bool enabled)
{
    if (m_shareOperatingSystemInfo == enabled)
        return;

    m_shareOperatingSystemInfo = enabled;
    QSettings().setValue(QStringLiteral("privacy/shareOperatingSystemInfo"), enabled);
#if ASTERIA_WITH_QXMPP
    if (m_versionManager) {
        m_versionManager->setClientOs(enabled ? QSysInfo::prettyProductName() : QString());
    }
#endif
    emit shareOperatingSystemInfoChanged();
}


void ChatController::setHistoryRetentionDays(int days)
{
    if (days != 0 && days != 30 && days != 90 && days != 365) {
        setStatus(tr("Choose a supported local history retention period"));
        return;
    }
    if (m_historyRetentionDays == days)
        return;

    m_historyRetentionDays = days;
    QSettings().setValue(QStringLiteral("history/retentionDays"), days);
    emit historyRetentionChanged();

    if (days == 0) {
        setStatus(tr("Local history retention is disabled; existing messages were kept"));
        return;
    }
    if (!m_historyStore.isOpen()) {
        setStatus(tr("Local history is unavailable; the retention setting was saved"));
        return;
    }

    QString error;
    qint64 removed = 0;
    if (!m_historyStore.pruneMessagesBefore(
            QDateTime::currentDateTimeUtc().addDays(-days), &removed, &error)) {
        setStatus(tr("Could not apply local history retention: %1").arg(error));
        return;
    }

    clearLocalHistorySearch();
    if (m_historyContextActive) {
        m_historyContextActive = false;
        emit historyContextChanged();
    }
    m_messages.clearAll();
    if (!m_selectedPeer.isEmpty())
        restoreLocalHistory(m_selectedPeer);

    setStatus(tr("Removed %1 expired local messages; undelivered outgoing messages were kept")
                  .arg(removed));
}

void ChatController::setScheduledHistoryBackupEnabled(bool enabled)
{
    if (enabled && m_scheduledHistoryBackupDirectory.isEmpty()) {
        setStatus(tr("Choose a backup folder before enabling scheduled backups"));
        return;
    }
    if (m_scheduledHistoryBackupEnabled == enabled)
        return;

    m_scheduledHistoryBackupEnabled = enabled;
    QSettings().setValue(QStringLiteral("history/scheduledBackupEnabled"), enabled);
    emit scheduledHistoryBackupChanged();
    if (enabled)
        runScheduledHistoryBackup();
}

void ChatController::setScheduledHistoryBackupDirectory(const QUrl &directory)
{
    if (!directory.isLocalFile() || directory.toLocalFile().isEmpty()) {
        setStatus(tr("Choose a local folder for scheduled history backups"));
        return;
    }

    const QFileInfo info(directory.toLocalFile());
    if (!info.exists() || !info.isDir() || !info.isWritable()) {
        setStatus(tr("The selected history backup folder is not writable"));
        return;
    }

    const QString canonicalPath = info.canonicalFilePath();
    if (canonicalPath.isEmpty()) {
        setStatus(tr("Could not resolve the selected history backup folder"));
        return;
    }
    if (m_scheduledHistoryBackupDirectory == canonicalPath)
        return;

    m_scheduledHistoryBackupDirectory = canonicalPath;
    QSettings().setValue(QStringLiteral("history/scheduledBackupDirectory"),
                         m_scheduledHistoryBackupDirectory);
    emit scheduledHistoryBackupChanged();
    if (m_scheduledHistoryBackupEnabled)
        runScheduledHistoryBackup();
}

void ChatController::runScheduledHistoryBackup()
{
    if (!m_scheduledHistoryBackupEnabled || m_historyBackupInProgress
        || !m_connected || m_ownJid.isEmpty() || !m_historyStore.isOpen())
        return;

    const QString directoryPath = m_scheduledHistoryBackupDirectory;
    const QFileInfo directoryInfo(directoryPath);
    if (!directoryInfo.exists() || !directoryInfo.isDir() || !directoryInfo.isWritable()) {
        setStatus(tr("Scheduled history backup folder is unavailable or not writable"));
        return;
    }

    const QString canonicalDirectory = directoryInfo.canonicalFilePath();
    const QString accountJid = m_ownJid;
    const QDateTime nowUtc = QDateTime::currentDateTimeUtc();
    const QByteArray accountHash = QCryptographicHash::hash(
        accountJid.toUtf8(), QCryptographicHash::Sha256).toHex();
    const QByteArray scheduleHash = QCryptographicHash::hash(
        accountJid.toUtf8() + QByteArray(1, '\n') + canonicalDirectory.toUtf8(),
        QCryptographicHash::Sha256).toHex();
    const QString settingsKey = QStringLiteral("history/scheduledBackupLastSuccess/")
        + QString::fromLatin1(scheduleHash);
    const QDateTime lastSuccessful = QSettings().value(settingsKey).toDateTime();
    if (!Asteria::isScheduledHistoryBackupDue(lastSuccessful, nowUtc))
        return;

    const QString accountToken = QString::fromLatin1(accountHash.left(16));
    const QString timestamp = nowUtc.toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'"));
    const QString fileName = QStringLiteral("asteria-history-%1-%2.jsonl")
                                 .arg(accountToken, timestamp);
    const QString destination = QDir(canonicalDirectory).filePath(fileName);

    m_historyBackupInProgress = true;
    auto *watcher = new QFutureWatcher<HistoryBackupResult>(this);
    connect(watcher, &QFutureWatcher<HistoryBackupResult>::finished,
            this, [this, watcher, settingsKey] {
                const HistoryBackupResult result = watcher->result();
                watcher->deleteLater();
                m_historyBackupInProgress = false;
                if (!result.success) {
                    setStatus(tr("Scheduled history backup failed: %1").arg(result.error));
                    return;
                }

                QSettings().setValue(settingsKey, result.completedAtUtc);
                const QString suffix = result.cleanupWarning.isEmpty()
                    ? QString()
                    : tr("; backup rotation warning: %1").arg(result.cleanupWarning);
                setStatus(tr("Scheduled history backup created: %1%2")
                              .arg(QFileInfo(result.filePath).fileName(), suffix));
            });

    watcher->setFuture(QtConcurrent::run(
        [canonicalDirectory, accountJid, destination, accountToken] {
            HistoryBackupResult result;
            result.filePath = destination;

            const QFileInfo backupDirectoryInfo(canonicalDirectory);
            if (!backupDirectoryInfo.exists() || !backupDirectoryInfo.isDir()
                || !backupDirectoryInfo.isWritable()) {
                result.error = QStringLiteral("The selected backup folder is unavailable or not writable");
                return result;
            }

            ChatHistoryStore backupStore;
            if (!backupStore.openDefault(&result.error))
                return result;
            if (!backupStore.exportMessages(accountJid, destination, &result.error))
                return result;
            backupStore.close();

            QDir backupDirectory(canonicalDirectory);
            const QStringList previousBackups = backupDirectory.entryList(
                {QStringLiteral("asteria-history-%1-*.jsonl").arg(accountToken)},
                QDir::Files, QDir::Name);
            const int excess = previousBackups.size()
                - Asteria::ScheduledHistoryBackupRetentionCount;
            QStringList failedRemovals;
            for (int i = 0; i < excess; ++i) {
                if (!QFile::remove(backupDirectory.filePath(previousBackups.at(i))))
                    failedRemovals.append(previousBackups.at(i));
            }
            if (!failedRemovals.isEmpty())
                result.cleanupWarning = failedRemovals.join(QStringLiteral(", "));

            result.completedAtUtc = QDateTime::currentDateTimeUtc();
            result.success = true;
            return result;
        }));
}

bool ChatController::exportHistory(const QUrl &destination)
{
    if (m_ownJid.isEmpty() || !m_historyStore.isOpen()) {
        setStatus(tr("Connect an account before exporting its local history"));
        return false;
    }
    if (!destination.isLocalFile() || destination.toLocalFile().isEmpty()) {
        setStatus(tr("Choose a local file for the history export"));
        return false;
    }

    QString error;
    if (!m_historyStore.exportMessages(m_ownJid, destination.toLocalFile(), &error)) {
        setStatus(tr("Could not export local history: %1").arg(error));
        return false;
    }
    setStatus(tr("Local history exported successfully"));
    return true;
}

bool ChatController::importHistory(const QUrl &source)
{
    if (m_ownJid.isEmpty() || !m_historyStore.isOpen()) {
        setStatus(tr("Connect the target account before importing its local history"));
        return false;
    }
    if (!source.isLocalFile() || source.toLocalFile().isEmpty()) {
        setStatus(tr("Choose a local JSON Lines history export"));
        return false;
    }

    QString error;
    int imported = 0;
    int duplicates = 0;
    if (!m_historyStore.importMessages(m_ownJid, source.toLocalFile(),
                                       &imported, &duplicates, &error)) {
        setStatus(tr("Could not import local history: %1").arg(error));
        return false;
    }

    clearLocalHistorySearch();
    if (m_historyContextActive) {
        m_historyContextActive = false;
        emit historyContextChanged();
    }
    m_messages.clearAll();
    if (!m_selectedPeer.isEmpty())
        restoreLocalHistory(m_selectedPeer);

    setStatus(tr("Imported %1 messages; skipped %2 duplicates")
                  .arg(imported).arg(duplicates));
    return true;
}

void ChatController::setConnected(bool connected)
{
    if (m_connected == connected)
        return;
    const bool wasCarbonEnabled = carbonEnabled();
    m_connected = connected;
    if (!connected)
        m_messageCorrectionsInFlight.clear();
    emit connectedChanged();
    emit omemoDevicesChanged();
    if (wasCarbonEnabled != carbonEnabled())
        emit carbonEnabledChanged();
}

void ChatController::setConnecting(bool connecting)
{
    if (m_connecting == connecting)
        return;
    m_connecting = connecting;
    emit connectingChanged();
}

void ChatController::setHistoryLoading(bool loading)
{
    if (m_historyLoading == loading)
        return;
    m_historyLoading = loading;
    emit historyLoadingChanged();
}

void ChatController::setHistoryHasMore(bool hasMore)
{
    if (m_historyHasMore == hasMore)
        return;
    m_historyHasMore = hasMore;
    emit historyHasMoreChanged();
}


void ChatController::setUploading(bool uploading)
{
    if (m_uploading == uploading)
        return;
    m_uploading = uploading;
    emit uploadingChanged();
}

void ChatController::setUploadProgress(qreal progress)
{
    const qreal bounded = qBound<qreal>(0.0, progress, 1.0);
    if (qFuzzyCompare(m_uploadProgress + 1.0, bounded + 1.0))
        return;
    m_uploadProgress = bounded;
    emit uploadProgressChanged();
}

void ChatController::setDownloading(bool downloading)
{
    if (m_downloading == downloading)
        return;
    m_downloading = downloading;
    emit downloadingChanged();
}

void ChatController::setDownloadProgress(qreal progress)
{
    const qreal bounded = qBound<qreal>(0.0, progress, 1.0);
    if (qFuzzyCompare(m_downloadProgress + 1.0, bounded + 1.0))
        return;
    m_downloadProgress = bounded;
    emit downloadProgressChanged();
}

void ChatController::setSelectedIsRoom(bool isRoom)
{
    if (m_selectedIsRoom != isRoom) {
        m_selectedIsRoom = isRoom;
        emit selectedIsRoomChanged();
        emit selectedChatEncryptionPolicyChanged();
        emit omemoDevicesChanged();
    }
    if (!isRoom) {
        setRoomParticipants({});
        setRoomDetails({}, {}, false, false);
    } else {
        refreshRoomState();
    }
}

void ChatController::setRoomParticipants(QVariantList participants)
{
    if (m_roomParticipants == participants)
        return;
    m_roomParticipants = std::move(participants);
    emit roomParticipantsChanged();
}

void ChatController::setRoomDetails(const QString &subject, const QString &nickname,
                                    bool canChangeSubject, bool canSetRoles)
{
    if (m_roomSubject == subject && m_roomNickname == nickname
        && m_canChangeRoomSubject == canChangeSubject && m_canSetRoomRoles == canSetRoles)
        return;
    m_roomSubject = subject;
    m_roomNickname = nickname;
    m_canChangeRoomSubject = canChangeSubject;
    m_canSetRoomRoles = canSetRoles;
    emit roomDetailsChanged();
}

void ChatController::connectAccount(const QString &jid, const QString &password,
                                   const QString &vaultPassphrase,
                                   const QString &vaultPassphraseConfirmation)
{
    ++m_sessionGeneration;
    m_archiveAutoFetchPolicy.reset();
    const quint64 connectionRequest = ++m_accountConnectionRequest;
    const QString cleanJid = jid.trimmed();
    if (cleanJid.isEmpty() || password.isEmpty()) {
        setStatus(tr("Enter both a JID and a password"));
        return;
    }
    if (m_rememberAccountPassword
        && m_credentialProvider == QStringLiteral("passphrase-vault")) {
        const QByteArray encodedPassphrase = vaultPassphrase.toUtf8();
        if (encodedPassphrase.size() < 12) {
            setStatus(tr("Use a vault passphrase containing at least 12 bytes"));
            return;
        }
        if (!credentialVaultExists() && vaultPassphrase != vaultPassphraseConfirmation) {
            setStatus(tr("The new vault passphrases do not match"));
            return;
        }
    }
#if ASTERIA_WITH_QXMPP
    clearLocalHistorySearch();
    if (m_historyContextActive) {
        m_historyContextActive = false;
        emit historyContextChanged();
    }

    const QString nextOwnJid = cleanJid.section(u'/', 0, 0);
    if (m_lastAccountJid != nextOwnJid) {
        m_lastAccountJid = nextOwnJid;
        QSettings().setValue(QStringLiteral("accounts/lastJid"), m_lastAccountJid);
        emit lastAccountJidChanged();
        emit knownAccountJidsChanged();
    }
    clearPendingAccountPassword();
    m_pendingCredentialRemember = m_rememberAccountPassword
        && m_credentialProvider != QStringLiteral("disabled");
    if (m_pendingCredentialRemember) {
        m_pendingCredentialJid = nextOwnJid;
        m_pendingCredentialPassword = password;
        m_pendingCredentialProvider = m_credentialProvider;
        m_pendingCredentialCollectionPath = m_secretServiceCollectionPath;
        if (m_credentialProvider == QStringLiteral("passphrase-vault"))
            m_pendingCredentialPassphrase = vaultPassphrase;
    }
    if (m_ownJid != nextOwnJid) {
        m_messageRetryTimer.stop();
        m_pendingAutomaticRetries.clear();
        m_automaticRetryDueMs.clear();
        m_automaticRetryAttempts.clear();
        clearReplyTarget();
        m_knownRoomJids.clear();
        m_ownPresenceStatus = QStringLiteral("online");
        m_ownPresenceText.clear();
        emit ownPresenceChanged();
    }
    m_ownJid = nextOwnJid;
    emit ownJidChanged();
    emit selectedChatEncryptionPolicyChanged();
    ++m_historyRequestSerial;
    m_contacts.clear();
    m_contactPresence.clear();
    m_contactSubscriptions.clear();
    m_subscriptionRequests.clear();
    emit contactPresenceChanged();
    emit contactSubscriptionsChanged();
    emit subscriptionRequestsChanged();
    m_joinedRooms.clear();
    m_roomNicknames.clear();
    m_archiveBeforeCursor.clear();
    m_archiveHasMoreByPeer.clear();
    m_archiveStartByPeer.clear();
    m_archiveEndByPeer.clear();
    emit archiveDateFiltersChanged();
    setHistoryHasMore(false);
    setHistoryLoading(false);
    m_messages.clearAll();
    if (!m_selectedPeer.isEmpty())
        restoreLocalHistory(m_selectedPeer);
    emit contactsChanged();
    setConnecting(true);
    setConnected(false);
    setOmemoReady(false);
    setStatus(tr("Preparing protected OMEMO storage for %1…").arg(m_ownJid));

    QXmppPresence initialPresence(QXmppPresence::Available);
    initialPresence.setAvailableStatusType(
        parseAvailabilityStatus(m_ownPresenceStatus).value_or(QXmppPresence::Online));
    initialPresence.setStatusText(m_ownPresenceText);
    QXmppConfiguration configuration;
    configuration.setJid(cleanJid);
    configuration.setPassword(password);
    configuration.setAutoReconnectionEnabled(m_automaticReconnectEnabled);

    auto connectWithoutOmemo = [this, connectionRequest, configuration, initialPresence] {
        if (connectionRequest != m_accountConnectionRequest || !m_client)
            return;
        const QString failureReason = m_omemoFailureReason;
        clearOmemoExtensions();
        m_omemoStorageFailed = true;
        m_omemoFailureReason = failureReason.isEmpty()
            ? tr("Protected OMEMO storage could not be prepared")
            : failureReason;
        setOmemoReady(false);
        setStatus(tr("Connecting without OMEMO; direct messages will remain blocked: %1")
                      .arg(m_omemoFailureReason));
        m_client->connectToServer(configuration, initialPresence);
    };

#if ASTERIA_WITH_QXMPP_OMEMO
    QPointer<ChatController> guard(this);
    const auto storageErrorHandler = [guard, connectionRequest](const QString &message) {
        if (!guard)
            return;
        QMetaObject::invokeMethod(guard.data(), [guard, connectionRequest, message] {
            if (!guard || connectionRequest != guard->m_accountConnectionRequest)
                return;
            guard->m_omemoStorageFailed = true;
            guard->m_omemoFailureReason = message;
            guard->setOmemoReady(false);
            if (guard->m_client)
                guard->m_client->setEncryptionExtension(nullptr);
            guard->setStatus(guard->tr(
                "OMEMO storage failed; direct messages are blocked: %1").arg(message));
        }, Qt::QueuedConnection);
    };

    auto prepareAndConnect = [this, connectionRequest, nextOwnJid,
                              configuration, initialPresence,
                              storageErrorHandler, connectWithoutOmemo] {
        if (connectionRequest != m_accountConnectionRequest || !m_client)
            return;

        clearOmemoExtensions();
        setStatus(tr("Unlocking protected OMEMO storage for %1…").arg(nextOwnJid));
        auto *watcher = new QFutureWatcher<OmemoPreparationResult>(this);
        connect(watcher, &QFutureWatcher<OmemoPreparationResult>::finished,
                this, [this, watcher, connectionRequest, configuration,
                       initialPresence, storageErrorHandler, connectWithoutOmemo] {
            const OmemoPreparationResult result = watcher->result();
            watcher->deleteLater();
            if (connectionRequest != m_accountConnectionRequest || !m_client)
                return;
            if (!result.success || !result.dataStorage || !result.trustStorage) {
                m_omemoFailureReason = result.error.isEmpty()
                    ? tr("The protected OMEMO stores could not be opened")
                    : result.error;
                connectWithoutOmemo();
                return;
            }

            m_omemoStorage = result.dataStorage;
            m_omemoTrustStorage = result.trustStorage;
            if (!m_pubSubManager) {
                m_pubSubManager = m_client->findExtension<QXmppPubSubManager>();
                if (!m_pubSubManager)
                    m_pubSubManager = m_client->addNewExtension<QXmppPubSubManager>();
            }
            m_atmManager = m_client->addNewExtension<QXmppAtmManager>(
                m_omemoTrustStorage.get());
            m_omemoManager = m_client->addNewExtension<QXmppOmemoManager>(
                m_omemoStorage.get());
            if (!m_pubSubManager || !m_atmManager || !m_omemoManager) {
                m_omemoFailureReason = tr("QXmpp could not register the required OMEMO managers");
                connectWithoutOmemo();
                return;
            }

            connect(m_omemoManager, &QXmppOmemoManager::deviceAdded, this,
                    [this](const QString &jid, quint32) { refreshOmemoDevicesIfSelected(jid); });
            connect(m_omemoManager, &QXmppOmemoManager::deviceChanged, this,
                    [this](const QString &jid, quint32) { refreshOmemoDevicesIfSelected(jid); });
            connect(m_omemoManager, &QXmppOmemoManager::deviceRemoved, this,
                    [this](const QString &jid, quint32) { refreshOmemoDevicesIfSelected(jid); });
            connect(m_omemoManager, &QXmppOmemoManager::devicesRemoved, this,
                    [this](const QString &jid) { refreshOmemoDevicesIfSelected(jid); });
            connect(m_omemoManager, &QXmppOmemoManager::trustLevelsChanged, this,
                    [this](const QMultiHash<QString, QByteArray> &modifiedKeys) {
                bool selectedPeerChanged = false;
                for (const QString &peer : modifiedKeys.uniqueKeys()) {
                    invalidateOmemoDeviceReadiness(peer);
                    selectedPeerChanged = selectedPeerChanged || peer == m_selectedPeer;
                }
                if (selectedPeerChanged)
                    refreshOmemoDevicesIfSelected(m_selectedPeer);
                else
                    flushQueuedMessages();
            });
            connect(m_omemoManager, &QXmppOmemoManager::allDevicesRemoved, this, [this] {
                m_omemoDeviceReadiness.reset();
                if (!m_selectedPeer.isEmpty())
                    refreshOmemoDevicesIfSelected(m_selectedPeer);
                else
                    flushQueuedMessages();
            });

            m_client->setEncryptionExtension(m_omemoManager);
            m_omemoNeedsSetup = result.needsSetup;
            if (m_omemoNeedsSetup) {
                setOmemoReady(false);
                setStatus(tr("New OMEMO identity prepared; connecting before device setup…"));
                m_client->connectToServer(configuration, initialPresence);
                return;
            }
            m_omemoManager->load().then(
                this, [this, connectionRequest, configuration, initialPresence,
                       connectWithoutOmemo](bool loaded) {
                    if (connectionRequest != m_accountConnectionRequest || !m_client)
                        return;
                    const QString dataError = m_omemoStorage
                        ? m_omemoStorage->lastError() : tr("The OMEMO record store is unavailable");
                    const QString trustError = m_omemoTrustStorage
                        ? m_omemoTrustStorage->lastError() : tr("The OMEMO trust store is unavailable");
                    if (m_omemoStorageFailed || !dataError.isEmpty() || !trustError.isEmpty()) {
                        m_omemoFailureReason = !dataError.isEmpty() ? dataError : trustError;
                        connectWithoutOmemo();
                        return;
                    }

                    if (!loaded) {
                        // Existing local OMEMO state was expected to load.
                        // Treat failure as corruption or a lifecycle problem,
                        // never as permission to replace the current identity.
                        m_omemoFailureReason = tr(
                            "Existing OMEMO state could not be loaded; refusing to initialise a replacement identity");
                        connectWithoutOmemo();
                        return;
                    }

                    m_omemoManager->setSecurityPolicy(QXmpp::Toakafa).then(
                        this, [this, connectionRequest, configuration,
                               initialPresence, connectWithoutOmemo]() {
                            if (connectionRequest != m_accountConnectionRequest || !m_client)
                                return;
                            const QString dataError = m_omemoStorage
                                ? m_omemoStorage->lastError() : tr("The OMEMO record store is unavailable");
                            const QString trustError = m_omemoTrustStorage
                                ? m_omemoTrustStorage->lastError() : tr("The OMEMO trust store is unavailable");
                            if (m_omemoStorageFailed || !dataError.isEmpty() || !trustError.isEmpty()) {
                                m_omemoFailureReason = !dataError.isEmpty() ? dataError : trustError;
                                connectWithoutOmemo();
                                return;
                            }
                            setOmemoReady(true);
                            setStatus(tr("OMEMO keys and trust state loaded; connecting…"));
                            m_client->connectToServer(configuration, initialPresence);
                        });
                });
        });
        watcher->setFuture(QtConcurrent::run(
            [nextOwnJid, storageErrorHandler] {
                return prepareOmemoStorage(nextOwnJid, storageErrorHandler);
            }));
    };
#else
    auto prepareAndConnect = [this, connectionRequest, configuration, initialPresence] {
        if (connectionRequest != m_accountConnectionRequest || !m_client)
            return;
        m_omemoFailureReason = tr("This build does not include QXmpp OMEMO");
        m_omemoStorageFailed = true;
        setOmemoReady(false);
        m_client->connectToServer(configuration, initialPresence);
    };
#endif

    if (m_client->state() == QXmppClient::DisconnectedState) {
        prepareAndConnect();
    } else {
        connect(m_client, &QXmppClient::disconnected, this,
                [prepareAndConnect] { prepareAndConnect(); },
                Qt::SingleShotConnection);
        disconnectFromServerAfterOmemoUnsubscribe(connectionRequest);
    }
#else
    Q_UNUSED(password)
    Q_UNUSED(vaultPassphrase)
    Q_UNUSED(vaultPassphraseConfirmation)
    setStatus(tr("QXmpp was not found at build time. Install QXmpp and rebuild."));
#endif
}
void ChatController::setAutomaticReconnectEnabled(bool enabled)
{
    if (m_automaticReconnectEnabled == enabled)
        return;
    m_automaticReconnectEnabled = enabled;
    QSettings settings;
    Asteria::storeAutomaticReconnectPreference(settings, enabled);
    emit automaticReconnectEnabledChanged();
}

QStringList ChatController::knownAccountJids() const
{
    QStringList accounts = m_historyStore.accountJids();
    const QString lastAccount = bareAccountJid(m_lastAccountJid);
    if (!lastAccount.isEmpty() && !accounts.contains(lastAccount))
        accounts.append(lastAccount);
    accounts.removeDuplicates();
    accounts.sort(Qt::CaseSensitive);
    return accounts;
}

int ChatController::knownAccountCount() const
{
    return knownAccountJids().size();
}

bool ChatController::credentialVaultExists() const
{
    const QString path = credentialVaultFilePath();
    return !path.isEmpty() && QFileInfo::exists(path);
}

void ChatController::setCredentialProvider(const QString &provider)
{
    const bool valid = provider == QStringLiteral("disabled")
        || provider == QStringLiteral("passphrase-vault")
        || (provider == QStringLiteral("system-keyring") && systemKeyringSupported());
    if (!valid) {
        setStatus(tr("That credential provider is not available in this build"));
        return;
    }
    if (m_credentialProvider == provider) {
        if (m_credentialProviderChoiceRequired) {
            m_credentialProviderChoiceRequired = false;
            QSettings().setValue(QStringLiteral("security/credentialProvider"), provider);
            emit credentialProviderChanged();
        }
        return;
    }

    m_rememberedPasswordLookupEpoch.invalidate();
    clearPendingAccountPassword();
    m_credentialProvider = provider;
    m_credentialProviderChoiceRequired = false;
    QSettings().setValue(QStringLiteral("security/credentialProvider"), provider);
    if (provider == QStringLiteral("disabled") && m_rememberAccountPassword) {
        m_rememberAccountPassword = false;
        QSettings().setValue(QStringLiteral("security/rememberAccountPassword"), false);
        emit rememberAccountPasswordChanged();
    }
    emit credentialProviderChanged();
    if (provider == QStringLiteral("system-keyring"))
        refreshSecretServiceCollections();
}

void ChatController::refreshSecretServiceCollections()
{
    if (!systemKeyringSupported()) {
        m_secretServiceCollections = {
            QVariantMap{
                {QStringLiteral("label"), tr("Default collection")},
                {QStringLiteral("objectPath"), QString()},
                {QStringLiteral("locked"), false},
                {QStringLiteral("unavailable"), false}
            }
        };
        m_secretServiceCollectionsLoading = false;
        emit secretServiceCollectionsChanged();
        return;
    }

    const quint64 request = ++m_secretServiceCollectionsRequest;
    m_secretServiceCollectionsLoading = true;
    emit secretServiceCollectionsChanged();

    auto *watcher = new QFutureWatcher<QPair<QVariantList, QString>>(this);
    connect(watcher, &QFutureWatcher<QPair<QVariantList, QString>>::finished,
            this, [this, watcher, request] {
        const auto result = watcher->result();
        watcher->deleteLater();
        if (request != m_secretServiceCollectionsRequest)
            return;

        m_secretServiceCollectionsLoading = false;
        m_secretServiceCollections = result.first;

        bool selectedPathFound = m_secretServiceCollectionPath.isEmpty();
        for (const QVariant &entry : std::as_const(m_secretServiceCollections)) {
            if (entry.toMap().value(QStringLiteral("objectPath")).toString()
                == m_secretServiceCollectionPath) {
                selectedPathFound = true;
                break;
            }
        }
        if (!selectedPathFound) {
            m_secretServiceCollections.append(QVariantMap{
                {QStringLiteral("label"),
                 tr("Unavailable collection (%1)").arg(m_secretServiceCollectionPath)},
                {QStringLiteral("objectPath"), m_secretServiceCollectionPath},
                {QStringLiteral("locked"), true},
                {QStringLiteral("unavailable"), true}
            });
        }

        if (!result.second.isEmpty())
            setStatus(tr("Could not list Secret Service collections: %1").arg(result.second));
        emit secretServiceCollectionsChanged();
    });

    watcher->setFuture(QtConcurrent::run([] {
        QVariantList entries;
        entries.append(QVariantMap{
            {QStringLiteral("label"),
             QCoreApplication::translate("ChatController", "Default collection")},
            {QStringLiteral("objectPath"), QString()},
            {QStringLiteral("locked"), false},
            {QStringLiteral("unavailable"), false}
        });

        QString error;
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
        const auto collections = SecretServiceStore::availableCollections(&error);
        for (const auto &collection : collections) {
            QString label = collection.label;
            if (collection.locked)
                label += QCoreApplication::translate("ChatController", " (locked)");
            entries.append(QVariantMap{
                {QStringLiteral("label"), label},
                {QStringLiteral("objectPath"), collection.objectPath},
                {QStringLiteral("locked"), collection.locked},
                {QStringLiteral("unavailable"), false}
            });
        }
#endif
        return qMakePair(entries, error);
    }));
}

void ChatController::setSecretServiceCollectionPath(const QString &objectPath)
{
    if (m_secretServiceCollectionPath == objectPath)
        return;

    const bool available = std::any_of(
        m_secretServiceCollections.cbegin(), m_secretServiceCollections.cend(),
        [&objectPath](const QVariant &entry) {
            return entry.toMap().value(QStringLiteral("objectPath")).toString() == objectPath;
        });
    if (!available) {
        setStatus(tr("That Secret Service collection is not in the current list. Refresh the list and try again."));
        return;
    }

    m_rememberedPasswordLookupEpoch.invalidate();
    m_secretServiceCollectionPath = objectPath;
    QSettings().setValue(QStringLiteral("security/secretServiceCollectionPath"), objectPath);
    emit secretServiceCollectionPathChanged();
}

void ChatController::setRememberAccountPassword(bool enabled)
{
    if (enabled && m_credentialProvider == QStringLiteral("disabled")) {
        setStatus(tr("Choose a credential provider before enabling password saving"));
        enabled = false;
    }
    if (m_rememberAccountPassword == enabled)
        return;
    m_rememberAccountPassword = enabled;
    QSettings().setValue(QStringLiteral("security/rememberAccountPassword"), enabled);
    if (!enabled) {
        m_rememberedPasswordLookupEpoch.invalidate();
        clearPendingAccountPassword();
    }
    emit rememberAccountPasswordChanged();
}

void ChatController::requestRememberedPassword(const QString &jid,
                                               const QString &unlockCredential)
{
    const quint64 requestEpoch = m_rememberedPasswordLookupEpoch.begin();
    const QString account = bareAccountJid(jid);
    if (account.isEmpty()) {
        emit rememberedPasswordRetrieved(account, {}, false,
                                         tr("Enter a valid account JID first"));
        return;
    }
    const QString provider = m_credentialProvider;
    const QString collectionObjectPath = m_secretServiceCollectionPath;
    if (provider == QStringLiteral("disabled")) {
        emit rememberedPasswordRetrieved(account, {}, false,
                                         tr("Account password storage is disabled"));
        return;
    }

    auto unlockBytes = std::make_shared<SecureSecretBytes>();
    unlockBytes->value = unlockCredential.toUtf8();
    if (provider == QStringLiteral("passphrase-vault") && unlockBytes->value.size() < 12) {
        emit rememberedPasswordRetrieved(account, {}, false,
                                         tr("Enter the vault passphrase to load the saved password"));
        return;
    }

    auto *watcher = new QFutureWatcher<SecretTaskResult>(this);
    connect(watcher, &QFutureWatcher<SecretTaskResult>::finished, this,
            [this, watcher, account, requestEpoch] {
                SecretTaskResult result = watcher->result();
                watcher->deleteLater();
                if (!m_rememberedPasswordLookupEpoch.isCurrent(requestEpoch)) {
                    wipeQString(&result.password);
                    return;
                }
                emit rememberedPasswordRetrieved(account, result.password,
                                                 result.found, result.error);
                wipeQString(&result.password);
                if (!result.error.isEmpty())
                    setStatus(tr("Could not retrieve a saved password: %1").arg(result.error));
            });
    watcher->setFuture(QtConcurrent::run([provider, account, unlockBytes, collectionObjectPath] {
        SecretTaskResult result;
        result.accountJid = account;
        QByteArray secret;
        bool found = false;
        QString error;
        result.success = loadAccountPassword(
            provider, account, QByteArrayView(unlockBytes->value),
            &secret, &found, &error, collectionObjectPath);
        result.found = result.success && found;
        if (result.found)
            result.password = QString::fromUtf8(secret);
        if (!secret.isEmpty())
            sodium_memzero(secret.data(), static_cast<size_t>(secret.size()));
        result.error = result.success ? QString() : error;
        return result;
    }));
}

void ChatController::invalidateRememberedPasswordLookup()
{
    m_rememberedPasswordLookupEpoch.invalidate();
}

void ChatController::forgetRememberedPassword(const QString &jid,
                                              const QString &unlockCredential)
{
    m_rememberedPasswordLookupEpoch.invalidate();
    const QString account = bareAccountJid(jid);
    if (account.isEmpty()) {
        emit secretStorageOperationFinished(QStringLiteral("forget"), account, false,
                                            tr("Enter a valid account JID first"));
        return;
    }
    const QString provider = m_credentialProvider;
    const QString collectionObjectPath = m_secretServiceCollectionPath;
    if (provider == QStringLiteral("disabled")) {
        emit secretStorageOperationFinished(QStringLiteral("forget"), account, false,
                                            tr("Account password storage is disabled"));
        return;
    }

    auto unlockBytes = std::make_shared<SecureSecretBytes>();
    unlockBytes->value = unlockCredential.toUtf8();
    if (provider == QStringLiteral("passphrase-vault") && unlockBytes->value.size() < 12) {
        emit secretStorageOperationFinished(QStringLiteral("forget"), account, false,
                                            tr("Enter the vault passphrase to forget the saved password"));
        return;
    }

    auto *watcher = new QFutureWatcher<SecretTaskResult>(this);
    connect(watcher, &QFutureWatcher<SecretTaskResult>::finished, this,
            [this, watcher, account] {
                const SecretTaskResult result = watcher->result();
                watcher->deleteLater();
                emit secretStorageOperationFinished(QStringLiteral("forget"), account,
                                                    result.success, result.error);
                if (result.success)
                    setStatus(tr("Saved account password removed"));
                else
                    setStatus(tr("Could not remove the saved password: %1").arg(result.error));
            });
    watcher->setFuture(QtConcurrent::run([provider, account, unlockBytes, collectionObjectPath] {
        SecretTaskResult result;
        result.accountJid = account;
        QString error;
        result.success = removeAccountPassword(
            provider, account, QByteArrayView(unlockBytes->value), &error,
            collectionObjectPath);
        result.error = result.success ? QString() : error;
        return result;
    }));
}

void ChatController::migrateRememberedAccountPasswords(
    const QString &sourceVaultPassphrase,
    const QString &targetVaultPassphrase,
    const QString &targetVaultConfirmation)
{
    const auto reportFailure = [this](const QString &message) {
        emit secretStorageOperationFinished(QStringLiteral("migrate"), {}, false, message);
        setStatus(message);
    };

    if (!m_connected || m_ownJid.isEmpty()) {
        reportFailure(tr("Connect an account before migrating saved passwords"));
        return;
    }
    if (!m_rememberAccountPassword) {
        reportFailure(tr("Enable password saving before migrating saved credentials"));
        return;
    }

    const QString sourceProvider = m_credentialProvider;
    const QString targetProvider = sourceProvider == QStringLiteral("system-keyring")
        ? QStringLiteral("passphrase-vault")
        : sourceProvider == QStringLiteral("passphrase-vault")
            ? QStringLiteral("system-keyring") : QString();
    if (targetProvider.isEmpty() || !systemKeyringSupported()) {
        reportFailure(tr("Credential migration between these providers is unavailable in this build"));
        return;
    }

    const bool sourceUsesVault = sourceProvider == QStringLiteral("passphrase-vault");
    const bool targetUsesVault = targetProvider == QStringLiteral("passphrase-vault");
    auto sourceBytes = std::make_shared<SecureSecretBytes>();
    auto targetBytes = std::make_shared<SecureSecretBytes>();
    sourceBytes->value = sourceVaultPassphrase.toUtf8();
    targetBytes->value = targetVaultPassphrase.toUtf8();

    if (sourceUsesVault && sourceBytes->value.size() < 12) {
        reportFailure(tr("Enter the current vault passphrase to migrate saved passwords"));
        return;
    }
    if (targetUsesVault && targetBytes->value.size() < 12) {
        reportFailure(tr("Use a destination vault passphrase containing at least 12 bytes"));
        return;
    }
    if (targetUsesVault && !credentialVaultExists()
        && targetVaultPassphrase != targetVaultConfirmation) {
        reportFailure(tr("The destination vault passphrases do not match"));
        return;
    }

    const QStringList accounts = knownAccountJids();
    if (accounts.isEmpty()) {
        reportFailure(tr("There are no known accounts to migrate"));
        return;
    }
    const QString collectionObjectPath = m_secretServiceCollectionPath;
    auto *watcher = new QFutureWatcher<SecretTaskResult>(this);
    connect(watcher, &QFutureWatcher<SecretTaskResult>::finished, this,
            [this, watcher, targetProvider] {
                const SecretTaskResult result = watcher->result();
                watcher->deleteLater();
                if (result.success) {
                    m_credentialProvider = targetProvider;
                    QSettings().setValue(QStringLiteral("security/credentialProvider"),
                                         targetProvider);
                    emit credentialProviderChanged();
                    setStatus(tr("Migrated %1 saved account passwords successfully")
                                  .arg(result.migratedCount));
                } else {
                    setStatus(tr("Could not migrate saved account passwords: %1")
                                  .arg(result.error));
                }
                emit secretStorageOperationFinished(QStringLiteral("migrate"), {},
                                                    result.success, result.error);
            });
    watcher->setFuture(QtConcurrent::run(
        [sourceProvider, targetProvider, accounts, sourceBytes, targetBytes,
         collectionObjectPath] {
            SecretTaskResult result;
            int migratedCount = 0;
            QString error;
            const SecretMigrationOutcome outcome = migrateAccountPasswordsBetweenProviders(
                sourceProvider, targetProvider, accounts,
                QByteArrayView(sourceBytes->value),
                QByteArrayView(targetBytes->value), &migratedCount,
                &error, collectionObjectPath);
            result.success = outcome == SecretMigrationOutcome::Migrated;
            result.migratedCount = migratedCount;
            result.error = result.success ? QString() : error;
            return result;
        }));
}

void ChatController::changeCredentialVaultPassphrase(
    const QString &currentPassphrase,
    const QString &newPassphrase,
    const QString &confirmation)
{
    const auto reportFailure = [this](const QString &error) {
        emit secretStorageOperationFinished(QStringLiteral("change-passphrase"), {},
                                            false, error);
        setStatus(error);
    };

    if (m_credentialProvider != QStringLiteral("passphrase-vault")) {
        reportFailure(tr("Select the passphrase-encrypted vault before changing its passphrase"));
        return;
    }
    if (!credentialVaultExists()) {
        reportFailure(tr("No encrypted credential vault exists yet"));
        return;
    }

    auto currentBytes = std::make_shared<SecureSecretBytes>();
    auto newBytes = std::make_shared<SecureSecretBytes>();
    currentBytes->value = currentPassphrase.toUtf8();
    newBytes->value = newPassphrase.toUtf8();

    if (newBytes->value.size() < 12) {
        reportFailure(tr("Use a new vault passphrase containing at least 12 bytes"));
        return;
    }
    if (newPassphrase != confirmation) {
        reportFailure(tr("The new vault passphrases do not match"));
        return;
    }
    if (currentPassphrase == newPassphrase) {
        reportFailure(tr("Choose a new passphrase different from the current one"));
        return;
    }

    auto *watcher = new QFutureWatcher<SecretTaskResult>(this);
    connect(watcher, &QFutureWatcher<SecretTaskResult>::finished, this,
            [this, watcher] {
                const SecretTaskResult result = watcher->result();
                watcher->deleteLater();
                emit secretStorageOperationFinished(QStringLiteral("change-passphrase"), {},
                                                    result.success, result.error);
                if (result.success)
                    setStatus(tr("The credential vault passphrase was changed"));
                else
                    setStatus(tr("Could not change the credential vault passphrase: %1")
                                  .arg(result.error));
            });
    watcher->setFuture(QtConcurrent::run([currentBytes, newBytes] {
        SecretTaskResult result;
        QString error;
        QMutexLocker locker(&credentialVaultMutex);
        const QString path = credentialVaultFilePath();
        if (path.isEmpty()) {
            error = QStringLiteral("The application data directory is unavailable");
        } else if (!ensureCredentialVaultDirectory(path, &error)) {
            // Keep the directory-creation error.
        } else {
            CredentialVaultFileLock fileLock(path);
            if (!fileLock.isLocked()) {
                error = fileLock.errorString();
            } else if (!QFileInfo::exists(path)) {
                error = QStringLiteral("The encrypted credential vault does not exist");
            } else {
                FileSecretStore store(path);
                result.success = store.changePassphrase(
                    QByteArrayView(currentBytes->value),
                    QByteArrayView(newBytes->value), &error);
            }
        }
        result.error = result.success ? QString() : error;
        return result;
    }));
}

void ChatController::persistPendingAccountPassword()
{
    if (!m_pendingCredentialRemember || m_pendingCredentialJid.isEmpty()
        || m_pendingCredentialPassword.isEmpty() || m_pendingCredentialProvider.isEmpty()) {
        clearPendingAccountPassword();
        return;
    }

    const QString account = m_pendingCredentialJid;
    const QString provider = m_pendingCredentialProvider;
    const QString collectionObjectPath = m_pendingCredentialCollectionPath;
    auto passwordBytes = std::make_shared<SecureSecretBytes>();
    auto unlockBytes = std::make_shared<SecureSecretBytes>();
    passwordBytes->value = m_pendingCredentialPassword.toUtf8();
    unlockBytes->value = m_pendingCredentialPassphrase.toUtf8();
    clearPendingAccountPassword();

    auto *watcher = new QFutureWatcher<SecretTaskResult>(this);
    connect(watcher, &QFutureWatcher<SecretTaskResult>::finished, this,
            [this, watcher, account, provider] {
                const SecretTaskResult result = watcher->result();
                watcher->deleteLater();
                emit secretStorageOperationFinished(QStringLiteral("save"), account,
                                                    result.success, result.error);
                if (result.success) {
                    if (provider == QStringLiteral("system-keyring"))
                        setStatus(tr("Connected; account password saved in the Secret Service provider"));
                    else
                        setStatus(tr("Connected; account password saved in the encrypted vault"));
                    emit credentialProviderChanged();
                } else {
                    setStatus(tr("Connected, but the password could not be saved: %1")
                                  .arg(result.error));
                }
            });
    watcher->setFuture(QtConcurrent::run([provider, account, passwordBytes, unlockBytes, collectionObjectPath] {
        SecretTaskResult result;
        result.accountJid = account;
        QString error;
        result.success = saveAccountPassword(
            provider, account, QByteArrayView(passwordBytes->value),
            QByteArrayView(unlockBytes->value), &error, collectionObjectPath);
        result.error = result.success ? QString() : error;
        return result;
    }));
}

void ChatController::clearPendingAccountPassword()
{
    wipeQString(&m_pendingCredentialPassword);
    wipeQString(&m_pendingCredentialPassphrase);
    m_pendingCredentialJid.clear();
    m_pendingCredentialProvider.clear();
    m_pendingCredentialCollectionPath.clear();
    m_pendingCredentialRemember = false;
}

void ChatController::setOwnPresence(const QString &status, const QString &statusText)
{
#if ASTERIA_WITH_QXMPP
    if (!m_client || !m_client->isConnected()) {
        setStatus(tr("Connect an account before changing your presence"));
        return;
    }

    const QString requested = status.trimmed().toLower();
    const auto type = parseAvailabilityStatus(requested);
    if (!type) {
        setStatus(tr("Choose a valid availability status"));
        return;
    }

    QXmppPresence presence = m_client->clientPresence();
    presence.setType(QXmppPresence::Available);
    presence.setAvailableStatusType(*type);
    presence.setStatusText(statusText.trimmed());
    m_client->setClientPresence(presence);

    if (m_ownPresenceStatus != requested || m_ownPresenceText != statusText.trimmed()) {
        m_ownPresenceStatus = requested;
        m_ownPresenceText = statusText.trimmed();
        emit ownPresenceChanged();
    }
    setStatus(tr("Your presence is now %1").arg(requested));
#else
    Q_UNUSED(status)
    Q_UNUSED(statusText)
    setStatus(tr("Presence support is unavailable in this build"));
#endif
}

void ChatController::requestContactSubscription(const QString &jid)
{
#if ASTERIA_WITH_QXMPP
    const QString bareJid = jid.trimmed().section(u'/', 0, 0);
    if (!bareJid.contains(u'@') || bareJid.contains(u' ')) {
        setStatus(tr("Enter a valid contact JID"));
        return;
    }
    if (bareJid == m_ownJid) {
        setStatus(tr("You cannot request a presence subscription from yourself"));
        return;
    }
    if (!m_client || !m_client->isConnected() || !m_rosterManager) {
        setStatus(tr("Connect an account before requesting a presence subscription"));
        return;
    }

    const QString subscription = m_contactSubscriptions.value(bareJid).toString();
    if (subscription == QStringLiteral("to") || subscription == QStringLiteral("both")) {
        setStatus(tr("You already receive presence from %1").arg(bareJid));
        return;
    }

    if (!m_rosterManager->isRosterReceived()) {
        setStatus(tr("The server roster is still loading; try adding this contact again shortly"));
        return;
    }

    const quint64 generation = m_sessionGeneration;
    setStatus(tr("Adding %1 to the roster…").arg(bareJid));

    const auto requestPresence = [this, bareJid, generation] {
        if (generation != m_sessionGeneration || !m_client || !m_client->isConnected())
            return;
        setStatus(tr("Requesting presence from %1…").arg(bareJid));
        m_rosterManager->subscribeTo(bareJid).then(
            this, [this, bareJid, generation](auto result) {
                if (generation != m_sessionGeneration)
                    return;
                if (const auto *error = std::get_if<QXmppError>(&result)) {
                    setStatus(tr("The roster entry was added, but the presence request failed: %1")
                                  .arg(error->description.simplified().left(256)));
                    refreshRoster();
                    return;
                }
                setStatus(tr("Added %1 to the roster and requested its presence").arg(bareJid));
                refreshRoster();
            });
    };

    if (m_rosterManager->getRosterBareJids().contains(bareJid)) {
        requestPresence();
        return;
    }

    m_rosterManager->addRosterItem(bareJid).then(
        this, [this, bareJid, generation, requestPresence](auto result) {
            if (generation != m_sessionGeneration)
                return;
            if (const auto *error = std::get_if<QXmppError>(&result)) {
                setStatus(tr("Could not add %1 to the roster: %2")
                              .arg(bareJid, error->description.simplified().left(256)));
                return;
            }
            requestPresence();
        });
#else
    Q_UNUSED(jid)
    setStatus(tr("Presence support is unavailable in this build"));
#endif
}

void ChatController::acceptSubscriptionRequest(const QString &jid)
{
#if ASTERIA_WITH_QXMPP
    const QString bareJid = jid.trimmed().section(u'/', 0, 0);
    if (!m_client || !m_client->isConnected() || !m_rosterManager) {
        setStatus(tr("Connect an account before responding to subscription requests"));
        return;
    }
    if (m_rosterManager->acceptSubscription(bareJid)) {
        removeSubscriptionRequest(bareJid);
        refreshRoster();
        setStatus(tr("Accepted the presence subscription request from %1").arg(bareJid));
    } else {
        setStatus(tr("Could not accept the presence subscription request from %1").arg(bareJid));
    }
#else
    Q_UNUSED(jid)
    setStatus(tr("Presence support is unavailable in this build"));
#endif
}

void ChatController::refuseSubscriptionRequest(const QString &jid)
{
#if ASTERIA_WITH_QXMPP
    const QString bareJid = jid.trimmed().section(u'/', 0, 0);
    if (!m_client || !m_client->isConnected() || !m_rosterManager) {
        setStatus(tr("Connect an account before responding to subscription requests"));
        return;
    }
    if (m_rosterManager->refuseSubscription(bareJid)) {
        removeSubscriptionRequest(bareJid);
        setStatus(tr("Refused the presence subscription request from %1").arg(bareJid));
    } else {
        setStatus(tr("Could not refuse the presence subscription request from %1").arg(bareJid));
    }
#else
    Q_UNUSED(jid)
    setStatus(tr("Presence support is unavailable in this build"));
#endif
}

void ChatController::disconnectFromServerAfterOmemoUnsubscribe(quint64 connectionRequest)
{
    if (connectionRequest != m_accountConnectionRequest || !m_client)
        return;

#if ASTERIA_WITH_QXMPP_OMEMO
    if (m_client->isConnected() && m_omemoManager) {
        setStatus(tr("Unsubscribing from OMEMO device lists before disconnecting…"));
        m_omemoManager->unsubscribeFromDeviceLists().then(
            this, [this, connectionRequest](auto results) {
                if (connectionRequest != m_accountConnectionRequest || !m_client)
                    return;

                qsizetype failures = 0;
                QString firstError;
                for (const auto &entry : results) {
                    if (const auto *error = std::get_if<QXmppError>(&entry.result)) {
                        ++failures;
                        if (firstError.isEmpty())
                            firstError = error->description;
                    }
                }
                if (failures > 0) {
                    setStatus(tr("Could not unsubscribe from %1 OMEMO device list(s): %2")
                                  .arg(failures).arg(firstError));
                }
                m_client->disconnectFromServer();
            });
        return;
    }
#endif

    m_client->disconnectFromServer();
}

void ChatController::disconnectAccount()
{
    ++m_sessionGeneration;
    clearOmemoDevices(tr("Disconnected; reconnect to inspect OMEMO devices"));
    const quint64 connectionRequest = ++m_accountConnectionRequest;
    clearPendingAccountPassword();
    setOmemoReady(false);
#if ASTERIA_WITH_QXMPP
    disconnectFromServerAfterOmemoUnsubscribe(connectionRequest);
#endif
}

void ChatController::refreshOmemoDeviceListSubscriptions()
{
#if ASTERIA_WITH_QXMPP_OMEMO
    if (!m_client || !m_client->isConnected() || !m_omemoManager
        || !m_omemoReady || m_omemoStorageFailed
        || !m_rosterManager || !m_rosterManager->isRosterReceived()) {
        return;
    }

    QStringList jids;
    for (const QString &jid : m_rosterManager->getRosterBareJids()) {
        if (jid.isEmpty() || jid == m_ownJid || m_knownRoomJids.contains(jid))
            continue;
        const QString subscription = m_contactSubscriptions.value(jid).toString();
        if (subscription != QStringLiteral("to")
            && subscription != QStringLiteral("both")
            && !m_omemoDeviceListSubscriptions.contains(jid)
            && !m_omemoDeviceListSubscriptionsInFlight.contains(jid)) {
            jids.append(jid);
        }
    }
    jids.removeDuplicates();
    if (jids.isEmpty())
        return;

    for (const QString &jid : jids) {
        m_omemoDeviceListSubscriptionsInFlight.insert(jid);
        m_omemoDeviceListSubscriptionErrors.remove(jid);
    }

    const quint64 generation = m_sessionGeneration;
    auto *manager = m_omemoManager;
    manager->subscribeToDeviceLists(jids).then(
        this, [this, generation, jids, manager](auto results) {
            if (generation != m_sessionGeneration || manager != m_omemoManager
                || !m_client || !m_client->isConnected() || m_omemoStorageFailed) {
                return;
            }

            QHash<QString, QString> failures;
            QSet<QString> completed;
            for (const auto &entry : results) {
                completed.insert(entry.jid);
                m_omemoDeviceListSubscriptionsInFlight.remove(entry.jid);
                if (const auto *error = std::get_if<QXmppError>(&entry.result)) {
                    failures.insert(entry.jid, error->description);
                    m_omemoDeviceListSubscriptionErrors.insert(entry.jid, error->description);
                } else {
                    m_omemoDeviceListSubscriptions.insert(entry.jid);
                    m_omemoDeviceListSubscriptionErrors.remove(entry.jid);
                }
            }

            for (const QString &jid : jids) {
                m_omemoDeviceListSubscriptionsInFlight.remove(jid);
                if (!completed.contains(jid)) {
                    const QString error = tr("The server returned no result for the device-list subscription");
                    failures.insert(jid, error);
                    m_omemoDeviceListSubscriptionErrors.insert(jid, error);
                }
            }

            if (!failures.isEmpty()) {
                setStatus(tr("OMEMO device-list subscription failed for %1 contact(s): %2")
                              .arg(failures.size()).arg(failures.cbegin().value()));
            }
            // The direct-send path checks the result for each recipient before
            // allowing QXmpp's sensitive-send operation.
            flushQueuedMessages();
        });
#endif
}

void ChatController::refreshRoster()
{
#if ASTERIA_WITH_QXMPP
    if (!m_rosterManager || !m_rosterManager->isRosterReceived())
        return;

    QStringList merged = m_rosterManager->getRosterBareJids();
    for (const QString &room : m_joinedRooms) {
        if (!merged.contains(room))
            merged.append(room);
    }
    merged.sort(Qt::CaseInsensitive);

    if (m_contacts != merged) {
        m_contacts = merged;
        emit contactsChanged();
    }
    refreshAllContactPresence();
    refreshContactSubscriptions();
    refreshOmemoDeviceListSubscriptions();
    if (m_selectedPeer.isEmpty() && !m_contacts.isEmpty())
        selectContact(m_contacts.constFirst());
    setStatus(tr("Connected · %1 contacts").arg(m_contacts.size()));
#endif
}

QString ChatController::presenceDisplayName(const QString &state) const
{
    if (state == QStringLiteral("chat")) return tr("Free to chat");
    if (state == QStringLiteral("online")) return tr("Online");
    if (state == QStringLiteral("away")) return tr("Away");
    if (state == QStringLiteral("xa")) return tr("Extended away");
    if (state == QStringLiteral("dnd")) return tr("Do not disturb");
    if (state == QStringLiteral("invisible")) return tr("Invisible");
    return tr("Offline");
}

void ChatController::refreshContactPresence(const QString &bareJid)
{
#if ASTERIA_WITH_QXMPP
    if (!m_rosterManager)
        return;

    const QString jid = bareJid.section(u'/', 0, 0);
    if (jid.isEmpty() || m_knownRoomJids.contains(jid))
        return;

    QVariantList resources;
    const auto presences = m_rosterManager->getAllPresencesForBareJid(jid);
    for (auto it = presences.cbegin(); it != presences.cend(); ++it) {
        const auto &presence = it.value();
        const QString state = presenceStateName(presence);
        resources.append(QVariantMap {
            {QStringLiteral("resource"), it.key()},
            {QStringLiteral("state"), state},
            {QStringLiteral("displayState"), presenceDisplayName(state)},
            {QStringLiteral("statusText"), presence.statusText()},
            {QStringLiteral("priority"), presence.priority()}
        });
    }

    QVariantMap value = Asteria::buildPresenceSnapshot(std::move(resources));
    const int count = value.value(QStringLiteral("resourceCount")).toInt();
    const QString state = presenceDisplayName(value.value(QStringLiteral("state")).toString());
    value.insert(QStringLiteral("summary"), count == 0
        ? tr("Offline")
        : count == 1 ? tr("%1 · 1 resource").arg(state)
                     : tr("%1 · %2 resources").arg(state).arg(count));
    if (count == 0)
        value.insert(QStringLiteral("resourceSummary"), tr("No active resources"));

    if (m_contactPresence.value(jid).toMap() == value)
        return;
    m_contactPresence.insert(jid, value);
    emit contactPresenceChanged();
#else
    Q_UNUSED(bareJid)
#endif
}

void ChatController::refreshAllContactPresence()
{
#if ASTERIA_WITH_QXMPP
    QVariantMap updated;
    if (m_rosterManager) {
        for (const QString &jid : m_rosterManager->getRosterBareJids()) {
            if (m_knownRoomJids.contains(jid))
                continue;

            QVariantList resources;
            const auto presences = m_rosterManager->getAllPresencesForBareJid(jid);
            for (auto it = presences.cbegin(); it != presences.cend(); ++it) {
                const auto &presence = it.value();
                const QString state = presenceStateName(presence);
                resources.append(QVariantMap {
                    {QStringLiteral("resource"), it.key()},
                            {QStringLiteral("state"), state},
                    {QStringLiteral("displayState"), presenceDisplayName(state)},
                    {QStringLiteral("statusText"), presence.statusText()},
                    {QStringLiteral("priority"), presence.priority()}
                });
            }

            QVariantMap value = Asteria::buildPresenceSnapshot(std::move(resources));
            const int count = value.value(QStringLiteral("resourceCount")).toInt();
            const QString state = presenceDisplayName(value.value(QStringLiteral("state")).toString());
            value.insert(QStringLiteral("summary"), count == 0
                ? tr("Offline")
                : count == 1 ? tr("%1 · 1 resource").arg(state)
                             : tr("%1 · %2 resources").arg(state).arg(count));
            if (count == 0)
                value.insert(QStringLiteral("resourceSummary"), tr("No active resources"));
            updated.insert(jid, std::move(value));
        }
    }

    if (m_contactPresence != updated) {
        m_contactPresence = std::move(updated);
        emit contactPresenceChanged();
    }
#endif
}

void ChatController::refreshContactSubscriptions()
{
#if ASTERIA_WITH_QXMPP
    if (!m_rosterManager)
        return;

    QVariantMap updated;
    for (const QString &jid : m_rosterManager->getRosterBareJids()) {
        if (m_knownRoomJids.contains(jid))
            continue;
        updated.insert(jid, subscriptionTypeName(
            m_rosterManager->getRosterEntry(jid).subscriptionType()));
    }
    if (m_contactSubscriptions != updated) {
        m_contactSubscriptions = std::move(updated);
        emit contactSubscriptionsChanged();
    }
#endif
}

void ChatController::removeSubscriptionRequest(const QString &bareJid)
{
    bool changed = false;
    for (qsizetype i = m_subscriptionRequests.size() - 1; i >= 0; --i) {
        if (m_subscriptionRequests.at(i).toMap()
                .value(QStringLiteral("jid")).toString() == bareJid) {
            m_subscriptionRequests.removeAt(i);
            changed = true;
        }
    }
    if (changed)
        emit subscriptionRequestsChanged();
}


QString ChatController::unencryptedSendingChatKey(const QString &peer) const
{
    const QString account = m_ownJid.isEmpty() ? m_lastAccountJid : m_ownJid;
    const QString barePeer = peer.trimmed().section(u'/', 0, 0);
    if (account.isEmpty() || barePeer.isEmpty())
        return {};
    return account + QChar(0x1f) + barePeer;
}

bool ChatController::unencryptedSendingEnabledFor(const QString &peer) const
{
    const QString key = unencryptedSendingChatKey(peer);
    return !key.isEmpty() && m_unencryptedSendingChatKeys.contains(key);
}

bool ChatController::selectedChatUnencryptedSendingEnabled() const
{
    return !m_selectedIsRoom && unencryptedSendingEnabledFor(m_selectedPeer);
}

void ChatController::setSelectedChatUnencryptedSendingEnabled(bool enabled)
{
    if (m_selectedIsRoom)
        return;
    const QString key = unencryptedSendingChatKey(m_selectedPeer);
    if (key.isEmpty() || m_unencryptedSendingChatKeys.contains(key) == enabled)
        return;
    if (enabled)
        m_unencryptedSendingChatKeys.insert(key);
    else
        m_unencryptedSendingChatKeys.remove(key);
    QSettings().setValue(QStringLiteral("messaging/unencryptedSendingChats"),
                         m_unencryptedSendingChatKeys.values());
    emit selectedChatEncryptionPolicyChanged();
}

void ChatController::selectContact(const QString &jid)
{
    const QString bareJid = jid.trimmed().section(u'/', 0, 0);
    if (bareJid.isEmpty())
        return;

    if (m_selectedPeer != bareJid) {
        resetChatStates(true);
        clearLocalHistorySearch();
        if (m_historyContextActive) {
            // Discard the temporary context window and restore the normal
            // bounded history before changing the model's conversation filter.
            m_messages.clearAll();
            restoreLocalHistory(m_selectedPeer);
            m_historyContextActive = false;
            emit historyContextChanged();
        }
        ++m_historyRequestSerial;
        clearOmemoDevices(tr("Select a contact and refresh to inspect its OMEMO devices"));
        setHistoryLoading(false);
        m_selectedPeer = bareJid;
        m_messages.setConversation(m_selectedPeer);
        restoreLocalHistory(m_selectedPeer);
        emit archiveDateFiltersChanged();
        emit selectedPeerChanged();
        emit selectedChatEncryptionPolicyChanged();
        emit omemoDevicesChanged();
    }
    setHistoryHasMore(m_archiveHasMoreByPeer.value(bareJid, false));
    setSelectedIsRoom(m_joinedRooms.contains(bareJid));
    maybeFetchRecentArchiveHistory();
}

void ChatController::maybeFetchRecentArchiveHistory()
{
#if ASTERIA_WITH_QXMPP
    if (m_historyContextActive || m_historySearchActive)
        return;
#if ASTERIA_WITH_QXMPP_OMEMO
    // MAM can contain OMEMO payloads. Wait until protected identity/session
    // state is loaded before allowing QXmpp to process archived ciphertext.
    if (!m_omemoReady || m_omemoStorageFailed)
        return;
#endif
    const bool hasDateFilter = m_archiveStartByPeer.contains(m_selectedPeer)
        || m_archiveEndByPeer.contains(m_selectedPeer);
    const bool isDirectConversation = !m_selectedIsRoom
        && !m_knownRoomJids.contains(m_selectedPeer);
    if (!m_archiveAutoFetchPolicy.shouldFetch(
            m_selectedPeer, m_connected, isDirectConversation, m_mamManager != nullptr,
            m_historyLoading, hasDateFilter)) {
        return;
    }
    m_archiveAutoFetchPolicy.markAttempted(m_selectedPeer);
    retrieveArchivePage(m_selectedPeer, QString());
#endif
}

void ChatController::invalidateOmemoDeviceReadiness(const QString &peer)
{
    m_omemoDeviceReadiness.invalidate(peer);
    if (peer == m_selectedPeer)
        emit omemoDevicesChanged();
}

void ChatController::checkOwnOmemoPublication()
{
#if ASTERIA_WITH_QXMPP_OMEMO
    if (!m_client || !m_client->isConnected() || !m_omemoManager
        || !m_omemoReady || m_omemoStorageFailed || !m_pubSubManager) {
        m_ownOmemoPublicationLoading = false;
        m_ownOmemoPublicationChecked = false;
        m_ownOmemoPublicationStatus =
            tr("Select a connected account with OMEMO enabled to check own publication.");
        emit omemoDevicesChanged();
        return;
    }

    const QString deviceListNode = QStringLiteral("urn:xmpp:omemo:2:devices");
    const QString bundlesNode = QStringLiteral("urn:xmpp:omemo:2:bundles");
    const quint64 request = ++m_ownOmemoPublicationRequestSerial;
    const quint64 generation = m_sessionGeneration;
    auto *pubSub = m_pubSubManager;
    auto *omemo = m_omemoManager;
    const auto storage = m_omemoStorage;
    const auto isCurrent = [this, request, generation, pubSub, omemo, storage] {
        return request == m_ownOmemoPublicationRequestSerial
            && generation == m_sessionGeneration
            && pubSub == m_pubSubManager && omemo == m_omemoManager
            && storage == m_omemoStorage
            && m_client && m_client->isConnected() && m_omemoReady;
    };

    m_ownOmemoPublicationLoading = true;
    m_ownOmemoPublicationChecked = false;
    m_ownOmemoBundlePublished = false;
    m_ownOmemoDeviceListNodeExists = false;
    m_ownOmemoDeviceListPublished = false;
    m_ownOmemoPublicationStatus = tr("Checking your own OMEMO publication…");
    emit omemoDevicesChanged();

    const auto finish = [this, request, generation, pubSub, omemo](
        bool bundlePublished, bool deviceListNodeExists,
        bool deviceListPublished, const QString &diagnostic) {
        if (request != m_ownOmemoPublicationRequestSerial
            || generation != m_sessionGeneration
            || pubSub != m_pubSubManager || omemo != m_omemoManager)
            return;
        m_ownOmemoPublicationLoading = false;
        m_ownOmemoPublicationChecked = diagnostic.isEmpty();
        m_ownOmemoBundlePublished = bundlePublished;
        m_ownOmemoDeviceListNodeExists = deviceListNodeExists;
        m_ownOmemoDeviceListPublished = deviceListPublished;

        if (!diagnostic.isEmpty()) {
            m_ownOmemoPublicationStatus =
                tr("Could not validate your own OMEMO publication: %1").arg(diagnostic);
        } else if (bundlePublished && deviceListPublished) {
            m_ownOmemoPublicationStatus =
                tr("Your own OMEMO device bundle and device-list item are published.");
        } else if (!bundlePublished) {
            m_ownOmemoPublicationStatus =
                tr("Your own OMEMO bundle is missing. Asteria cannot safely recreate an existing bundle through the available public API. Do not reset this identity.");
        } else if (!deviceListNodeExists) {
            m_ownOmemoPublicationStatus =
                tr("The OMEMO bundle is published, but the device-list node is missing.");
        } else {
            m_ownOmemoPublicationStatus =
                tr("The OMEMO bundle is published, but the current own-device list item is missing. The list can be republished without regenerating the identity key.");
        }
        emit omemoDevicesChanged();
    };

    storage->allData().then(
        this, [this, storage, pubSub, deviceListNode, bundlesNode, isCurrent, finish](
                  QXmppOmemoStorage::OmemoData omemoData) {
            if (!isCurrent())
                return;
            if (!omemoData.ownDevice) {
                const QString storageError = storage->lastError();
                if (!storageError.isEmpty()) {
                    finish(false, false, false,
                           tr("Protected OMEMO storage could not be read: %1").arg(storageError));
                } else {
                    finish(false, false, false,
                           tr("The current OMEMO device record is missing from protected storage"));
                }
                return;
            }
            // The public QXmppOmemoOwnDevice API exposes its key ID and label,
            // not the numeric XEP-0384 device ID. Read that ID from the
            // protected QXmppOmemoStorage record instead.
            const QString ownDeviceId = QString::number(omemoData.ownDevice->id);

            pubSub->requestOwnPepNodes().then(
                this, [this, pubSub, ownDeviceId, deviceListNode, bundlesNode,
                       isCurrent, finish](QXmppPubSubManager::NodesResult result) {
                    if (!isCurrent())
                        return;
                    if (const auto *error = std::get_if<QXmppError>(&result)) {
                        finish(false, false, false, error->description);
                        return;
                    }

                    const auto &nodes = std::get<QVector<QString>>(result);
                    const bool bundleNodeExists = nodes.contains(bundlesNode);
                    const bool deviceNodeExists = nodes.contains(deviceListNode);

                    const auto checkOwnNodeConfiguration =
                        [this, pubSub, isCurrent](const QString &nodeName,
                                                  bool requireUnlimitedItems,
                                                  auto continuation) {
                            pubSub->requestOwnPepNodeConfiguration(nodeName).then(
                                this, [this, pubSub, nodeName, requireUnlimitedItems,
                                       isCurrent, continuation](auto configResult) {
                                    if (!isCurrent())
                                        return;
                                    if (const auto *error = std::get_if<QXmppError>(&configResult)) {
                                        continuation(tr("Could not inspect the '%1' PEP node configuration: %2")
                                                         .arg(nodeName, error->description));
                                        return;
                                    }

                                    const auto &config = std::get<QXmppPubSubNodeConfig>(configResult);
                                    QStringList problems;
                                    const auto accessModel = config.accessModel();
                                    if (!accessModel
                                        || *accessModel != QXmppPubSubNodeConfig::Open) {
                                        problems.append(
                                            tr("the '%1' node does not explicitly use the open access model")
                                                .arg(nodeName));
                                    }
                                    if (requireUnlimitedItems
                                        && !std::holds_alternative<QXmppPubSubNodeConfig::Max>(
                                            config.maxItems())) {
                                        problems.append(
                                            tr("the '%1' node does not allow max_items='max'")
                                                .arg(nodeName));
                                    }
                                    const QString problem = problems.join(QStringLiteral("; "));

                                    // requestOwnPepNodeConfiguration() begins a configuration
                                    // session. Always cancel it after reading, rather than
                                    // leaving the server-side form open.
                                    pubSub->cancelOwnPepNodeConfiguration(nodeName).then(
                                        this, [this, isCurrent, nodeName, continuation,
                                               problem](auto cancelResult) {
                                            if (!isCurrent())
                                                return;
                                            if (const auto *error = std::get_if<QXmppError>(&cancelResult)) {
                                                continuation(
                                                    tr("Could not close the PEP configuration form for '%1': %2")
                                                        .arg(nodeName, error->description));
                                                return;
                                            }
                                            continuation(problem);
                                        });
                                });
                        };

                    const auto finishAfterConfiguration =
                        [this, checkOwnNodeConfiguration, deviceListNode, bundlesNode,
                         bundleNodeExists, deviceNodeExists, finish, isCurrent](
                            bool bundleItemExists, bool deviceListPublished) {
                            const auto finishWithDiagnostic =
                                [finish, bundleItemExists, deviceNodeExists, deviceListPublished](
                                    const QString &diagnostic) {
                                    finish(bundleItemExists, deviceNodeExists,
                                           deviceListPublished, diagnostic);
                                };
                            if (!deviceNodeExists) {
                                finishWithDiagnostic({});
                                return;
                            }

                            checkOwnNodeConfiguration(
                                deviceListNode, false,
                                [this, checkOwnNodeConfiguration, bundlesNode,
                                 bundleNodeExists, finishWithDiagnostic, isCurrent](
                                    const QString &deviceConfigProblem) {
                                    if (!isCurrent())
                                        return;
                                    if (!deviceConfigProblem.isEmpty()) {
                                        finishWithDiagnostic(
                                            tr("OMEMO PEP configuration does not meet XEP-0384: %1")
                                                .arg(deviceConfigProblem));
                                        return;
                                    }
                                    if (!bundleNodeExists) {
                                        finishWithDiagnostic({});
                                        return;
                                    }

                                    checkOwnNodeConfiguration(
                                        bundlesNode, true,
                                        [this, finishWithDiagnostic, isCurrent](
                                            const QString &bundleConfigProblem) {
                                            if (!isCurrent())
                                                return;
                                            finishWithDiagnostic(
                                                bundleConfigProblem.isEmpty()
                                                    ? QString()
                                                    : tr("OMEMO PEP configuration does not meet XEP-0384: %1")
                                                          .arg(bundleConfigProblem));
                                        });
                                });
                        };

                    const auto checkDeviceList = [this, pubSub, deviceListNode,
                                                  deviceNodeExists, finishAfterConfiguration,
                                                  finish, isCurrent](bool bundleItemExists) {
                        if (!deviceNodeExists) {
                            finish(bundleItemExists, false, false, {});
                            return;
                        }
                        pubSub->requestOwnPepItemIds(deviceListNode).then(
                            this, [this, bundleItemExists, finishAfterConfiguration,
                                   finish, isCurrent](
                                      QXmppPubSubManager::ItemIdsResult itemResult) {
                                if (!isCurrent())
                                    return;
                                if (const auto *error = std::get_if<QXmppError>(&itemResult)) {
                                    finish(bundleItemExists, true, false, error->description);
                                    return;
                                }
                                const auto &ids = std::get<QVector<QString>>(itemResult);
                                finishAfterConfiguration(
                                    bundleItemExists, ids.contains(QStringLiteral("current")));
                            });
                    };

                    if (!bundleNodeExists) {
                        checkDeviceList(false);
                        return;
                    }
                    pubSub->requestOwnPepItemIds(bundlesNode).then(
                        this, [this, ownDeviceId, checkDeviceList, finish, isCurrent](
                                  QXmppPubSubManager::ItemIdsResult itemResult) {
                            if (!isCurrent())
                                return;
                            if (const auto *error = std::get_if<QXmppError>(&itemResult)) {
                                finish(false, false, false, error->description);
                                return;
                            }
                            const auto &ids = std::get<QVector<QString>>(itemResult);
                            checkDeviceList(ids.contains(ownDeviceId));
                        });
                });
        });
#else
    m_ownOmemoPublicationLoading = false;
    m_ownOmemoPublicationChecked = false;
    m_ownOmemoPublicationStatus = tr("This build does not include QXmpp OMEMO support.");
    emit omemoDevicesChanged();
#endif
}

void ChatController::repairOwnOmemoDeviceList()
{
#if ASTERIA_WITH_QXMPP_OMEMO
    if (!ownOmemoDeviceListRepairAvailable() || !m_omemoManager
        || !m_client || !m_client->isConnected()) {
        setStatus(tr("The own OMEMO device list cannot be repaired in the current state"));
        return;
    }

    const quint64 request = m_ownOmemoPublicationRequestSerial;
    const quint64 generation = m_sessionGeneration;
    auto *omemo = m_omemoManager;
    m_ownOmemoPublicationLoading = true;
    m_ownOmemoPublicationStatus = tr("Republishing your own OMEMO device list…");
    emit omemoDevicesChanged();
    const QString existingLabel = omemo->ownDevice().label();
    omemo->changeDeviceLabel(existingLabel).then(
        this, [this, omemo, request, generation](bool success) {
            if (request != m_ownOmemoPublicationRequestSerial
                || generation != m_sessionGeneration || omemo != m_omemoManager
                || !m_client || !m_client->isConnected())
                return;
            m_ownOmemoPublicationLoading = false;
            if (!success) {
                m_ownOmemoPublicationStatus =
                    tr("Could not republish your own OMEMO device list.");
                emit omemoDevicesChanged();
                return;
            }
            checkOwnOmemoPublication();
        });
#else
    setStatus(tr("This build does not include QXmpp OMEMO support."));
#endif
}

void ChatController::refreshOmemoDevicesIfSelected(const QString &peer)
{
#if ASTERIA_WITH_QXMPP_OMEMO
    if (peer.isEmpty())
        return;

    invalidateOmemoDeviceReadiness(peer);
    if (peer != m_selectedPeer) {
        flushQueuedMessages();
        return;
    }
    if (!m_client || !m_client->isConnected()
        || !m_omemoManager || !m_omemoReady || m_omemoStorageFailed) {
        return;
    }

    if (m_omemoDevicesLoading) {
        ++m_omemoDeviceRequestSerial;
        m_omemoDevicesLoading = false;
        emit omemoDevicesChanged();
    }
    if (m_omemoTrustDecisionLoading)
        return;

    QMetaObject::invokeMethod(this, [this, peer] {
        if (peer == m_selectedPeer && m_client && m_client->isConnected()
            && m_omemoManager && m_omemoReady && !m_omemoStorageFailed
            && !m_omemoDevicesLoading && !m_omemoTrustDecisionLoading) {
            refreshOmemoDevices();
        }
    }, Qt::QueuedConnection);
#else
    Q_UNUSED(peer)
#endif
}

void ChatController::makeOmemoDeviceTrustDecision(
    const QString &peer, const QString &keyIdHex, bool authenticate, bool explicitlyConfirmed)
{
#if ASTERIA_WITH_QXMPP_OMEMO
    if (!explicitlyConfirmed) {
        setStatus(tr("Confirm the OMEMO device trust decision in the dialog first"));
        return;
    }
    if (!m_client || !m_client->isConnected() || !m_omemoReady
        || m_omemoStorageFailed || !m_omemoManager || !m_atmManager) {
        setStatus(tr("The protected OMEMO engine is not ready for a trust decision"));
        return;
    }
    if (peer.isEmpty() || peer != m_selectedPeer || m_selectedIsRoom || peer == m_ownJid) {
        setStatus(tr("Select the same direct contact whose device key you are reviewing"));
        return;
    }
    if (m_omemoTrustDecisionLoading) {
        setStatus(tr("Another OMEMO trust decision is already being applied"));
        return;
    }

    const auto decodedKey = Asteria::decodeOmemoIdentityKeyHex(keyIdHex);
    if (!decodedKey) {
        setStatus(tr("The selected OMEMO public IdentityKey is not valid hexadecimal"));
        return;
    }

    QString currentTrustLevel;
    bool keyIsCurrentlyListed = false;
    for (const QVariant &entry : std::as_const(m_omemoDevices)) {
        const QVariantMap device = entry.toMap();
        if (device.value(QStringLiteral("keyId")).toString().compare(
                keyIdHex, Qt::CaseInsensitive) == 0) {
            keyIsCurrentlyListed = true;
            currentTrustLevel = device.value(QStringLiteral("trustLevelCode")).toString();
            break;
        }
    }
    if (!keyIsCurrentlyListed) {
        setStatus(tr("The selected public key is no longer in the current device list; refresh before changing trust"));
        return;
    }
    if (authenticate && currentTrustLevel == QStringLiteral("Authenticated")) {
        setStatus(tr("This OMEMO identity key is already authenticated"));
        return;
    }
    if (!authenticate && currentTrustLevel == QStringLiteral("Manually distrusted")) {
        setStatus(tr("This OMEMO identity key is already manually distrusted"));
        return;
    }

    const QByteArray keyId = *decodedKey;
    const QList<QByteArray> keysToAuthenticate =
        authenticate ? QList<QByteArray>{keyId} : QList<QByteArray>{};
    const QList<QByteArray> keysToDistrust =
        authenticate ? QList<QByteArray>{} : QList<QByteArray>{keyId};
    const quint64 generation = m_sessionGeneration;
    const quint64 request = ++m_omemoTrustDecisionRequestSerial;
    auto *manager = m_atmManager;

    m_omemoTrustDecisionLoading = true;
    m_omemoDevicesStatus = authenticate
        ? tr("Authenticating the selected OMEMO identity key…")
        : tr("Marking the selected OMEMO identity key as distrusted…");
    emit omemoDevicesChanged();

    manager->makeTrustDecisions(QStringLiteral("urn:xmpp:omemo:2"), peer,
                                keysToAuthenticate, keysToDistrust)
        .then(this, [this, peer, authenticate, generation, request, manager] {
            if (request != m_omemoTrustDecisionRequestSerial
                || generation != m_sessionGeneration || manager != m_atmManager) {
                return;
            }

            const QString trustError = m_omemoTrustStorage
                ? m_omemoTrustStorage->lastError()
                : tr("The encrypted OMEMO trust store is unavailable");
            if (m_omemoStorageFailed || !trustError.isEmpty()) {
                m_omemoTrustDecisionLoading = false;
                m_omemoStorageFailed = true;
                m_omemoFailureReason = !trustError.isEmpty()
                    ? trustError : tr("The encrypted OMEMO trust store reported a write failure");
                if (m_client)
                    m_client->setEncryptionExtension(nullptr);
                setOmemoReady(false);
                m_omemoDevicesStatus = tr("The trust decision could not be persisted; end-to-end messaging has been disabled");
                emit omemoDevicesChanged();
                setStatus(m_omemoDevicesStatus);
                return;
            }

            m_omemoTrustDecisionLoading = false;
            m_omemoDevicesStatus = authenticate
                ? tr("The identity key was marked authenticated; refreshing device state…")
                : tr("The identity key was marked manually distrusted; refreshing device state…");
            emit omemoDevicesChanged();
            setStatus(authenticate
                ? tr("OMEMO identity key authenticated for %1").arg(peer)
                : tr("OMEMO identity key distrusted for %1").arg(peer));
            invalidateOmemoDeviceReadiness(peer);

            if (peer == m_selectedPeer)
                refreshOmemoDevices();
            else
                flushQueuedMessages();
        });
#else
    Q_UNUSED(peer)
    Q_UNUSED(keyIdHex)
    Q_UNUSED(authenticate)
    Q_UNUSED(explicitlyConfirmed)
    setStatus(tr("This build does not include QXmpp OMEMO trust management"));
#endif
}

void ChatController::refreshOmemoDevices()
{
#if ASTERIA_WITH_QXMPP_OMEMO
    const QString peer = m_selectedPeer;
    if (!m_client || !m_client->isConnected() || !m_omemoManager
        || !m_omemoReady || m_omemoStorageFailed) {
        m_omemoDevicesLoading = false;
        m_omemoDevicesStatus = tr("The protected OMEMO engine is not ready for device inspection");
        emit omemoDevicesChanged();
        return;
    }
    if (peer.isEmpty() || m_selectedIsRoom || peer == m_ownJid) {
        clearOmemoDevices(tr("Select a direct contact to inspect its OMEMO devices"));
        return;
    }

    if (m_omemoDeviceReadiness.phase(peer) == Asteria::OmemoDeviceReadiness::Phase::Preparing) {
        m_omemoDevicesStatus = tr("Device preparation for this contact is already in progress");
        emit omemoDevicesChanged();
        return;
    }
    invalidateOmemoDeviceReadiness(peer);
    const quint64 preparationToken = m_omemoDeviceReadiness.beginPreparation(peer);
    if (preparationToken == 0)
        return;

    const quint64 request = ++m_omemoDeviceRequestSerial;
    const quint64 generation = m_sessionGeneration;
    m_omemoDevices.clear();
    m_omemoDevicesLoading = true;
    m_omemoDevicesStatus = tr("Preparing the OMEMO device list for %1…").arg(peer);
    emit omemoDevicesChanged();

    const auto isCurrentRequest = [this, peer, request, generation, preparationToken] {
        return request == m_omemoDeviceRequestSerial
            && generation == m_sessionGeneration
            && peer == m_selectedPeer
            && m_omemoManager && m_client && m_client->isConnected()
            && m_omemoDeviceReadiness.isCurrent(peer, preparationToken);
    };
    const auto failRequest = [this, peer, preparationToken, isCurrentRequest](const QString &message) {
        if (!isCurrentRequest())
            return;
        m_omemoDeviceReadiness.failPreparation(peer, preparationToken, message);
        m_omemoDevices.clear();
        m_omemoDevicesLoading = false;
        m_omemoDevicesStatus = message;
        emit omemoDevicesChanged();
        flushQueuedMessages();
    };

    const auto requestAndLoadDevices = [this, peer, preparationToken, isCurrentRequest, failRequest] {
        if (!isCurrentRequest())
            return;
        m_omemoDevicesStatus = tr("Requesting the OMEMO device list for %1…").arg(peer);
        emit omemoDevicesChanged();
        m_omemoManager->requestDeviceLists({peer}).then(
            this, [this, peer, preparationToken, isCurrentRequest, failRequest](auto results) {
                if (!isCurrentRequest())
                    return;
                bool resultFound = false;
                for (const auto &entry : results) {
                    if (entry.jid != peer)
                        continue;
                    resultFound = true;
                    if (const auto *error = std::get_if<QXmppError>(&entry.result)) {
                        failRequest(tr("Could not retrieve the device list: %1")
                                        .arg(error->description));
                        return;
                    }
                    break;
                }
                if (!resultFound) {
                    failRequest(tr("The server returned no result for this device-list request"));
                    return;
                }
                m_omemoManager->buildMissingSessions({peer}).then(
                    this, [this, peer, preparationToken, isCurrentRequest, failRequest] {
                        if (!isCurrentRequest())
                            return;
                        m_omemoManager->devices({peer}).then(
                            this, [this, peer, preparationToken, isCurrentRequest, failRequest](auto devices) {
                                if (!isCurrentRequest())
                                    return;
                                const QString dataError = m_omemoStorage
                                    ? m_omemoStorage->lastError()
                                    : tr("The encrypted OMEMO record store is unavailable");
                                const QString trustError = m_omemoTrustStorage
                                    ? m_omemoTrustStorage->lastError()
                                    : tr("The encrypted OMEMO trust store is unavailable");
                                if (m_omemoStorageFailed || !dataError.isEmpty() || !trustError.isEmpty()) {
                                    failRequest(!dataError.isEmpty() ? dataError
                                        : (!trustError.isEmpty() ? trustError
                                                                : tr("The encrypted OMEMO stores reported a failure")));
                                    return;
                                }
                                if (devices.isEmpty()) {
                                    failRequest(tr("The contact has no discoverable OMEMO devices"));
                                    return;
                                }
                                if (!m_omemoDeviceReadiness.completePreparation(peer, preparationToken))
                                    return;

                                QVariantList rows;
                                rows.reserve(devices.size());
                                for (const auto &device : devices) {
                                    QString trust;
                                    QString trustLevelCode;
                                    switch (device.trustLevel()) {
                                    case QXmpp::TrustLevel::Undecided:
                                        trust = tr("Undecided");
                                        trustLevelCode = QStringLiteral("Undecided");
                                        break;
                                    case QXmpp::TrustLevel::AutomaticallyDistrusted:
                                        trust = tr("Automatically distrusted");
                                        trustLevelCode = QStringLiteral("Automatically distrusted");
                                        break;
                                    case QXmpp::TrustLevel::ManuallyDistrusted:
                                        trust = tr("Manually distrusted");
                                        trustLevelCode = QStringLiteral("Manually distrusted");
                                        break;
                                    case QXmpp::TrustLevel::AutomaticallyTrusted:
                                        trust = tr("Automatically trusted");
                                        trustLevelCode = QStringLiteral("Automatically trusted");
                                        break;
                                    case QXmpp::TrustLevel::ManuallyTrusted:
                                        trust = tr("Manually trusted");
                                        trustLevelCode = QStringLiteral("Manually trusted");
                                        break;
                                    case QXmpp::TrustLevel::Authenticated:
                                        trust = tr("Authenticated");
                                        trustLevelCode = QStringLiteral("Authenticated");
                                        break;
                                    default:
                                        trust = tr("Unknown trust level");
                                        break;
                                    }
                                    const QByteArray keyId = device.keyId();
                                    rows.append(QVariantMap{
                                        {QStringLiteral("label"),
                                         device.label().isEmpty()
                                             ? tr("Unnamed device") : device.label()},
                                        {QStringLiteral("keyId"),
                                         keyId.isEmpty()
                                             ? QString()
                                             : QString::fromLatin1(keyId.toHex())},
                                        {QStringLiteral("fingerprint"),
                                         Asteria::formatOmemoIdentityKeyFingerprint(keyId)},
                                        {QStringLiteral("trustLevel"), trust},
                                        {QStringLiteral("trustLevelCode"), trustLevelCode}
                                    });
                                }
                                m_omemoDevices = std::move(rows);
                                m_omemoDevicesLoading = false;
                                m_omemoDevicesStatus = devices.isEmpty()
                                    ? tr("The server returned an empty OMEMO device list")
                                    : tr("Showing %1 locally known OMEMO device(s)")
                                          .arg(devices.size());
                                emit omemoDevicesChanged();
                                flushQueuedMessages();
                            });
                    });
            });
    };

    const QString subscription = m_contactSubscriptions.value(peer).toString();
    const bool presenceAlreadyCoversDeviceList =
        subscription == QStringLiteral("to") || subscription == QStringLiteral("both");
    if (presenceAlreadyCoversDeviceList
        || m_omemoDeviceListSubscriptions.contains(peer)) {
        requestAndLoadDevices();
        return;
    }

    if (m_omemoDeviceListSubscriptionsInFlight.contains(peer)) {
        invalidateOmemoDeviceReadiness(peer);
        m_omemoDevicesLoading = false;
        m_omemoDevicesStatus = tr("The roster device-list subscription is still in progress; refresh again shortly");
        emit omemoDevicesChanged();
        return;
    }

    m_omemoDeviceListSubscriptionErrors.remove(peer);
    m_omemoDeviceListSubscriptionsInFlight.insert(peer);
    auto *manager = m_omemoManager;
    manager->subscribeToDeviceLists({peer}).then(
        this, [this, peer, manager, isCurrentRequest, failRequest, requestAndLoadDevices](auto results) {
            if (!isCurrentRequest() || manager != m_omemoManager)
                return;
            m_omemoDeviceListSubscriptionsInFlight.remove(peer);

            bool resultFound = false;
            for (const auto &entry : results) {
                if (entry.jid != peer)
                    continue;
                resultFound = true;
                if (const auto *error = std::get_if<QXmppError>(&entry.result)) {
                    m_omemoDeviceListSubscriptionErrors.insert(peer, error->description);
                    failRequest(tr("Could not subscribe to this contact's device list: %1")
                                    .arg(error->description));
                    flushQueuedMessages();
                    return;
                }
                break;
            }
            if (!resultFound) {
                const QString error = tr("The server returned no result for the device-list subscription");
                m_omemoDeviceListSubscriptionErrors.insert(peer, error);
                failRequest(error);
                flushQueuedMessages();
                return;
            }
            m_omemoDeviceListSubscriptions.insert(peer);
            m_omemoDeviceListSubscriptionErrors.remove(peer);
            requestAndLoadDevices();
        });
#else
    m_omemoDevicesLoading = false;
    m_omemoDevicesStatus = tr("This build does not include QXmpp OMEMO support");
    emit omemoDevicesChanged();
#endif
}

void ChatController::refreshRoomState()
{
#if ASTERIA_WITH_QXMPP
    if (!m_selectedIsRoom || !m_mucManager || !m_client || !m_client->isConnected()) {
        setRoomParticipants({});
        setRoomDetails({}, {}, false, false);
        return;
    }

    auto room = m_mucManager->findRoom(m_selectedPeer);
    if (!room || !room->joined().value()) {
        setRoomParticipants({});
        setRoomDetails({}, {}, false, false);
        return;
    }

    QVariantList participants;
    const auto participantHandles = room->participants();
    participants.reserve(participantHandles.size());
    for (const auto &participant : participantHandles) {
        QString role;
        switch (participant.role().value()) {
        case QXmpp::Muc::Role::None: role = tr("None"); break;
        case QXmpp::Muc::Role::Visitor: role = tr("Visitor"); break;
        case QXmpp::Muc::Role::Participant: role = tr("Participant"); break;
        case QXmpp::Muc::Role::Moderator: role = tr("Moderator"); break;
        }
        QString affiliation;
        switch (participant.affiliation().value()) {
        case QXmpp::Muc::Affiliation::Outcast: affiliation = tr("Outcast"); break;
        case QXmpp::Muc::Affiliation::None: affiliation = tr("None"); break;
        case QXmpp::Muc::Affiliation::Member: affiliation = tr("Member"); break;
        case QXmpp::Muc::Affiliation::Admin: affiliation = tr("Admin"); break;
        case QXmpp::Muc::Affiliation::Owner: affiliation = tr("Owner"); break;
        }
        participants.append(QVariantMap {
            {QStringLiteral("nickname"), participant.nickname().value()},
            {QStringLiteral("jid"), participant.jid().value()},
            {QStringLiteral("role"), role},
            {QStringLiteral("affiliation"), affiliation},
            {QStringLiteral("occupantId"), participant.occupantId()}
        });
    }

    setRoomParticipants(std::move(participants));
    setRoomDetails(room->subject().value(), room->nickname().value(),
                   room->canChangeSubject().value(), room->canSetRoles().value());
#else
    setRoomParticipants({});
    setRoomDetails({}, {}, false, false);
#endif
}

bool ChatController::isKnownRoomJid(const QString &jid) const
{
    return m_knownRoomJids.contains(jid.trimmed().section(u'/', 0, 0));
}

void ChatController::startChat(const QString &jid)
{
    const QString bareJid = jid.trimmed().section(u'/', 0, 0);
    if (bareJid.isEmpty() || !bareJid.contains(u'@')) {
        setStatus(tr("Enter a valid JID, for example alice@example.org"));
        return;
    }
    if (!m_contacts.contains(bareJid)) {
        m_contacts.append(bareJid);
        m_contacts.sort(Qt::CaseInsensitive);
        emit contactsChanged();
    }
    selectContact(bareJid);
}

void ChatController::joinRoom(const QString &roomJid, const QString &nickname)
{
    joinRoomInternal(roomJid, nickname, {});
}

void ChatController::joinRoomInternal(const QString &roomJid, const QString &nickname,
                                      const QString &password)
{
    const QString cleanRoom = roomJid.trimmed().section(u'/', 0, 0);
    const QString cleanNickname = nickname.trimmed();
    if (!cleanRoom.contains(u'@') || cleanNickname.isEmpty()) {
        setStatus(tr("Enter a room JID and a nickname"));
        return;
    }
#if ASTERIA_WITH_QXMPP
    if (!m_client || !m_client->isConnected() || !m_mucManager) {
        setStatus(tr("Connect an XMPP account before joining a room"));
        return;
    }

    setStatus(tr("Joining %1…").arg(cleanRoom));
    m_mucManager->joinRoom(cleanRoom, cleanNickname, std::nullopt, password).then(
        this, [this, cleanRoom, cleanNickname](auto result) {
            if (const auto *room = std::get_if<QXmppMucRoomV2>(&result)) {
                Q_UNUSED(room)
            } else if (const auto *error = std::get_if<QXmppError>(&result)) {
                setStatus(tr("Could not join room: %1").arg(error->description));
                return;
            } else {
                setStatus(tr("Could not join room: unexpected response"));
                return;
            }

            m_joinedRooms.insert(cleanRoom);
            m_knownRoomJids.insert(cleanRoom);
            m_roomNicknames.insert(cleanRoom, cleanNickname);
            removeRoomInvitation(cleanRoom);
            if (!m_contacts.contains(cleanRoom)) {
                m_contacts.append(cleanRoom);
                m_contacts.sort(Qt::CaseInsensitive);
                emit contactsChanged();
            }
            selectContact(cleanRoom);
            setStatus(tr("Joined group chat %1").arg(cleanRoom));
            fetchArchivedHistory();
        });
#else
    Q_UNUSED(password)
    setStatus(tr("QXmpp support is unavailable in this build"));
#endif
}

void ChatController::removeRoomInvitation(const QString &roomJid)
{
    m_pendingRoomPasswords.remove(roomJid);
    m_pendingRoomInviters.remove(roomJid);
    for (qsizetype i = m_roomInvitations.size() - 1; i >= 0; --i) {
        if (m_roomInvitations.at(i).toMap().value(QStringLiteral("roomJid")).toString() == roomJid)
            m_roomInvitations.removeAt(i);
    }
    emit roomInvitationsChanged();
}

void ChatController::inviteRoomParticipant(const QString &jid, const QString &reason)
{
    const QString invitee = jid.trimmed().section(u'/', 0, 0);
    if (!invitee.contains(u'@')) {
        setStatus(tr("Enter a valid invitee JID"));
        return;
    }
#if ASTERIA_WITH_QXMPP
    if (!m_selectedIsRoom || !m_mucManager || !m_client || !m_client->isConnected()) {
        setStatus(tr("Select a joined group chat first"));
        return;
    }
    auto room = m_mucManager->findRoom(m_selectedPeer);
    if (!room || !room->joined().value()) {
        setStatus(tr("The group chat is no longer joined"));
        return;
    }

    QXmpp::Muc::Invite invitation;
    invitation.setTo(invitee);
    invitation.setReason(reason.trimmed());
    const QString roomJid = m_selectedPeer;
    setStatus(tr("Inviting %1…").arg(invitee));
    room->inviteUser(std::move(invitation)).then(this, [this, invitee](auto result) {
        if (const auto *error = std::get_if<QXmppError>(&result)) {
            setStatus(tr("Could not invite %1: %2").arg(invitee, error->description));
            return;
        }
        setStatus(tr("Invitation sent to %1").arg(invitee));
    });
#else
    Q_UNUSED(reason)
    setStatus(tr("QXmpp support is unavailable in this build"));
#endif
}

void ChatController::acceptRoomInvitation(const QString &roomJid, const QString &nickname)
{
    const QString cleanRoom = roomJid.trimmed().section(u'/', 0, 0);
    if (!m_pendingRoomPasswords.contains(cleanRoom)
        && !m_pendingRoomInviters.contains(cleanRoom)) {
        setStatus(tr("This room invitation is no longer available"));
        return;
    }
    const QString password = m_pendingRoomPasswords.value(cleanRoom);
    joinRoomInternal(cleanRoom, nickname, password);
}

void ChatController::declineRoomInvitation(const QString &roomJid)
{
    const QString cleanRoom = roomJid.trimmed().section(u'/', 0, 0);
    const QString inviter = m_pendingRoomInviters.value(cleanRoom);
    if (inviter.isEmpty() || !m_mucManager || !m_client || !m_client->isConnected()) {
        setStatus(tr("This room invitation is no longer available"));
        return;
    }

    QXmpp::Muc::Decline decline;
    decline.setTo(inviter);
    decline.setReason(tr("Invitation declined"));
    setStatus(tr("Declining invitation to %1…").arg(cleanRoom));
    m_mucManager->declineInvitation(cleanRoom, std::move(decline)).then(
        this, [this, cleanRoom](auto result) {
            if (const auto *error = std::get_if<QXmppError>(&result)) {
                setStatus(tr("Could not decline invitation: %1").arg(error->description));
                return;
            }
            removeRoomInvitation(cleanRoom);
            setStatus(tr("Invitation declined"));
        });
}

void ChatController::refreshMucServices()
{
#if ASTERIA_WITH_QXMPP
    if (!m_mucManager || !m_client || !m_client->isConnected())
        return;
    const QStringList services = m_mucManager->mucServices().value();
    if (m_mucServices != services) {
        m_mucServices = services;
        emit mucDirectoryChanged();
    }
#endif
}

void ChatController::discoverRooms(const QString &serviceJid)
{
    const QString service = serviceJid.trimmed().section(u'/', 0, 0);
    if (service.isEmpty() || service.contains(u' ')) {
        setStatus(tr("Choose a valid group chat service"));
        return;
    }
#if ASTERIA_WITH_QXMPP
    if (!m_discoveryManager || !m_client || !m_client->isConnected()) {
        setStatus(tr("Connect an XMPP account before discovering rooms"));
        return;
    }

    setStatus(tr("Discovering rooms on %1…").arg(service));
    m_discoveredRooms.clear();
    emit mucDirectoryChanged();
    m_discoveryManager->items(service).then(this, [this, service](auto result) {
        if (const auto *items = std::get_if<QList<QXmppDiscoItem>>(&result)) {
            QVariantList discovered;
            discovered.reserve(items->size());
            for (const auto &item : *items) {
                discovered.append(QVariantMap {
                    {QStringLiteral("jid"), item.jid()},
                    {QStringLiteral("name"), item.name().isEmpty() ? item.jid() : item.name()}
                });
            }
            m_discoveredRooms = std::move(discovered);
            emit mucDirectoryChanged();
            setStatus(tr("Found %1 rooms on %2").arg(m_discoveredRooms.size()).arg(service));
        } else if (const auto *error = std::get_if<QXmppError>(&result)) {
            setStatus(tr("Could not discover rooms: %1").arg(error->description));
        } else {
            setStatus(tr("Could not discover rooms: unexpected response"));
        }
    });
#else
    setStatus(tr("QXmpp support is unavailable in this build"));
#endif
}


void ChatController::setRoomSubject(const QString &subject)
{
#if ASTERIA_WITH_QXMPP
    if (!m_selectedIsRoom || !m_mucManager || !m_client || !m_client->isConnected()) {
        setStatus(tr("Select a joined group chat first"));
        return;
    }
    auto room = m_mucManager->findRoom(m_selectedPeer);
    if (!room || !room->joined().value() || !room->canChangeSubject().value()) {
        setStatus(tr("You do not have permission to change this room's subject"));
        return;
    }

    const QString roomJid = m_selectedPeer;
    setStatus(tr("Updating room subject…"));
    room->setSubject(subject.trimmed()).then(this, [this, roomJid](auto result) {
        if (const auto *error = std::get_if<QXmppError>(&result)) {
            setStatus(tr("Could not update room subject: %1").arg(error->description));
            return;
        }
        if (m_selectedPeer == roomJid)
            refreshRoomState();
        setStatus(tr("Room subject updated"));
    });
#else
    Q_UNUSED(subject)
    setStatus(tr("QXmpp support is unavailable in this build"));
#endif
}

void ChatController::setRoomNickname(const QString &nickname)
{
    const QString cleanNickname = nickname.trimmed();
    if (cleanNickname.isEmpty()) {
        setStatus(tr("Enter a nickname"));
        return;
    }
#if ASTERIA_WITH_QXMPP
    if (!m_selectedIsRoom || !m_mucManager || !m_client || !m_client->isConnected()) {
        setStatus(tr("Select a joined group chat first"));
        return;
    }
    auto room = m_mucManager->findRoom(m_selectedPeer);
    if (!room || !room->joined().value()) {
        setStatus(tr("The group chat is no longer joined"));
        return;
    }

    const QString roomJid = m_selectedPeer;
    setStatus(tr("Changing room nickname…"));
    room->setNickname(cleanNickname).then(this, [this, roomJid, cleanNickname](auto result) {
        if (const auto *error = std::get_if<QXmppError>(&result)) {
            setStatus(tr("Could not change nickname: %1").arg(error->description));
            return;
        }
        m_roomNicknames.insert(roomJid, cleanNickname);
        if (m_selectedPeer == roomJid)
            refreshRoomState();
        setStatus(tr("Room nickname changed"));
    });
#else
    Q_UNUSED(cleanNickname)
    setStatus(tr("QXmpp support is unavailable in this build"));
#endif
}

void ChatController::kickRoomParticipant(const QString &nickname)
{
#if ASTERIA_WITH_QXMPP
    if (!m_selectedIsRoom || !m_mucManager || !m_client || !m_client->isConnected()) {
        setStatus(tr("Select a joined group chat first"));
        return;
    }
    auto room = m_mucManager->findRoom(m_selectedPeer);
    if (!room || !room->joined().value() || !room->canSetRoles().value()) {
        setStatus(tr("You do not have permission to remove room participants"));
        return;
    }

    const QString cleanNickname = nickname.trimmed();
    const auto participants = room->participants();
    const auto it = std::find_if(participants.cbegin(), participants.cend(),
                                 [&cleanNickname](const QXmppMucParticipant &participant) {
        return participant.nickname().value() == cleanNickname;
    });
    if (it == participants.cend()) {
        setStatus(tr("That participant is no longer in the room"));
        return;
    }
    if (cleanNickname == room->nickname().value()) {
        setStatus(tr("You cannot remove yourself with this action"));
        return;
    }

    const QString roomJid = m_selectedPeer;
    setStatus(tr("Removing %1 from the room…").arg(cleanNickname));
    room->setRole(*it, QXmpp::Muc::Role::None, tr("Removed by a room moderator"))
        .then(this, [this, roomJid, cleanNickname](auto result) {
            if (const auto *error = std::get_if<QXmppError>(&result)) {
                setStatus(tr("Could not remove participant: %1").arg(error->description));
                return;
            }
            if (m_selectedPeer == roomJid)
                refreshRoomState();
            setStatus(tr("Removed %1 from the room").arg(cleanNickname));
        });
#else
    Q_UNUSED(nickname)
    setStatus(tr("QXmpp support is unavailable in this build"));
#endif
}

void ChatController::leaveSelectedRoom()
{
#if ASTERIA_WITH_QXMPP
    if (!m_selectedIsRoom || !m_mucManager || !m_client || !m_client->isConnected()) {
        setStatus(tr("No active group chat is selected"));
        return;
    }

    const QString roomJid = m_selectedPeer;
    auto room = m_mucManager->findRoom(roomJid);
    if (!room || !room->joined().value()) {
        setStatus(tr("The group chat is no longer joined"));
        return;
    }

    setStatus(tr("Leaving %1…").arg(roomJid));
    room->leave().then(this, [this, roomJid](auto result) {
        if (const auto *error = std::get_if<QXmppError>(&result)) {
            setStatus(tr("Could not leave group chat: %1").arg(error->description));
            return;
        }

        m_joinedRooms.remove(roomJid);
        m_roomNicknames.remove(roomJid);
        m_contacts.removeAll(roomJid);
        emit contactsChanged();

        // The user may have switched conversations while the leave request
        // was pending. Only clear the selection if this room is still selected.
        if (m_selectedPeer == roomJid) {
            m_selectedPeer.clear();
            ++m_historyRequestSerial;
            setHistoryLoading(false);
            setHistoryHasMore(false);
            m_messages.setConversation(QString());
            emit selectedPeerChanged();
            setSelectedIsRoom(false);
        }
        setStatus(tr("Left group chat %1").arg(roomJid));
    });
#else
    setStatus(tr("XMPP support is unavailable in this build"));
#endif
}

QString ChatController::archiveStartDate() const
{
    const QDateTime start = m_archiveStartByPeer.value(m_selectedPeer);
    return start.isValid() ? start.date().toString(Qt::ISODate) : QString();
}

QString ChatController::archiveEndDate() const
{
    const QDateTime end = m_archiveEndByPeer.value(m_selectedPeer);
    return end.isValid() ? end.date().toString(Qt::ISODate) : QString();
}

void ChatController::fetchArchivedHistory()
{
#if ASTERIA_WITH_QXMPP
    if (!m_connected || !m_mamManager || m_selectedPeer.isEmpty()) {
        setStatus(tr("Select a conversation while connected to load archive history"));
        return;
    }
    if (m_historyLoading)
        return;

    const QString peer = m_selectedPeer;
    m_archiveStartByPeer.remove(peer);
    m_archiveEndByPeer.remove(peer);
    emit archiveDateFiltersChanged();
    m_archiveBeforeCursor.remove(peer);
    m_archiveHasMoreByPeer.remove(peer);
    setHistoryHasMore(false);
    retrieveArchivePage(peer, QString());
#else
    setStatus(tr("Archive support is unavailable in this build"));
#endif
}

void ChatController::fetchArchivedHistoryForRange(const QString &startDate,
                                                   const QString &endDate)
{
#if ASTERIA_WITH_QXMPP
    Asteria::ArchiveDateRangeError parseError = Asteria::ArchiveDateRangeError::None;
    const auto range = Asteria::parseArchiveDateRange(startDate, endDate, &parseError);
    if (!range) {
        switch (parseError) {
        case Asteria::ArchiveDateRangeError::InvalidStartDate:
            setStatus(tr("Enter the start date as YYYY-MM-DD"));
            return;
        case Asteria::ArchiveDateRangeError::InvalidEndDate:
            setStatus(tr("Enter the end date as YYYY-MM-DD"));
            return;
        case Asteria::ArchiveDateRangeError::StartAfterEnd:
            setStatus(tr("The start date must not be after the end date"));
            return;
        case Asteria::ArchiveDateRangeError::None:
            break;
        }
        return;
    }

    if (!m_connected || !m_mamManager || m_selectedPeer.isEmpty()) {
        setStatus(tr("Select a conversation while connected to load archive history"));
        return;
    }
    if (m_historyLoading) {
        setStatus(tr("Wait for the current archive page to finish before changing its date range"));
        return;
    }

    const QString peer = m_selectedPeer;
    if (range->startUtc.isValid())
        m_archiveStartByPeer.insert(peer, range->startUtc);
    else
        m_archiveStartByPeer.remove(peer);
    if (range->endUtc.isValid())
        m_archiveEndByPeer.insert(peer, range->endUtc);
    else
        m_archiveEndByPeer.remove(peer);
    emit archiveDateFiltersChanged();

    m_archiveBeforeCursor.remove(peer);
    m_archiveHasMoreByPeer.remove(peer);
    setHistoryHasMore(false);
    retrieveArchivePage(peer, QString());
#else
    Q_UNUSED(startDate)
    Q_UNUSED(endDate)
    setStatus(tr("Archive support is unavailable in this build"));
#endif
}

void ChatController::searchLocalHistory(
    const QString &searchText, bool acrossDirectConversations)
{
    const QString needle = searchText.trimmed();
    if (needle.isEmpty()) {
        clearLocalHistorySearch();
        setStatus(tr("Enter text to search local conversation history"));
        return;
    }
    if (m_historyContextActive)
        returnToRecentHistory();
    if (m_selectedPeer.isEmpty() || m_selectedIsRoom) {
        setStatus(tr("Local history search is available in direct conversations"));
        return;
    }
    if (m_ownJid.isEmpty() || !m_historyStore.isOpen()) {
        setStatus(tr("Local history is unavailable for searching"));
        return;
    }

    QStringList conversations{m_selectedPeer};
    if (acrossDirectConversations) {
        for (const QString &contact : std::as_const(m_contacts)) {
            const QString peer = contact.trimmed().section(u'/', 0, 0);
            if (!peer.isEmpty() && !m_joinedRooms.contains(peer)
                && !m_knownRoomJids.contains(peer) && !conversations.contains(peer))
                conversations.append(peer);
        }
    }

    QString error;
    const auto results = m_historyStore.searchMessagesForConversations(
        m_ownJid, conversations, needle, 200, &error);
    if (!error.isEmpty()) {
        setStatus(tr("Could not search local history: %1").arg(error));
        return;
    }

    m_historySearchResults.setConversation(QString());
    m_historySearchResults.clearAll();
    for (const auto &message : results)
        m_historySearchResults.append(message);

    const bool stateChanged = !m_historySearchActive
        || m_historySearchAcrossConversations != acrossDirectConversations;
    m_historySearchAcrossConversations = acrossDirectConversations;
    m_historySearchActive = true;
    if (stateChanged)
        emit historySearchChanged();

    setStatus(acrossDirectConversations
        ? tr("Found %1 matching messages across this account's direct conversations")
              .arg(results.size())
        : tr("Found %1 matching messages in this conversation").arg(results.size()));
}

void ChatController::clearLocalHistorySearch()
{
    m_historySearchResults.clearAll();
    m_historySearchResults.setConversation(QString());
    const bool changed = m_historySearchActive || m_historySearchAcrossConversations;
    m_historySearchActive = false;
    m_historySearchAcrossConversations = false;
    if (changed)
        emit historySearchChanged();
}


int ChatController::openLocalHistorySearchResult(qint64 historyRowId)
{
    if (!m_historySearchActive || m_selectedPeer.isEmpty() || m_selectedIsRoom
        || m_ownJid.isEmpty() || !m_historyStore.isOpen() || historyRowId <= 0) {
        setStatus(tr("This search result cannot be opened"));
        return -1;
    }

    QString conversation = m_historySearchResults.conversationForHistoryRowId(historyRowId);
    if (conversation.isEmpty())
        conversation = m_selectedPeer;
    const bool knownDirectConversation = conversation == m_selectedPeer
        || (m_contacts.contains(conversation) && !m_joinedRooms.contains(conversation)
            && !m_knownRoomJids.contains(conversation));
    if (!knownDirectConversation) {
        setStatus(tr("The search result is not a known direct conversation"));
        return -1;
    }

    QString error;
    const auto context = m_historyStore.loadContextMessages(
        m_ownJid, conversation, historyRowId, 25, 25, &error);
    if (!error.isEmpty()) {
        setStatus(tr("Could not open the selected history message: %1").arg(error));
        return -1;
    }

    int targetRow = -1;
    for (qsizetype i = 0; i < context.size(); ++i) {
        if (context.at(i).historyRowId == historyRowId) {
            targetRow = static_cast<int>(i);
            break;
        }
    }
    if (targetRow < 0) {
        setStatus(tr("The selected history message is no longer available"));
        return -1;
    }

    if (m_selectedPeer != conversation) {
        m_selectedPeer = conversation;
        emit selectedPeerChanged();
        emit archiveDateFiltersChanged();
        setHistoryHasMore(m_archiveHasMoreByPeer.value(conversation, false));
        setSelectedIsRoom(false);
    }

    m_messages.setConversation(conversation);
    m_messages.clearAll();
    for (const auto &message : context)
        m_messages.append(message);

    if (!m_historyContextActive) {
        m_historyContextActive = true;
        emit historyContextChanged();
    }
    clearLocalHistorySearch();
    setStatus(tr("Showing the selected message with surrounding local history"));
    return targetRow;
}

void ChatController::returnToRecentHistory()
{
    if (!m_historyContextActive)
        return;

    m_messages.setConversation(m_selectedPeer);
    m_messages.clearAll();
    restoreLocalHistory(m_selectedPeer);
    m_historyContextActive = false;
    emit historyContextChanged();
    setStatus(tr("Returned to recent local conversation history"));
}

void ChatController::loadOlderHistory()
{
#if ASTERIA_WITH_QXMPP
    if (!m_connected || !m_mamManager || m_selectedPeer.isEmpty()
        || !m_archiveHasMoreByPeer.value(m_selectedPeer, false)) {
        setStatus(tr("There are no older archived messages to load"));
        return;
    }
    if (m_historyLoading)
        return;

    const QString peer = m_selectedPeer;
    const QString cursor = m_archiveBeforeCursor.value(peer);
    if (cursor.isEmpty()) {
        setHistoryHasMore(false);
        m_archiveHasMoreByPeer.insert(peer, false);
        return;
    }
    retrieveArchivePage(peer, cursor);
#else
    setStatus(tr("Archive support is unavailable in this build"));
#endif
}

void ChatController::retrieveArchivePage(const QString &peer, const QString &beforeCursor)
{
#if ASTERIA_WITH_QXMPP
    if (!m_connected || !m_mamManager || peer.isEmpty() || m_historyLoading)
        return;
    if (beforeCursor.isEmpty())
        m_archiveAutoFetchPolicy.markAttempted(peer);

    QXmppResultSetQuery page;
    page.setMax(50);
    page.setBefore(beforeCursor);

    const quint64 requestSerial = ++m_historyRequestSerial;
    const quint64 sessionGeneration = m_sessionGeneration;
    setHistoryLoading(true);

    const QDateTime start = m_archiveStartByPeer.value(peer);
    const QDateTime end = m_archiveEndByPeer.value(peer);
    const bool hasDateFilter = start.isValid() || end.isValid();
    if (beforeCursor.isEmpty() && hasDateFilter) {
        setStatus(tr("Loading archive messages for the selected date range…"));
    } else {
        setStatus(beforeCursor.isEmpty()
                      ? tr("Loading recent archive messages…")
                      : tr("Loading older archive messages…"));
    }

    m_mamManager->retrieveMessages(QString(), QString(), peer,
                                   start, end, page)
        .then(this, [this, peer, beforeCursor, requestSerial, sessionGeneration](auto result) {
            // Ignore a late response after the user changes account or conversation.
            if (sessionGeneration != m_sessionGeneration
                || requestSerial != m_historyRequestSerial)
                return;

            if (const auto *retrieved =
                    std::get_if<QXmppMamManager::RetrievedMessages>(&result)) {
                for (const auto &message : retrieved->messages)
                    appendArchivedMessage(message, peer);

                const QXmppResultSetReply pageInfo = retrieved->result.resultSetReply();
                const QString firstId = pageInfo.first();
                const bool cursorAdvanced = !firstId.isEmpty() && firstId != beforeCursor;
                const bool hasMore = !retrieved->result.complete() && cursorAdvanced;

                if (hasMore)
                    m_archiveBeforeCursor.insert(peer, firstId);
                else
                    m_archiveBeforeCursor.remove(peer);
                m_archiveHasMoreByPeer.insert(peer, hasMore);

                setHistoryLoading(false);
                setHistoryHasMore(hasMore);
                setStatus(hasMore
                              ? tr("Archive page loaded; older messages are available")
                              : tr("Archive history is up to date"));
            } else if (const auto *error = std::get_if<QXmppError>(&result)) {
                setHistoryLoading(false);
                setStatus(tr("Could not load archive history: %1").arg(error->description));
            } else {
                setHistoryLoading(false);
                setStatus(tr("Could not load archive history: unexpected response"));
            }
        });
#else
    Q_UNUSED(peer)
    Q_UNUSED(beforeCursor)
#endif
}



bool ChatController::retryMessage(const QString &messageId)
{
    if (m_selectedPeer.isEmpty() || m_selectedIsRoom) {
        setStatus(tr("Retry is available for direct messages only"));
        return false;
    }
    if (messageId.trimmed().isEmpty() || m_ownJid.isEmpty() || !m_historyStore.isOpen()) {
        setStatus(tr("The failed message is not available for retry"));
        return false;
    }

    ChatMessage message;
    QString error;
    if (!m_historyStore.requeueFailedMessage(m_ownJid, m_selectedPeer,
                                             messageId, &message, &error)) {
        setStatus(tr("Could not queue message for retry: %1").arg(error));
        return false;
    }

    // A deliberate manual retry starts a fresh retry budget.
    m_omemoDeviceListSubscriptionErrors.remove(m_selectedPeer);
    invalidateOmemoDeviceReadiness(m_selectedPeer);
    m_pendingAutomaticRetries.remove(messageId);
    m_automaticRetryDueMs.remove(messageId);
    m_automaticRetryAttempts.remove(messageId);
    rescheduleAutomaticMessageRetries();

    // Keep both the normal conversation model and a currently visible search
    // result in sync. If the normal window no longer contains the old message,
    // append the stored record so its new queued/sending state is still shown.
    if (!m_messages.setMessageStatus(m_selectedPeer, messageId, ChatMessageStatus::Queued))
        m_messages.append(message);
    m_historySearchResults.setMessageStatus(m_selectedPeer, messageId,
                                            ChatMessageStatus::Queued);

    if (m_connected) {
        setStatus(tr("Retrying message…"));
        sendQueuedMessage(message);
    } else {
        setStatus(tr("Message queued for retry; it will be sent when the account reconnects"));
    }
    return true;
}


bool ChatController::beginReply(const QString &messageId)
{
    const QString peer = m_selectedPeer.section(u'/', 0, 0);
    if (peer.isEmpty() || m_selectedIsRoom || m_knownRoomJids.contains(peer)
        || m_historySearchActive || m_historyContextActive) {
        setStatus(tr("Replies are available in recent direct-chat history only"));
        return false;
    }

    ChatMessage target;
    if (!m_messages.findMessage(peer, messageId, &target)
        || target.id.isEmpty() || target.body.trimmed().isEmpty()
        || !target.outOfBandUrl.isEmpty()
        || target.status == ChatMessageStatus::Queued
        || target.status == ChatMessageStatus::Sending
        || target.status == ChatMessageStatus::Failed
        || target.encryptionState == ChatMessageEncryptionState::DecryptionFailed) {
        setStatus(tr("This message cannot be used as a reply target"));
        return false;
    }

    m_replyTargetConversation = peer;
    m_replyTargetId = target.id;
    m_replyTargetJid = target.from;
    if (m_replyTargetJid.isEmpty())
        m_replyTargetJid = target.outgoing ? m_ownJid : peer;
    m_replyTargetPreview = target.body.simplified().left(180);
    emit replyTargetChanged();
    setStatus(tr("Replying to a message"));
    return true;
}

void ChatController::clearReplyTarget()
{
    if (m_replyTargetId.isEmpty() && m_replyTargetJid.isEmpty()
        && m_replyTargetPreview.isEmpty() && m_replyTargetConversation.isEmpty()) {
        return;
    }
    m_replyTargetConversation.clear();
    m_replyTargetId.clear();
    m_replyTargetJid.clear();
    m_replyTargetPreview.clear();
    emit replyTargetChanged();
}

bool ChatController::sendMessage(const QString &body)
{
    return sendMessageTo(m_selectedPeer, m_selectedIsRoom, body, {});
}

bool ChatController::sendMessageTo(const QString &peer, bool isRoom, const QString &body,
                                   const QString &outOfBandUrl)
{
    const QString text = body.trimmed();
    if (text.isEmpty() || peer.isEmpty())
        return false;
#if ASTERIA_WITH_QXMPP
    if (!isRoom)
        notifyActive();
    const bool sendWithoutOmemo = !isRoom && unencryptedSendingEnabledFor(peer);
    const QString correctionLock = m_ownJid + QChar(0x1f) + peer;
    if (!isRoom && m_messageCorrectionsInFlight.contains(correctionLock)) {
        setStatus(tr("Wait for the message correction to finish before sending another message"));
        return false;
    }
    if (!isRoom && !sendWithoutOmemo && m_client && m_client->isConnected()
        && (!m_omemoReady || !m_omemoManager || m_omemoStorageFailed)) {
        setStatus(tr("OMEMO is not ready; refusing to send this direct message without end-to-end encryption"));
        return false;
    }
    if (!m_client || !m_client->isConnected()) {
        if (isRoom || m_knownRoomJids.contains(peer)) {
            setStatus(tr("Group messages cannot be queued while disconnected; rejoin the room first"));
            return false;
        }
        if (m_ownJid.isEmpty() || !m_historyStore.isOpen()) {
            setStatus(tr("Cannot queue this message because local history is unavailable"));
            return false;
        }

        const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
        ChatMessage queued {m_ownJid, peer, text, id, QDateTime::currentDateTimeUtc(),
                            true, false, false, peer, outOfBandUrl};
        queued.status = ChatMessageStatus::Queued;
        queued.encryptionState = sendWithoutOmemo
            ? ChatMessageEncryptionState::NotEncrypted
            : ChatMessageEncryptionState::Pending;
        queued.markerId = id;
        if (m_replyTargetConversation == peer && !m_replyTargetId.isEmpty()
            && outOfBandUrl.isEmpty()) {
            queued.replyToId = m_replyTargetId;
            queued.replyToJid = m_replyTargetJid;
            queued.replyPreview = m_replyTargetPreview;
        }
        if (!m_messages.append(queued))
            return false;

        QString historyError;
        if (!m_historyStore.saveMessage(m_ownJid, queued, &historyError)) {
            m_messages.setMessageStatus(peer, id, ChatMessageStatus::Failed);
            setStatus(tr("Could not queue message locally: %1").arg(historyError));
            return false;
        }
        if (outOfBandUrl.isEmpty())
            clearReplyTarget();
        setStatus(tr("Message queued locally; it will be sent when the account reconnects"));
        return true;
    }

    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QDateTime sentAt = QDateTime::currentDateTimeUtc();

    QXmppMessage message;
    message.setTo(peer);
    message.setBody(text);
    message.setId(id);
    message.setOriginId(id);
    if (!outOfBandUrl.isEmpty())
        message.setOutOfBandUrl(outOfBandUrl);
    message.setType(isRoom ? QXmppMessage::GroupChat : QXmppMessage::Chat);
    if (!isRoom)
        message.setReceiptRequested(true);

    if (isRoom) {
        if (!m_mucManager) {
            setStatus(tr("The group chat is no longer joined"));
            return false;
        }
        auto room = m_mucManager->findRoom(peer);
        if (!room || !room->joined().value()) {
            setStatus(tr("The group chat is no longer joined"));
            return false;
        }

        setStatus(tr("Sending message…"));
        room->sendMessage(std::move(message)).then(this, [this, peer, id, text, sentAt, outOfBandUrl](auto result) {
            if (const auto *error = std::get_if<QXmppError>(&result)) {
                setStatus(tr("Could not send group message: %1").arg(error->description));
                return;
            }
            const QString localSender = peer + u'/' + m_roomNicknames.value(peer);
            setStatus(tr("Message sent to room"));
            ChatMessage roomMessage {localSender, peer, text, id, sentAt,
                                     true, false, false, peer, outOfBandUrl};
            roomMessage.encryptionState = ChatMessageEncryptionState::NotEncrypted;
            appendMessage(std::move(roomMessage));
        });
    } else {
        ChatMessage outgoing {m_ownJid, peer, text, id, sentAt,
                              true, false, false, peer, outOfBandUrl};
        outgoing.status = ChatMessageStatus::Sending;
        outgoing.encryptionState = sendWithoutOmemo
            ? ChatMessageEncryptionState::NotEncrypted
            : ChatMessageEncryptionState::Pending;
        outgoing.markerId = id;
        if (m_replyTargetConversation == peer && !m_replyTargetId.isEmpty()
            && outOfBandUrl.isEmpty()) {
            outgoing.replyToId = m_replyTargetId;
            outgoing.replyToJid = m_replyTargetJid;
            outgoing.replyPreview = m_replyTargetPreview;
        }
        appendMessage(outgoing);
        sendQueuedMessage(outgoing);
        if (outOfBandUrl.isEmpty())
            clearReplyTarget();
    }
    return true;
#else
    Q_UNUSED(isRoom)
    Q_UNUSED(outOfBandUrl)
    setStatus(tr("XMPP support is unavailable in this build"));
    return false;
#endif
}


bool ChatController::editMessage(const QString &messageId, const QString &body)
{
#if ASTERIA_WITH_QXMPP_OMEMO
    const QString peer = m_selectedPeer.section(u'/', 0, 0);
    const QString correctedBody = body.trimmed();
    if (peer.isEmpty() || m_selectedIsRoom || m_knownRoomJids.contains(peer)) {
        setStatus(tr("Message editing is available for direct conversations only"));
        return false;
    }
    if (correctedBody.isEmpty() || messageId.trimmed().isEmpty()) {
        setStatus(tr("Enter a non-empty correction"));
        return false;
    }
    if (!m_client || !m_client->isConnected() || !m_omemoReady
        || !m_omemoManager || m_omemoStorageFailed || !m_historyStore.isOpen()) {
        setStatus(tr("The protected OMEMO engine and local history must be ready before editing"));
        return false;
    }

    const auto readiness = m_omemoDeviceReadiness.phase(peer);
    if (readiness != Asteria::OmemoDeviceReadiness::Phase::Ready) {
        if (readiness != Asteria::OmemoDeviceReadiness::Phase::Preparing) {
            invalidateOmemoDeviceReadiness(peer);
            prepareOmemoRecipient(peer);
        }
        setStatus(tr("Preparing OMEMO devices and sessions; retry the edit when preparation is complete"));
        return false;
    }

    ChatMessage original;
    QString historyError;
    if (!m_historyStore.loadCorrectableOutgoingMessage(
            m_ownJid, peer, messageId, &original, &historyError)) {
        setStatus(tr("This message cannot be edited: %1").arg(historyError));
        return false;
    }

    const QString correctionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
    const QString account = m_ownJid;
    const quint64 generation = m_sessionGeneration;
    const QString correctionLock = account + QChar(0x1f) + peer;
    if (m_messageCorrectionsInFlight.contains(correctionLock)) {
        setStatus(tr("A correction is already being sent in this conversation"));
        return false;
    }
    const quint64 correctionToken = ++m_messageCorrectionRequestSerial;
    m_messageCorrectionsInFlight.insert(correctionLock, correctionToken);
    QXmppMessage correction;
    correction.setTo(peer);
    correction.setType(QXmppMessage::Chat);
    correction.setId(correctionId);
    correction.setOriginId(correctionId);
    correction.setReplaceId(original.markerId.isEmpty() ? original.id : original.markerId);
    correction.setBody(correctedBody);

    setStatus(tr("Sending encrypted message correction…"));
    m_client->sendSensitive(std::move(correction)).then(
        this, [this, account, peer, correctionLock, correctionToken, generation,
               originalId = original.id, correctedBody](auto result) {
            if (m_messageCorrectionsInFlight.value(correctionLock, 0) != correctionToken)
                return;
            m_messageCorrectionsInFlight.remove(correctionLock);
            if (generation != m_sessionGeneration || m_ownJid != account)
                return;
            if (const auto *error = std::get_if<QXmppError>(&result)) {
                setStatus(tr("Could not send the encrypted correction: %1")
                              .arg(error->description.simplified().left(400)));
                emit messageCorrectionFinished(originalId, false);
                return;
            }

            QString persistenceError;
            const bool persisted = m_historyStore.applyMessageCorrection(
                m_ownJid, peer, originalId, m_ownJid, true, correctedBody,
                ChatMessageEncryptionState::Omemo, &persistenceError);

            if (!persisted) {
                m_messages.applyMessageCorrection(
                    peer, originalId, m_ownJid, true, correctedBody,
                    ChatMessageEncryptionState::Omemo);
                m_historySearchResults.applyMessageCorrection(
                    peer, originalId, m_ownJid, true, correctedBody,
                    ChatMessageEncryptionState::Omemo);
                setStatus(tr("The correction was sent, but local history could not be updated: %1")
                              .arg(persistenceError));
                emit messageCorrectionFinished(originalId, true);
                return;
            }

            if (m_historySearchActive)
                clearLocalHistorySearch();
            m_messages.applyMessageCorrection(
                peer, originalId, m_ownJid, true, correctedBody,
                ChatMessageEncryptionState::Omemo);
            if (peer == m_selectedPeer) {
                if (m_historyContextActive) {
                    m_historyContextActive = false;
                    emit historyContextChanged();
                }
                m_messages.clearAll();
                restoreLocalHistory(peer);
            }
            setStatus(tr("Message correction sent and saved"));
            emit messageCorrectionFinished(originalId, true);
        });
    return true;
#else
    Q_UNUSED(messageId)
    Q_UNUSED(body)
    setStatus(tr("Encrypted message editing requires the QXmpp OMEMO component"));
    return false;
#endif
}

bool ChatController::applyIncomingMessageCorrection(const QXmppMessage &message,
                                                     const QString &peer, bool outgoing)
{
#if ASTERIA_WITH_QXMPP
    if (message.type() != QXmppMessage::Chat || message.replaceId().isEmpty()
        || message.body().isEmpty() || !message.outOfBandUrl().isEmpty()) {
        setStatus(tr("This correction is not an eligible direct plain-text message"));
        return false;
    }

    ChatMessageEncryptionState encryptionState = ChatMessageEncryptionState::NotEncrypted;
#if ASTERIA_WITH_QXMPP_OMEMO
    encryptionState = Asteria::messageEncryptionStateForXmppMessage(message);
#else
    if (!message.encryptionMethodNs().isEmpty())
        encryptionState = ChatMessageEncryptionState::OtherEncryption;
#endif

    QString error;
    if (!m_historyStore.applyMessageCorrection(
            m_ownJid, peer, message.replaceId(),
            outgoing ? m_ownJid : peer, outgoing, message.body(),
            encryptionState, &error)) {
        setStatus(tr("Ignored an invalid message correction: %1").arg(error));
        return false;
    }

    if (m_historySearchActive)
        clearLocalHistorySearch();
    m_messages.applyMessageCorrection(
        peer, message.replaceId(), outgoing ? m_ownJid : peer, outgoing,
        message.body(), encryptionState);
    if (peer == m_selectedPeer) {
        m_messages.clearAll();
        if (m_historyContextActive) {
            m_historyContextActive = false;
            emit historyContextChanged();
        }
        restoreLocalHistory(peer);
    }
    setStatus(tr("A message was edited"));
    return true;
#else
    Q_UNUSED(message)
    Q_UNUSED(peer)
    Q_UNUSED(outgoing)
    return false;
#endif
}

void ChatController::uploadFile(const QUrl &localFileUrl)
{
#if ASTERIA_WITH_QXMPP
    if (!m_client || !m_client->isConnected() || !m_httpUploadManager) {
        setStatus(tr("Connect an XMPP account before uploading a file"));
        return;
    }
    if (m_selectedPeer.isEmpty()) {
        setStatus(tr("Select a conversation before uploading a file"));
        return;
    }
    if (m_uploading) {
        setStatus(tr("A file upload is already in progress"));
        return;
    }
    if (!localFileUrl.isLocalFile()) {
        setStatus(tr("Choose a local file to upload"));
        return;
    }

    const QFileInfo fileInfo(localFileUrl.toLocalFile());
    if (!fileInfo.exists() || !fileInfo.isFile() || !fileInfo.isReadable()) {
        setStatus(tr("The selected file cannot be read"));
        return;
    }
    if (m_httpUploadManager->support() == QXmppHttpUploadManager::Support::Unsupported) {
        setStatus(tr("This XMPP server does not advertise HTTP file upload"));
        return;
    }

    const QString peer = m_selectedPeer;
    const bool isRoom = m_selectedIsRoom;
    const QString accountJid = m_ownJid;
    const quint64 sessionGeneration = m_sessionGeneration;
    m_activeUpload = m_httpUploadManager->uploadFile(fileInfo);
    if (!m_activeUpload) {
        setStatus(tr("The file upload could not be started"));
        return;
    }

    setUploadProgress(0.0);
    setUploading(true);
    setStatus(tr("Uploading %1…").arg(fileInfo.fileName()));

    connect(m_activeUpload.get(), &QXmppHttpUpload::progressChanged,
            this, [this] {
                if (m_activeUpload)
                    setUploadProgress(m_activeUpload->progress());
            });
    connect(m_activeUpload.get(), &QXmppHttpUpload::finished,
            this, [this, peer, isRoom, accountJid, sessionGeneration, fileInfo](const QXmppHttpUpload::Result &result) {
                const auto completedUpload = m_activeUpload;
                m_activeUpload.reset();
                setUploading(false);
                setUploadProgress(0.0);
                Q_UNUSED(completedUpload)

                if (const auto *url = std::get_if<QUrl>(&result)) {
                    if (sessionGeneration != m_sessionGeneration || accountJid != m_ownJid) {
                        setStatus(tr("The account changed during upload; the share link was not sent"));
                        return;
                    }
                    if (url->scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0) {
                        setStatus(tr("The file service returned an insecure link; it was not shared"));
                        return;
                    }
                    const QString shareMessage = QStringLiteral("%1\n%2")
                        .arg(fileInfo.fileName(), url->toString());
                    sendMessageTo(peer, isRoom, shareMessage, url->toString());
                    return;
                }
                if (const auto *error = std::get_if<QXmppError>(&result)) {
                    setStatus(tr("File upload failed: %1").arg(error->description));
                    return;
                }
                setStatus(tr("File upload was cancelled"));
            });
#else
    Q_UNUSED(localFileUrl)
    setStatus(tr("File upload support is unavailable in this build"));
#endif
}

void ChatController::cancelFileUpload()
{
#if ASTERIA_WITH_QXMPP
    if (m_activeUpload)
        m_activeUpload->cancel();
#endif
}


void ChatController::writeDownloadChunk()
{
    if (!m_activeDownload || !m_downloadFile || !m_downloadFailureReason.isEmpty())
        return;

    while (m_activeDownload->bytesAvailable() > 0) {
        const QByteArray chunk = m_activeDownload->read(64 * 1024);
        if (chunk.isEmpty())
            return;

        if (m_downloadedBytes + chunk.size() > MaxDownloadBytes) {
            m_downloadFailureReason = tr("The file exceeds the 256 MiB download limit");
            m_activeDownload->abort();
            return;
        }

        if (m_downloadFile->write(chunk) != chunk.size()) {
            m_downloadFailureReason = tr("The downloaded file could not be written");
            m_activeDownload->abort();
            return;
        }
        m_downloadedBytes += chunk.size();
    }
}

void ChatController::downloadFile(const QUrl &remoteUrl, const QUrl &localFileUrl)
{
    if (m_downloading) {
        setStatus(tr("A file download is already in progress"));
        return;
    }
    if (!remoteUrl.isValid()
        || remoteUrl.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0
        || remoteUrl.host().isEmpty()
        || !remoteUrl.userInfo().isEmpty()) {
        setStatus(tr("Only HTTPS file links without embedded credentials can be downloaded"));
        return;
    }
    if (!localFileUrl.isLocalFile() || localFileUrl.toLocalFile().isEmpty()) {
        setStatus(tr("Choose a local destination for the downloaded file"));
        return;
    }

    const QFileInfo destinationInfo(localFileUrl.toLocalFile());
    if (destinationInfo.fileName().isEmpty()) {
        setStatus(tr("Choose a filename for the downloaded file"));
        return;
    }

    auto saveFile = std::make_unique<QSaveFile>(localFileUrl.toLocalFile());
    saveFile->setDirectWriteFallback(false);
    if (!saveFile->open(QIODevice::WriteOnly)) {
        setStatus(tr("Could not create the destination file: %1").arg(saveFile->errorString()));
        return;
    }

    QNetworkRequest request(remoteUrl);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                         QNetworkRequest::NoLessSafeRedirectPolicy);
    request.setTransferTimeout(60'000);

    m_downloadFile = std::move(saveFile);
    m_downloadedBytes = 0;
    m_downloadFailureReason.clear();
    setDownloadProgress(0.0);
    setDownloading(true);
    setStatus(tr("Downloading file…"));

    m_activeDownload = m_networkAccessManager->get(request);
    connect(m_activeDownload, &QIODevice::readyRead,
            this, &ChatController::writeDownloadChunk);
    connect(m_activeDownload, &QNetworkReply::downloadProgress, this,
            [this](qint64 received, qint64 total) {
                if (total > MaxDownloadBytes) {
                    m_downloadFailureReason = tr("The file exceeds the 256 MiB download limit");
                    if (m_activeDownload)
                        m_activeDownload->abort();
                    return;
                }
                if (total > 0)
                    setDownloadProgress(static_cast<qreal>(received) / static_cast<qreal>(total));
            });
    connect(m_activeDownload, &QNetworkReply::metaDataChanged, this, [this] {
        if (!m_activeDownload)
            return;
        const QVariant length = m_activeDownload->header(QNetworkRequest::ContentLengthHeader);
        if (length.isValid() && length.toLongLong() > MaxDownloadBytes) {
            m_downloadFailureReason = tr("The file exceeds the 256 MiB download limit");
            m_activeDownload->abort();
        }
    });
    connect(m_activeDownload, &QNetworkReply::finished, this, [this] {
        QNetworkReply *reply = m_activeDownload;
        if (!reply)
            return;

        writeDownloadChunk();
        m_activeDownload = nullptr;
        reply->deleteLater();

        const auto fail = [this](const QString &reason) {
            if (m_downloadFile)
                m_downloadFile->cancelWriting();
            m_downloadFile.reset();
            m_downloadedBytes = 0;
            m_downloadFailureReason.clear();
            setDownloading(false);
            setDownloadProgress(0.0);
            setStatus(reason);
        };

        if (!m_downloadFailureReason.isEmpty()) {
            const QString reason = m_downloadFailureReason;
            fail(reason);
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            fail(tr("Download failed: %1").arg(reply->errorString()));
            return;
        }
        const int statusCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (statusCode < 200 || statusCode >= 300) {
            fail(tr("The file server returned HTTP status %1").arg(statusCode));
            return;
        }
        const QUrl finalUrl = reply->url();
        if (finalUrl.scheme().compare(QStringLiteral("https"), Qt::CaseInsensitive) != 0
            || finalUrl.host().isEmpty() || !finalUrl.userInfo().isEmpty()) {
            fail(tr("The download redirected to an insecure URL"));
            return;
        }
        if (!m_downloadFile || !m_downloadFile->commit()) {
            fail(tr("Could not save the downloaded file"));
            return;
        }

        m_downloadFile.reset();
        m_downloadedBytes = 0;
        setDownloading(false);
        setDownloadProgress(1.0);
        setStatus(tr("File downloaded successfully"));
    });
}

void ChatController::cancelFileDownload()
{
    if (!m_activeDownload)
        return;
    m_downloadFailureReason = tr("Download cancelled");
    m_activeDownload->abort();
}


bool ChatController::networkDefinitelyDisconnected() const
{
    if (!m_networkInformation
        || !m_networkInformation->supports(QNetworkInformation::Feature::Reachability))
        return false;

    Asteria::NetworkReachabilityHint hint = Asteria::NetworkReachabilityHint::Unknown;
    switch (m_networkInformation->reachability()) {
    case QNetworkInformation::Reachability::Unknown:
        hint = Asteria::NetworkReachabilityHint::Unknown;
        break;
    case QNetworkInformation::Reachability::Disconnected:
        hint = Asteria::NetworkReachabilityHint::Disconnected;
        break;
    case QNetworkInformation::Reachability::Local:
        hint = Asteria::NetworkReachabilityHint::Local;
        break;
    case QNetworkInformation::Reachability::Site:
        hint = Asteria::NetworkReachabilityHint::Site;
        break;
    case QNetworkInformation::Reachability::Online:
        hint = Asteria::NetworkReachabilityHint::Online;
        break;
    }
    return Asteria::shouldPauseAutomaticMessageRetries(hint);
}

void ChatController::rescheduleAutomaticMessageRetries()
{
#if ASTERIA_WITH_QXMPP
    if (m_pendingAutomaticRetries.isEmpty() || !m_client || !m_client->isConnected()
        || networkDefinitelyDisconnected()) {
        m_messageRetryTimer.stop();
        return;
    }

    const qint64 now = m_messageRetryClock.elapsed();
    qint64 nextDelay = -1;
    for (const QString &messageId : m_pendingAutomaticRetries) {
        const qint64 remaining = qMax<qint64>(
            0, m_automaticRetryDueMs.value(messageId, now) - now);
        if (nextDelay < 0 || remaining < nextDelay)
            nextDelay = remaining;
    }

    if (nextDelay >= 0)
        m_messageRetryTimer.start(static_cast<int>(qMin<qint64>(nextDelay, 60000)));
#else
    m_messageRetryTimer.stop();
#endif
}

void ChatController::scheduleAutomaticMessageRetry(const ChatMessage &message, int attempt)
{
    if (message.id.isEmpty() || !Asteria::isAutomaticMessageRetryAllowed(attempt))
        return;

    const int delay = Asteria::automaticMessageRetryDelayMs(attempt);
    m_pendingAutomaticRetries.insert(message.id);
    m_automaticRetryDueMs.insert(message.id, m_messageRetryClock.elapsed() + delay);
    rescheduleAutomaticMessageRetries();
}

void ChatController::flushQueuedMessages()
{
#if ASTERIA_WITH_QXMPP
    if (!m_client || !m_client->isConnected() || m_ownJid.isEmpty()
        || !m_historyStore.isOpen()) {
        rescheduleAutomaticMessageRetries();
        return;
    }

    QString error;
    const auto queuedMessages = m_historyStore.loadQueuedMessages(m_ownJid, 250, &error);
    if (!error.isEmpty()) {
        setStatus(tr("Could not load queued messages: %1").arg(error));
        rescheduleAutomaticMessageRetries();
        return;
    }

    const qint64 now = m_messageRetryClock.elapsed();
    for (const auto &message : queuedMessages) {
        if (m_pendingAutomaticRetries.contains(message.id)) {
            if (m_automaticRetryDueMs.value(message.id, now) > now)
                continue;
            m_pendingAutomaticRetries.remove(message.id);
            m_automaticRetryDueMs.remove(message.id);
        }
        sendQueuedMessage(message);
    }
    rescheduleAutomaticMessageRetries();
#endif
}

void ChatController::sendQueuedMessage(const ChatMessage &message)
{
#if ASTERIA_WITH_QXMPP
    if (!m_client || !m_client->isConnected() || !message.outgoing
        || message.id.isEmpty() || message.to.isEmpty()
        || m_outgoingSendGenerations.contains(message.id)) {
        return;
    }
    if (message.encryptionState == ChatMessageEncryptionState::NotEncrypted) {
        sendQueuedMessageDirect(message, true);
        return;
    }
#if ASTERIA_WITH_QXMPP_OMEMO
    if (!m_omemoReady || !m_omemoManager || m_omemoStorageFailed) {
        setStatus(tr("OMEMO is not ready; refusing to send a queued direct message without end-to-end encryption"));
        return;
    }

    const QString peer = message.to.section(u'/', 0, 0);
    const auto markQueued = [this, message, peer] {
        if (!m_historyStore.isOpen()) {
            const QString reason = tr("Local message history is unavailable; the message was not sent");
            m_messages.setMessageStatus(peer, message.id, ChatMessageStatus::Failed, reason);
            m_historySearchResults.setMessageStatus(peer, message.id, ChatMessageStatus::Failed, reason);
            setStatus(reason);
            return false;
        }
        QString historyError;
        if (!m_historyStore.updateMessageStatus(
                m_ownJid, peer, message.id, ChatMessageStatus::Queued, &historyError)) {
            const QString reason = tr("Could not defer message until OMEMO device preparation completes: %1")
                                       .arg(historyError);
            m_messages.setMessageStatus(peer, message.id, ChatMessageStatus::Failed, reason);
            m_historySearchResults.setMessageStatus(peer, message.id, ChatMessageStatus::Failed, reason);
            setStatus(reason);
            return false;
        }
        m_messages.setMessageStatus(peer, message.id, ChatMessageStatus::Queued);
        m_historySearchResults.setMessageStatus(peer, message.id, ChatMessageStatus::Queued);
        return true;
    };
    const auto markFailed = [this, message, peer](const QString &reason) {
        const QString boundedReason = reason.simplified().left(512);
        QString historyError;
        if (m_historyStore.isOpen()
            && !m_historyStore.updateMessageStatus(
                m_ownJid, peer, message.id, ChatMessageStatus::Failed,
                &historyError, boundedReason)) {
            setStatus(tr("OMEMO preparation failed and message state could not be saved: %1")
                          .arg(historyError));
            return;
        }
        m_messages.setMessageStatus(peer, message.id, ChatMessageStatus::Failed, boundedReason);
        m_historySearchResults.setMessageStatus(peer, message.id,
                                                ChatMessageStatus::Failed, boundedReason);
        setStatus(tr("Could not prepare OMEMO for %1: %2").arg(peer, boundedReason));
        if (peer == m_selectedPeer)
            emit omemoDevicesChanged();
    };

    if (m_omemoDeviceReadiness.phase(peer) == Asteria::OmemoDeviceReadiness::Phase::Ready) {
        sendQueuedMessageDirect(message, false);
        return;
    }
    if (!markQueued())
        return;

    if (m_omemoDeviceReadiness.phase(peer) == Asteria::OmemoDeviceReadiness::Phase::Failed) {
        markFailed(m_omemoDeviceReadiness.error(peer));
        return;
    }
    const QString subscriptionFailure = m_omemoDeviceListSubscriptionErrors.value(peer);
    if (!subscriptionFailure.isEmpty()) {
        const quint64 token = m_omemoDeviceReadiness.beginPreparation(peer);
        if (token != 0)
            m_omemoDeviceReadiness.failPreparation(peer, token, subscriptionFailure);
        markFailed(subscriptionFailure);
        return;
    }
    if (m_omemoDeviceReadiness.phase(peer) == Asteria::OmemoDeviceReadiness::Phase::Preparing)
        return;

    prepareOmemoRecipient(peer);
#else
    setStatus(tr("OMEMO support is unavailable in this build; the encrypted message remains queued"));
#endif
#else
    Q_UNUSED(message)
#endif
}

void ChatController::prepareOmemoRecipient(const QString &peer)
{
#if ASTERIA_WITH_QXMPP_OMEMO
    if (peer.isEmpty() || !m_client || !m_client->isConnected()
        || !m_omemoManager || !m_omemoReady || m_omemoStorageFailed) {
        return;
    }

    const quint64 token = m_omemoDeviceReadiness.beginPreparation(peer);
    if (token == 0)
        return;
    if (peer == m_selectedPeer)
        emit omemoDevicesChanged();

    const quint64 generation = m_sessionGeneration;
    auto *manager = m_omemoManager;
    const auto isCurrent = [this, peer, token, generation, manager] {
        return generation == m_sessionGeneration
            && manager == m_omemoManager
            && m_client && m_client->isConnected()
            && m_omemoReady && !m_omemoStorageFailed
            && m_omemoDeviceReadiness.isCurrent(peer, token);
    };
    const auto failPreparation = [this, peer, token, isCurrent](const QString &reason) {
        if (!isCurrent() || !m_omemoDeviceReadiness.failPreparation(peer, token, reason))
            return;
        if (peer == m_selectedPeer)
            emit omemoDevicesChanged();
        setStatus(tr("Could not prepare OMEMO devices for %1: %2")
                      .arg(peer, reason.simplified().left(512)));
        flushQueuedMessages();
    };

    const auto requestAndBuildSessions = [this, peer, token, manager, isCurrent, failPreparation] {
        if (!isCurrent())
            return;

        manager->requestDeviceLists({peer}).then(
            this, [this, peer, token, manager, isCurrent, failPreparation](auto results) {
                if (!isCurrent())
                    return;

                bool resultFound = false;
                for (const auto &entry : results) {
                    if (entry.jid != peer)
                        continue;
                    resultFound = true;
                    if (const auto *error = std::get_if<QXmppError>(&entry.result)) {
                        failPreparation(tr("Device-list request failed: %1").arg(error->description));
                        return;
                    }
                    break;
                }
                if (!resultFound) {
                    failPreparation(tr("The server returned no result for the device-list request"));
                    return;
                }

                manager->buildMissingSessions({peer}).then(
                    this, [this, peer, token, manager, isCurrent, failPreparation] {
                        if (!isCurrent())
                            return;

                        const QString dataError = m_omemoStorage
                            ? m_omemoStorage->lastError()
                            : tr("The encrypted OMEMO record store is unavailable");
                        const QString trustError = m_omemoTrustStorage
                            ? m_omemoTrustStorage->lastError()
                            : tr("The encrypted OMEMO trust store is unavailable");
                        if (!dataError.isEmpty() || !trustError.isEmpty() || m_omemoStorageFailed) {
                            failPreparation(!dataError.isEmpty() ? dataError
                                : (!trustError.isEmpty() ? trustError
                                                        : tr("The encrypted OMEMO stores reported a failure")));
                            return;
                        }

                        manager->devices({peer}).then(
                            this, [this, peer, token, isCurrent, failPreparation](auto devices) {
                                if (!isCurrent())
                                    return;
                                if (devices.isEmpty()) {
                                    failPreparation(tr("The contact has no discoverable OMEMO devices"));
                                    return;
                                }

                                if (!m_omemoDeviceReadiness.completePreparation(peer, token))
                                    return;
                                if (peer == m_selectedPeer)
                                    emit omemoDevicesChanged();
                                setStatus(tr("OMEMO device list and sessions are ready for %1").arg(peer));
                                flushQueuedMessages();
                            });
                    });
            });
    };

    const QString subscription = m_contactSubscriptions.value(peer).toString();
    const bool presenceAlreadyCoversDeviceList =
        subscription == QStringLiteral("to") || subscription == QStringLiteral("both");
    if (presenceAlreadyCoversDeviceList || m_omemoDeviceListSubscriptions.contains(peer)) {
        requestAndBuildSessions();
        return;
    }

    // A roster-wide subscription may already be in flight. Its completion
    // wakes the queue, which can then request the actual list and build sessions.
    if (m_omemoDeviceListSubscriptionsInFlight.contains(peer)) {
        invalidateOmemoDeviceReadiness(peer);
        return;
    }

    m_omemoDeviceListSubscriptionsInFlight.insert(peer);
    manager->subscribeToDeviceLists({peer}).then(
        this, [this, peer, manager, isCurrent, failPreparation,
               requestAndBuildSessions](auto results) {
            if (!isCurrent() || manager != m_omemoManager)
                return;
            m_omemoDeviceListSubscriptionsInFlight.remove(peer);

            bool resultFound = false;
            QString failure;
            for (const auto &entry : results) {
                if (entry.jid != peer)
                    continue;
                resultFound = true;
                if (const auto *error = std::get_if<QXmppError>(&entry.result))
                    failure = error->description;
                break;
            }
            if (!resultFound)
                failure = tr("The server returned no result for the device-list subscription");

            if (!failure.isEmpty()) {
                m_omemoDeviceListSubscriptionErrors.insert(peer, failure);
                failPreparation(failure);
                return;
            }

            m_omemoDeviceListSubscriptions.insert(peer);
            m_omemoDeviceListSubscriptionErrors.remove(peer);
            requestAndBuildSessions();
        });
#else
    Q_UNUSED(peer)
#endif
}

void ChatController::sendQueuedMessageDirect(const ChatMessage &message, bool unencrypted)
{
#if ASTERIA_WITH_QXMPP
    if (!m_client || !m_client->isConnected() || !message.outgoing
        || message.id.isEmpty() || message.to.isEmpty()
        || m_outgoingSendGenerations.contains(message.id))
        return;

    const QString peer = message.to.section(u'/', 0, 0);
    const quint64 generation = m_sessionGeneration;
    const ChatMessageEncryptionState sendingEncryptionState = unencrypted
        ? ChatMessageEncryptionState::NotEncrypted
        : ChatMessageEncryptionState::Pending;
    if (m_historyStore.isOpen()) {
        QString encryptionError;
        if (!m_historyStore.updateOutgoingMessageEncryptionState(
                m_ownJid, peer, message.id, sendingEncryptionState,
                &encryptionError)) {
            setStatus(tr("Could not persist the pending OMEMO state: %1").arg(encryptionError));
            return;
        }
        QString historyError;
        if (!m_historyStore.updateMessageStatus(m_ownJid, peer, message.id,
                                                ChatMessageStatus::Sending, &historyError)) {
            setStatus(tr("Could not update queued message state: %1").arg(historyError));
            return;
        }
    }

    m_messages.setMessageEncryptionState(peer, message.id, sendingEncryptionState);
    m_historySearchResults.setMessageEncryptionState(peer, message.id, sendingEncryptionState);
    m_messages.setMessageStatus(peer, message.id, ChatMessageStatus::Sending);
    m_historySearchResults.setMessageStatus(peer, message.id, ChatMessageStatus::Sending);
    m_outgoingSendGenerations.insert(message.id, generation);

    QXmppMessage stanza;
    stanza.setTo(peer);
    stanza.setBody(message.body);
    stanza.setId(message.id);
    stanza.setOriginId(message.id);
    stanza.setType(QXmppMessage::Chat);
    stanza.setReceiptRequested(true);
    stanza.setMarkable(true);
    if (!message.outOfBandUrl.isEmpty())
        stanza.setOutOfBandUrl(message.outOfBandUrl);
    if (!message.replyToId.isEmpty()) {
        QXmpp::Reply reply;
        reply.id = message.replyToId;
        reply.to = message.replyToJid;
        stanza.setReply(reply);
    }

    auto sendTask = unencrypted
        ? m_client->send(std::move(stanza))
        : m_client->sendSensitive(std::move(stanza));
    sendTask.then(
        this, [this, peer, id = message.id, generation, message, unencrypted](auto result) {
            if (m_outgoingSendGenerations.value(id, 0) != generation)
                return;
            m_outgoingSendGenerations.remove(id);
            if (generation != m_sessionGeneration || !m_client || !m_client->isConnected())
                return;

            const auto updateEncryptionState = [this, peer, id](ChatMessageEncryptionState state) {
                if (m_historyStore.isOpen()) {
                    QString historyError;
                    if (!m_historyStore.updateOutgoingMessageEncryptionState(
                            m_ownJid, peer, id, state, &historyError)) {
                        setStatus(tr("Message encryption state could not be saved: %1")
                                      .arg(historyError));
                        return;
                    }
                }
                m_messages.setMessageEncryptionState(peer, id, state);
                m_historySearchResults.setMessageEncryptionState(peer, id, state);
            };

            ChatMessageStatus nextStatus = ChatMessageStatus::Sent;
            QString nextText = tr("Message sent; awaiting delivery receipt");
            QString failureReason;
            if (const auto *error = std::get_if<QXmppError>(&result)) {
                nextStatus = ChatMessageStatus::Failed;
                const QString detail = error->description.simplified().left(400);
                const QString diagnostic = detail.isEmpty()
                    ? tr("No additional error details were provided")
                    : detail;

                Asteria::MessageSendErrorKind errorKind =
                    Asteria::MessageSendErrorKind::Unknown;
                if (const auto typedError = error->template value<QXmpp::SendError>()) {
                    switch (*typedError) {
                    case QXmpp::SendError::SocketWriteError:
                        errorKind = Asteria::MessageSendErrorKind::SocketWrite;
                        break;
                    case QXmpp::SendError::Disconnected:
                        errorKind = Asteria::MessageSendErrorKind::Disconnected;
                        break;
                    case QXmpp::SendError::EncryptionError:
                        errorKind = Asteria::MessageSendErrorKind::Encryption;
                        break;
                    }
                }

                const auto category = Asteria::classifyMessageSendFailure(errorKind);
                if (category == Asteria::MessageSendFailureCategory::TemporaryConnection) {
                    const int retryAttempt = m_automaticRetryAttempts.value(id, 0) + 1;
                    if (Asteria::isAutomaticMessageRetryAllowed(retryAttempt)
                        && m_historyStore.isOpen()) {
                        QString historyError;
                        if (m_historyStore.updateMessageStatus(
                                m_ownJid, peer, id, ChatMessageStatus::Queued, &historyError)) {
                            m_automaticRetryAttempts.insert(id, retryAttempt);
                            m_messages.setMessageStatus(peer, id, ChatMessageStatus::Queued);
                            m_historySearchResults.setMessageStatus(
                                peer, id, ChatMessageStatus::Queued);
                            scheduleAutomaticMessageRetry(message, retryAttempt);

                            if (networkDefinitelyDisconnected()) {
                                setStatus(tr("Temporary connection failure; waiting for network connectivity before retrying"));
                            } else {
                                const int delaySeconds =
                                    (Asteria::automaticMessageRetryDelayMs(retryAttempt) + 999) / 1000;
                                setStatus(tr("Temporary connection failure; retrying in %1 seconds (attempt %2 of %3)")
                                              .arg(delaySeconds)
                                              .arg(retryAttempt)
                                              .arg(Asteria::MaximumAutomaticMessageRetries));
                            }
                            return;
                        }
                        failureReason = tr("Temporary connection failure: %1").arg(diagnostic);
                        nextText = tr("Message state could not be saved: %1").arg(historyError);
                    } else if (Asteria::isAutomaticMessageRetryAllowed(retryAttempt)) {
                        failureReason = tr("Temporary connection failure: %1").arg(diagnostic);
                    } else {
                        failureReason = tr("Temporary connection failure after %1 automatic retries: %2")
                                            .arg(Asteria::MaximumAutomaticMessageRetries)
                                            .arg(diagnostic);
                    }
                    if (!unencrypted)
                        updateEncryptionState(ChatMessageEncryptionState::Unknown);
                } else if (category == Asteria::MessageSendFailureCategory::EncryptionRequiresAttention) {
                    failureReason = tr("Encryption failure: %1").arg(diagnostic);
                    if (!unencrypted)
                        updateEncryptionState(ChatMessageEncryptionState::EncryptionFailed);
                } else {
                    failureReason = tr("Unclassified send failure: %1").arg(diagnostic);
                    if (!unencrypted)
                        updateEncryptionState(ChatMessageEncryptionState::Unknown);
                }
                failureReason = failureReason.left(512);
                if (nextText == tr("Message sent; awaiting delivery receipt"))
                    nextText = tr("Could not send message: %1").arg(failureReason);
            } else {
                m_automaticRetryAttempts.remove(id);
                m_pendingAutomaticRetries.remove(id);
                m_automaticRetryDueMs.remove(id);
                updateEncryptionState(unencrypted
                    ? ChatMessageEncryptionState::NotEncrypted
                    : ChatMessageEncryptionState::Omemo);
            }

            QString historyError;
            if (m_historyStore.isOpen()
                && !m_historyStore.updateMessageStatus(m_ownJid, peer, id,
                                                       nextStatus, &historyError, failureReason)) {
                setStatus(tr("Message state could not be saved: %1").arg(historyError));
                return;
            }
            m_automaticRetryAttempts.remove(id);
            m_pendingAutomaticRetries.remove(id);
            m_automaticRetryDueMs.remove(id);
            m_messages.setMessageStatus(peer, id, nextStatus, failureReason);
            m_historySearchResults.setMessageStatus(peer, id, nextStatus, failureReason);
            rescheduleAutomaticMessageRetries();
            setStatus(nextText);
        });
#else
    Q_UNUSED(message)
#endif
}

void ChatController::requeueSendingMessages(const QString &accountJid)
{
    if (accountJid.isEmpty() || !m_historyStore.isOpen())
        return;

    QString error;
    if (!m_historyStore.requeueSendingMessages(accountJid, &error)) {
        setStatus(tr("Could not recover queued messages: %1").arg(error));
        return;
    }

    const auto queuedMessages = m_historyStore.loadQueuedMessages(accountJid, 1000, &error);
    if (!error.isEmpty()) {
        setStatus(tr("Could not reload queued messages: %1").arg(error));
        return;
    }
    for (const auto &message : queuedMessages) {
        m_messages.setMessageStatus(message.to, message.id, ChatMessageStatus::Queued);
        m_historySearchResults.setMessageStatus(message.to, message.id, ChatMessageStatus::Queued);
    }
}

void ChatController::appendMessage(ChatMessage message)
{
    if (message.delivered)
        message.status = ChatMessageStatus::Delivered;
    else if (!message.outgoing)
        message.status = ChatMessageStatus::Received;

    if (!m_messages.append(message))
        return;

    if (m_ownJid.isEmpty())
        return;
    if (!m_historyStore.isOpen()) {
        setStatus(tr("Local history is unavailable; this message will not survive an application restart"));
        return;
    }

    QString error;
    if (!m_historyStore.saveMessage(m_ownJid, message, &error))
        setStatus(tr("Could not save message to local history: %1").arg(error));
}

void ChatController::restoreLocalHistory(const QString &peer)
{
    if (m_ownJid.isEmpty() || peer.isEmpty())
        return;
    if (!m_historyStore.isOpen()) {
        setStatus(tr("Local history is unavailable; previously saved messages could not be loaded"));
        return;
    }

    QString error;
    const auto messages = m_historyStore.loadMessages(m_ownJid, peer, 500, &error);
    if (!error.isEmpty()) {
        setStatus(tr("Could not load local history: %1").arg(error));
        return;
    }

    for (const auto &message : messages)
        m_messages.append(message);
}

#if ASTERIA_WITH_QXMPP
QString messageBodyWithOutOfBandUrl(const QXmppMessage &message)
{
    QString body = message.body();
    const QString url = message.outOfBandUrl();
    if (!url.isEmpty() && !body.contains(url)) {
        if (!body.isEmpty())
            body += u'\n';
        body += url;
    }
    return body;
}

void ChatController::appendArchivedMessage(const QXmppMessage &message, const QString &peer)
{
#if ASTERIA_WITH_QXMPP_OMEMO
    const bool undecryptableOmemo = Asteria::isUndecryptableOmemoTextMessage(message);
#else
    const bool undecryptableOmemo = false;
#endif
    if (!message.replaceId().isEmpty() && !undecryptableOmemo) {
        const bool outgoingCorrection = message.from().section(u'/', 0, 0) == m_ownJid;
        applyIncomingMessageCorrection(message, peer, outgoingCorrection);
        return;
    }
    if (!message.replaceId().isEmpty() && undecryptableOmemo)
        setStatus(tr("An archived encrypted correction could not be decrypted; the original message was left unchanged"));

    QString body = messageBodyWithOutOfBandUrl(message);
    if (body.isEmpty() && undecryptableOmemo)
        body = tr("Encrypted message could not be decrypted on this device");
    if (body.isEmpty())
        return;

    const QString stableId = !message.originId().isEmpty()
        ? message.originId()
        : (!message.id().isEmpty() ? message.id()
           : (message.stanzaIds().isEmpty() ? QString() : message.stanzaIds().constFirst().id));
    const QDateTime timestamp = message.stamp().isValid()
        ? message.stamp() : QDateTime::currentDateTimeUtc();
    ChatMessage archived {message.from(), message.to(), body, stableId,
                          timestamp, message.from().section(u'/', 0, 0) == m_ownJid,
                          false, true, peer, message.outOfBandUrl()};
    archived.markerId = message.id();
    if (const auto reply = message.reply(); reply && !reply->id.isEmpty()) {
        archived.replyToId = reply->id;
        archived.replyToJid = reply->to;
        ChatMessage referenced;
        archived.replyPreview = m_messages.findMessage(peer, reply->id, &referenced)
            ? referenced.body.simplified().left(180)
            : tr("Referenced message is not in local history");
    }
#if ASTERIA_WITH_QXMPP_OMEMO
    archived.encryptionState = Asteria::messageEncryptionStateForXmppMessage(message);
#else
    archived.encryptionState = undecryptableOmemo
        ? ChatMessageEncryptionState::DecryptionFailed
        : (message.encryptionMethodNs().isEmpty()
               ? ChatMessageEncryptionState::NotEncrypted
               : ChatMessageEncryptionState::OtherEncryption);
#endif
    if (undecryptableOmemo) {
        archived.failureReason = tr("This message arrived as OMEMO ciphertext, but this device could not decrypt it. The original content is unavailable.");
    }
    appendMessage(std::move(archived));
}

void ChatController::handleIncomingMessage(const QXmppMessage &message)
{
    // Delivery receipts and displayed markers are metadata stanzas, not chat text.
    if (!message.receiptId().isEmpty())
        return;

    if (message.marker() == QXmppMessage::Displayed && !message.markedId().isEmpty()) {
        const QString peer = message.from().section(u'/', 0, 0);
        const bool visibleMessageUpdated = m_messages.markDisplayed(peer, message.markedId());
        QString historyError;
        if (m_historyStore.isOpen()
            && !m_historyStore.markDisplayed(m_ownJid, peer, message.markedId(), &historyError)) {
            setStatus(tr("Displayed marker received, but local history could not be updated: %1")
                          .arg(historyError));
        } else if (visibleMessageUpdated) {
            setStatus(tr("A contact displayed your message"));
        }
        return;
    }

    if (message.type() == QXmppMessage::Chat && message.state() != QXmppMessage::None) {
        updateRemoteChatState(message.from().section(u'/', 0, 0),
                              static_cast<int>(message.state()));
        if (message.body().isEmpty() && message.outOfBandUrl().isEmpty()
            && message.e2eeFallbackBody().isEmpty()
            && !message.trustMessageElement().has_value()) {
            return;
        }
    }

    #if ASTERIA_WITH_QXMPP_OMEMO
    const bool undecryptableOmemo = Asteria::isUndecryptableOmemoTextMessage(message);
#else
    const bool undecryptableOmemo = false;
#endif
    QString body = messageBodyWithOutOfBandUrl(message);
    if (body.isEmpty() && undecryptableOmemo)
        body = tr("Encrypted message could not be decrypted on this device");
    if (body.isEmpty())
        return;

    const QString from = message.from();
    const QString bareFrom = from.section(u'/', 0, 0);
    const bool isRoomMessage = message.type() == QXmppMessage::GroupChat;
    const QString conversationJid = isRoomMessage
        ? bareFrom
        : (bareFrom == m_ownJid ? message.to().section(u'/', 0, 0) : bareFrom);
    const QString nick = from.section(u'/', 1, 1);
    const bool outgoing = isRoomMessage
        ? (!nick.isEmpty() && m_roomNicknames.value(bareFrom) == nick)
        : (bareFrom == m_ownJid);

    if (!message.replaceId().isEmpty() && !undecryptableOmemo) {
        if (!isRoomMessage)
            applyIncomingMessageCorrection(message, conversationJid, outgoing);
        else
            setStatus(tr("Message corrections in group chats are not supported yet"));
        return;
    }
    if (!message.replaceId().isEmpty() && undecryptableOmemo)
        setStatus(tr("An encrypted message correction could not be decrypted; the original message was left unchanged"));


    if (!bareFrom.isEmpty() && !m_contacts.contains(bareFrom)) {
        m_contacts.append(bareFrom);
        m_contacts.sort(Qt::CaseInsensitive);
        emit contactsChanged();
    }

    const QString stableId = !message.originId().isEmpty()
        ? message.originId()
        : (!message.id().isEmpty() ? message.id()
           : (message.stanzaIds().isEmpty() ? QString() : message.stanzaIds().constFirst().id));
    const QDateTime timestamp = message.stamp().isValid()
        ? message.stamp() : QDateTime::currentDateTimeUtc();
    ChatMessage incoming {from, message.to(), body, stableId,
                          timestamp, outgoing, false, false, conversationJid,
                          message.outOfBandUrl()};
#if ASTERIA_WITH_QXMPP_OMEMO
    incoming.encryptionState = Asteria::messageEncryptionStateForXmppMessage(message);
#else
    incoming.encryptionState = undecryptableOmemo
        ? ChatMessageEncryptionState::DecryptionFailed
        : (message.encryptionMethodNs().isEmpty()
               ? ChatMessageEncryptionState::NotEncrypted
               : ChatMessageEncryptionState::OtherEncryption);
#endif
    incoming.markerId = message.id();
    if (!isRoomMessage) {
        if (const auto reply = message.reply(); reply && !reply->id.isEmpty()) {
            incoming.replyToId = reply->id;
            incoming.replyToJid = reply->to;
            ChatMessage referenced;
            incoming.replyPreview = m_messages.findMessage(conversationJid, reply->id, &referenced)
                ? referenced.body.simplified().left(180)
                : tr("Referenced message is not in local history");
        }
    }
    if (undecryptableOmemo) {
        incoming.failureReason = tr("This message arrived as OMEMO ciphertext, but this device could not decrypt it. The original content is unavailable.");
    }
    incoming.markable = !undecryptableOmemo && message.isMarkable()
        && !outgoing && !isRoomMessage
        && !stableId.isEmpty() && !incoming.markerId.isEmpty();
    appendMessage(std::move(incoming));
}

void ChatController::markMessageDisplayed(const QString &senderJid,
                                          const QString &messageId,
                                          const QString &markerId)
{
#if ASTERIA_WITH_QXMPP
    const QString peer = senderJid.section(u'/', 0, 0);
    if (!m_sendDisplayedMarkersEnabled || !m_client || !m_client->isConnected()
        || m_selectedIsRoom || peer.isEmpty() || peer == m_ownJid || peer != m_selectedPeer
        || messageId.isEmpty() || markerId.isEmpty()
        || !m_messages.isIncomingMarkable(peer, messageId, markerId))
        return;
    // Send at most one marker per conversation at a time. A newer visible
    // message is handled after the persisted frontier advances.
    const QString key = peer;
    if (m_displayedMarkerInFlight.contains(key))
        return;
    m_displayedMarkerInFlight.insert(key);
    QXmppMessage marker;
    marker.setTo(peer);
    marker.setType(QXmppMessage::Chat);
    marker.setMarker(QXmppMessage::Displayed);
    marker.setMarkerId(markerId);
    const quint64 generation = m_sessionGeneration;
    m_client->send(std::move(marker)).then(
        this, [this, peer, messageId, key, generation](auto result) {
            m_displayedMarkerInFlight.remove(key);
            if (generation != m_sessionGeneration || !m_client || !m_client->isConnected())
                return;
            if (const auto *error = std::get_if<QXmppError>(&result)) {
                setStatus(tr("Could not send displayed marker: %1").arg(error->description));
                return;
            }
            m_messages.markIncomingMarkerSent(peer, messageId);
            QString historyError;
            if (!m_historyStore.isOpen()) {
                setStatus(tr("Displayed marker sent, but local history is unavailable"));
            } else if (!m_historyStore.markIncomingMarkerSent(m_ownJid, peer, messageId,
                                                               &historyError)) {
                setStatus(tr("Displayed marker sent, but local history could not be updated: %1")
                              .arg(historyError));
            }
            emit displayedMarkerSent();
        });
#else
    Q_UNUSED(senderJid)
    Q_UNUSED(messageId)
    Q_UNUSED(markerId)
#endif
}
#endif


void ChatController::handleRoomMessage(const QString &roomJid, const QXmppMessage &message)
{
#if ASTERIA_WITH_QXMPP
    if (!message.replaceId().isEmpty()) {
        setStatus(tr("Message corrections in group chats are not supported yet"));
        return;
    }
    #if ASTERIA_WITH_QXMPP_OMEMO
    const bool undecryptableOmemo = Asteria::isUndecryptableOmemoTextMessage(message);
#else
    const bool undecryptableOmemo = false;
#endif
    QString body = messageBodyWithOutOfBandUrl(message);
    if (body.isEmpty() && undecryptableOmemo)
        body = tr("Encrypted message could not be decrypted on this device");
    if (body.isEmpty())
        return;

    const QString nick = message.from().section(u'/', 1, 1);
    const bool outgoing = !nick.isEmpty() && m_roomNicknames.value(roomJid) == nick;
    const QString stableId = !message.originId().isEmpty()
        ? message.originId()
        : (!message.id().isEmpty() ? message.id()
           : (message.stanzaIds().isEmpty() ? QString() : message.stanzaIds().constFirst().id));
    const QDateTime timestamp = message.stamp().isValid()
        ? message.stamp() : QDateTime::currentDateTimeUtc();

    ChatMessage roomMessage {message.from(), message.to(), body, stableId,
                              timestamp, outgoing, false, false, roomJid,
                              message.outOfBandUrl()};
#if ASTERIA_WITH_QXMPP_OMEMO
    roomMessage.encryptionState = Asteria::messageEncryptionStateForXmppMessage(message);
#else
    roomMessage.encryptionState = undecryptableOmemo
        ? ChatMessageEncryptionState::DecryptionFailed
        : (message.encryptionMethodNs().isEmpty()
               ? ChatMessageEncryptionState::NotEncrypted
               : ChatMessageEncryptionState::OtherEncryption);
#endif
    if (undecryptableOmemo) {
        roomMessage.failureReason = tr("This message arrived as OMEMO ciphertext, but this device could not decrypt it. The original content is unavailable.");
    }
    appendMessage(std::move(roomMessage));
#else
    Q_UNUSED(roomJid)
    Q_UNUSED(message)
#endif
}


void ChatController::setLanguage(const QString &localeCode)
{
    bool known = false;
    for (const auto &item : asteriaLanguageCatalog()) {
        if (item.toMap().value(QStringLiteral("code")).toString() == localeCode) {
            known = true;
            break;
        }
    }
    if (!known || m_language == localeCode)
        return;

    QCoreApplication::removeTranslator(&m_translator);
    m_language = localeCode;
    QLocale::setDefault(QLocale(localeCode));

    if (localeCode != QStringLiteral("en_GB")) {
        const QString path = QStringLiteral(":/i18n/asteria_%1.qm").arg(localeCode);
        if (m_translator.load(path))
            QCoreApplication::installTranslator(&m_translator);
        else
            setStatus(tr("No complete translation is bundled for %1; using English UI text").arg(localeCode));
    }

    if (m_engine)
        m_engine->retranslate();
    emit languageChanged();
}
