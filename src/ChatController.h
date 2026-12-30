#pragma once

#include "ArchiveAutoFetchPolicy.h"
#include "ChatHistoryStore.h"
#include "MessageModel.h"
#include "CredentialRequestEpoch.h"
#include "CredentialProviderPolicy.h"
#include "OmemoDeviceReadiness.h"
#include "ChatStatePolicy.h"

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTranslator>
#include <QTimer>
#include <memory>
#include <QProperty>
#include <QVariantList>

class QQmlEngine;
class QUrl;
class QNetworkAccessManager;
class QNetworkReply;
class QNetworkInformation;
class QSaveFile;
class QXmppHttpUpload;
class QXmppHttpUploadManager;
class QXmppClient;
class QXmppAtmManager;
class QXmppOmemoManager;
class QXmppPubSubManager;
class EncryptedOmemoStorage;
class EncryptedOmemoTrustStorage;
class QXmppMessage;
class QXmppMamManager;
class QXmppMessageReceiptManager;
class QXmppMucManagerV2;
class QXmppCarbonManagerV2;
class QXmppDiscoveryManager;
class QXmppRosterManager;
class QXmppVersionManager;

class ChatController final : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
    Q_PROPERTY(bool connecting READ connecting NOTIFY connectingChanged)
    Q_PROPERTY(bool omemoReady READ omemoReady NOTIFY omemoReadyChanged)
    Q_PROPERTY(bool remoteComposing READ remoteComposing NOTIFY chatStateChanged)
    Q_PROPERTY(QString omemoConversationStatus READ omemoConversationStatus NOTIFY omemoDevicesChanged)
    Q_PROPERTY(QVariantList omemoDevices READ omemoDevices NOTIFY omemoDevicesChanged)
    Q_PROPERTY(bool omemoDevicesLoading READ omemoDevicesLoading NOTIFY omemoDevicesChanged)
    Q_PROPERTY(QString omemoDevicesStatus READ omemoDevicesStatus NOTIFY omemoDevicesChanged)
    Q_PROPERTY(QString ownOmemoPublicationStatus READ ownOmemoPublicationStatus NOTIFY omemoDevicesChanged)
    Q_PROPERTY(bool ownOmemoPublicationLoading READ ownOmemoPublicationLoading NOTIFY omemoDevicesChanged)
    Q_PROPERTY(bool ownOmemoDeviceListRepairAvailable READ ownOmemoDeviceListRepairAvailable NOTIFY omemoDevicesChanged)
    Q_PROPERTY(bool omemoTrustDecisionLoading READ omemoTrustDecisionLoading NOTIFY omemoDevicesChanged)
    Q_PROPERTY(bool automaticReconnectEnabled READ automaticReconnectEnabled NOTIFY automaticReconnectEnabledChanged)
    Q_PROPERTY(bool historyLoading READ historyLoading NOTIFY historyLoadingChanged)
    Q_PROPERTY(bool historyHasMore READ historyHasMore NOTIFY historyHasMoreChanged)
    Q_PROPERTY(bool historySearchActive READ historySearchActive NOTIFY historySearchChanged)
    Q_PROPERTY(bool historySearchAcrossConversations READ historySearchAcrossConversations NOTIFY historySearchChanged)
    Q_PROPERTY(bool historyContextActive READ historyContextActive NOTIFY historyContextChanged)
    Q_PROPERTY(bool replyTargetActive READ replyTargetActive NOTIFY replyTargetChanged)
    Q_PROPERTY(QString replyTargetPreview READ replyTargetPreview NOTIFY replyTargetChanged)
    Q_PROPERTY(QString replyTargetSender READ replyTargetSender NOTIFY replyTargetChanged)
    Q_PROPERTY(int historyRetentionDays READ historyRetentionDays NOTIFY historyRetentionChanged)
    Q_PROPERTY(bool scheduledHistoryBackupEnabled READ scheduledHistoryBackupEnabled NOTIFY scheduledHistoryBackupChanged)
    Q_PROPERTY(QString scheduledHistoryBackupDirectory READ scheduledHistoryBackupDirectory NOTIFY scheduledHistoryBackupChanged)
    Q_PROPERTY(QString archiveStartDate READ archiveStartDate NOTIFY archiveDateFiltersChanged)
    Q_PROPERTY(QString archiveEndDate READ archiveEndDate NOTIFY archiveDateFiltersChanged)
    Q_PROPERTY(bool carbonEnabled READ carbonEnabled NOTIFY carbonEnabledChanged)
    Q_PROPERTY(bool sendDisplayedMarkersEnabled READ sendDisplayedMarkersEnabled NOTIFY sendDisplayedMarkersEnabledChanged)
    Q_PROPERTY(bool shareOperatingSystemInfo READ shareOperatingSystemInfo NOTIFY shareOperatingSystemInfoChanged)
    Q_PROPERTY(bool systemKeyringSupported READ systemKeyringSupported CONSTANT)
    Q_PROPERTY(QString credentialProvider READ credentialProvider NOTIFY credentialProviderChanged)
    Q_PROPERTY(bool credentialProviderChoiceRequired READ credentialProviderChoiceRequired NOTIFY credentialProviderChanged)
    Q_PROPERTY(QVariantList secretServiceCollections READ secretServiceCollections NOTIFY secretServiceCollectionsChanged)
    Q_PROPERTY(QString secretServiceCollectionPath READ secretServiceCollectionPath NOTIFY secretServiceCollectionPathChanged)
    Q_PROPERTY(bool secretServiceCollectionsLoading READ secretServiceCollectionsLoading NOTIFY secretServiceCollectionsChanged)
    Q_PROPERTY(bool credentialVaultExists READ credentialVaultExists NOTIFY credentialProviderChanged)
    Q_PROPERTY(bool rememberAccountPassword READ rememberAccountPassword NOTIFY rememberAccountPasswordChanged)
    Q_PROPERTY(QString lastAccountJid READ lastAccountJid NOTIFY lastAccountJidChanged)
    Q_PROPERTY(int knownAccountCount READ knownAccountCount NOTIFY knownAccountJidsChanged)
    Q_PROPERTY(bool selectedIsRoom READ selectedIsRoom NOTIFY selectedIsRoomChanged)
    Q_PROPERTY(QVariantList roomParticipants READ roomParticipants NOTIFY roomParticipantsChanged)
    Q_PROPERTY(QString roomSubject READ roomSubject NOTIFY roomDetailsChanged)
    Q_PROPERTY(QString roomNickname READ roomNickname NOTIFY roomDetailsChanged)
    Q_PROPERTY(bool canChangeRoomSubject READ canChangeRoomSubject NOTIFY roomDetailsChanged)
    Q_PROPERTY(bool canSetRoomRoles READ canSetRoomRoles NOTIFY roomDetailsChanged)
    Q_PROPERTY(QVariantList roomInvitations READ roomInvitations NOTIFY roomInvitationsChanged)
    Q_PROPERTY(QStringList mucServices READ mucServices NOTIFY mucDirectoryChanged)
    Q_PROPERTY(QVariantList discoveredRooms READ discoveredRooms NOTIFY mucDirectoryChanged)
    Q_PROPERTY(bool uploading READ uploading NOTIFY uploadingChanged)
    Q_PROPERTY(qreal uploadProgress READ uploadProgress NOTIFY uploadProgressChanged)
    Q_PROPERTY(bool downloading READ downloading NOTIFY downloadingChanged)
    Q_PROPERTY(qreal downloadProgress READ downloadProgress NOTIFY downloadProgressChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString ownJid READ ownJid NOTIFY ownJidChanged)
    Q_PROPERTY(QString selectedPeer READ selectedPeer NOTIFY selectedPeerChanged)
    Q_PROPERTY(bool selectedChatUnencryptedSendingEnabled READ selectedChatUnencryptedSendingEnabled
               NOTIFY selectedChatEncryptionPolicyChanged)
    Q_PROPERTY(QStringList contacts READ contacts NOTIFY contactsChanged)
    Q_PROPERTY(QVariantMap contactPresence READ contactPresence NOTIFY contactPresenceChanged)
    Q_PROPERTY(QVariantMap contactSubscriptions READ contactSubscriptions NOTIFY contactSubscriptionsChanged)
    Q_PROPERTY(QVariantList subscriptionRequests READ subscriptionRequests NOTIFY subscriptionRequestsChanged)
    Q_PROPERTY(QString ownPresenceStatus READ ownPresenceStatus NOTIFY ownPresenceChanged)
    Q_PROPERTY(QString ownPresenceText READ ownPresenceText NOTIFY ownPresenceChanged)
    Q_PROPERTY(MessageModel *messages READ messages CONSTANT)
    Q_PROPERTY(MessageModel *historySearchResults READ historySearchResults CONSTANT)
    Q_PROPERTY(QVariantList languages READ languages CONSTANT)
    Q_PROPERTY(QString language READ language NOTIFY languageChanged)

public:
    explicit ChatController(QObject *parent = nullptr);
    ~ChatController() override;

    bool connected() const { return m_connected; }
    bool automaticReconnectEnabled() const { return m_automaticReconnectEnabled; }
    bool connecting() const { return m_connecting; }
    bool omemoReady() const { return m_omemoReady; }
    bool remoteComposing() const { return !m_selectedPeer.isEmpty() && m_remoteComposingPeer == m_selectedPeer; }
    QString omemoConversationStatus() const;
    QVariantList omemoDevices() const { return m_omemoDevices; }
    bool omemoDevicesLoading() const { return m_omemoDevicesLoading; }
    QString omemoDevicesStatus() const { return m_omemoDevicesStatus; }
    QString ownOmemoPublicationStatus() const { return m_ownOmemoPublicationStatus; }
    bool ownOmemoPublicationLoading() const { return m_ownOmemoPublicationLoading; }
    bool ownOmemoDeviceListRepairAvailable() const
    {
        return m_ownOmemoPublicationChecked && m_ownOmemoBundlePublished
            && m_ownOmemoDeviceListNodeExists && !m_ownOmemoDeviceListPublished;
    }
    bool omemoTrustDecisionLoading() const { return m_omemoTrustDecisionLoading; }
    bool historyLoading() const { return m_historyLoading; }
    bool historyHasMore() const { return m_historyHasMore; }
    bool historySearchActive() const { return m_historySearchActive; }
    bool historySearchAcrossConversations() const { return m_historySearchAcrossConversations; }
    bool historyContextActive() const { return m_historyContextActive; }
    bool replyTargetActive() const { return !m_replyTargetId.isEmpty(); }
    QString replyTargetPreview() const { return m_replyTargetPreview; }
    QString replyTargetSender() const { return m_replyTargetJid; }
    int historyRetentionDays() const { return m_historyRetentionDays; }
    bool scheduledHistoryBackupEnabled() const { return m_scheduledHistoryBackupEnabled; }
    QString scheduledHistoryBackupDirectory() const { return m_scheduledHistoryBackupDirectory; }
    QString archiveStartDate() const;
    QString archiveEndDate() const;
    bool carbonEnabled() const;
    bool sendDisplayedMarkersEnabled() const { return m_sendDisplayedMarkersEnabled; }
    bool shareOperatingSystemInfo() const { return m_shareOperatingSystemInfo; }
    bool systemKeyringSupported() const
    {
#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
        return true;
#else
        return false;
#endif
    }
    QString credentialProvider() const { return m_credentialProvider; }
    bool credentialProviderChoiceRequired() const { return m_credentialProviderChoiceRequired; }
    QVariantList secretServiceCollections() const { return m_secretServiceCollections; }
    QString secretServiceCollectionPath() const { return m_secretServiceCollectionPath; }
    bool secretServiceCollectionsLoading() const { return m_secretServiceCollectionsLoading; }
    bool credentialVaultExists() const;
    bool rememberAccountPassword() const { return m_rememberAccountPassword; }
    QString lastAccountJid() const { return m_lastAccountJid; }
    int knownAccountCount() const;
    bool selectedIsRoom() const { return m_selectedIsRoom; }
    QVariantList roomParticipants() const { return m_roomParticipants; }
    QString roomSubject() const { return m_roomSubject; }
    QString roomNickname() const { return m_roomNickname; }
    bool canChangeRoomSubject() const { return m_canChangeRoomSubject; }
    bool canSetRoomRoles() const { return m_canSetRoomRoles; }
    QVariantList roomInvitations() const { return m_roomInvitations; }
    QStringList mucServices() const { return m_mucServices; }
    QVariantList discoveredRooms() const { return m_discoveredRooms; }
    bool uploading() const { return m_uploading; }
    qreal uploadProgress() const { return m_uploadProgress; }
    bool downloading() const { return m_downloading; }
    qreal downloadProgress() const { return m_downloadProgress; }
    QString status() const { return m_status; }
    QString ownJid() const { return m_ownJid; }
    QString selectedPeer() const { return m_selectedPeer; }
    bool selectedChatUnencryptedSendingEnabled() const;
    QStringList contacts() const { return m_contacts; }
    QVariantMap contactPresence() const { return m_contactPresence; }
    QVariantMap contactSubscriptions() const { return m_contactSubscriptions; }
    QVariantList subscriptionRequests() const { return m_subscriptionRequests; }
    QString ownPresenceStatus() const { return m_ownPresenceStatus; }
    QString ownPresenceText() const { return m_ownPresenceText; }
    MessageModel *messages() { return &m_messages; }
    MessageModel *historySearchResults() { return &m_historySearchResults; }
    QVariantList languages() const;
    QString language() const { return m_language; }

    void setQmlEngine(QQmlEngine *engine);

    Q_INVOKABLE void connectAccount(const QString &jid, const QString &password,
                                    const QString &vaultPassphrase = QString(),
                                    const QString &vaultPassphraseConfirmation = QString());
    Q_INVOKABLE void setAutomaticReconnectEnabled(bool enabled);
    Q_INVOKABLE void notifyComposing();
    Q_INVOKABLE void notifyActive();
    Q_INVOKABLE void refreshOmemoDevices();
    Q_INVOKABLE void checkOwnOmemoPublication();
    Q_INVOKABLE void repairOwnOmemoDeviceList();
    Q_INVOKABLE void makeOmemoDeviceTrustDecision(const QString &peer, const QString &keyIdHex,
                                                 bool authenticate, bool explicitlyConfirmed);
    Q_INVOKABLE void disconnectAccount();
    Q_INVOKABLE void selectContact(const QString &jid);
    Q_INVOKABLE bool isKnownRoomJid(const QString &jid) const;
    Q_INVOKABLE void setOwnPresence(const QString &status, const QString &statusText);
    Q_INVOKABLE void requestContactSubscription(const QString &jid);
    Q_INVOKABLE void acceptSubscriptionRequest(const QString &jid);
    Q_INVOKABLE void refuseSubscriptionRequest(const QString &jid);
    Q_INVOKABLE void startChat(const QString &jid);
    Q_INVOKABLE void joinRoom(const QString &roomJid, const QString &nickname);
    Q_INVOKABLE void leaveSelectedRoom();
    Q_INVOKABLE void refreshRoomState();
    Q_INVOKABLE void setRoomSubject(const QString &subject);
    Q_INVOKABLE void setRoomNickname(const QString &nickname);
    Q_INVOKABLE void kickRoomParticipant(const QString &nickname);
    Q_INVOKABLE void inviteRoomParticipant(const QString &jid, const QString &reason);
    Q_INVOKABLE void acceptRoomInvitation(const QString &roomJid, const QString &nickname);
    Q_INVOKABLE void declineRoomInvitation(const QString &roomJid);
    Q_INVOKABLE void refreshMucServices();
    Q_INVOKABLE void discoverRooms(const QString &serviceJid);
    Q_INVOKABLE void fetchArchivedHistory();
    Q_INVOKABLE void fetchArchivedHistoryForRange(const QString &startDate,
                                                  const QString &endDate);
    Q_INVOKABLE void loadOlderHistory();
    Q_INVOKABLE void searchLocalHistory(const QString &searchText,
                                         bool acrossDirectConversations = false);
    Q_INVOKABLE void clearLocalHistorySearch();
    Q_INVOKABLE int openLocalHistorySearchResult(qint64 historyRowId);
    Q_INVOKABLE void returnToRecentHistory();
    Q_INVOKABLE void setHistoryRetentionDays(int days);
    Q_INVOKABLE void setScheduledHistoryBackupEnabled(bool enabled);
    Q_INVOKABLE void setScheduledHistoryBackupDirectory(const QUrl &directory);
    Q_INVOKABLE bool exportHistory(const QUrl &destination);
    Q_INVOKABLE bool importHistory(const QUrl &source);
    Q_INVOKABLE void markMessageDisplayed(const QString &senderJid,
                                          const QString &messageId,
                                          const QString &markerId);
    Q_INVOKABLE void setSendDisplayedMarkersEnabled(bool enabled);
    Q_INVOKABLE void setShareOperatingSystemInfo(bool enabled);
    Q_INVOKABLE void setCredentialProvider(const QString &provider);
    Q_INVOKABLE void setSecretServiceCollectionPath(const QString &objectPath);
    Q_INVOKABLE void refreshSecretServiceCollections();
    Q_INVOKABLE void setRememberAccountPassword(bool enabled);
    Q_INVOKABLE void requestRememberedPassword(const QString &jid,
                                               const QString &unlockCredential = QString());
    Q_INVOKABLE void invalidateRememberedPasswordLookup();
    Q_INVOKABLE void forgetRememberedPassword(const QString &jid,
                                              const QString &unlockCredential = QString());
    Q_INVOKABLE void migrateRememberedAccountPasswords(const QString &sourceVaultPassphrase,
                                                        const QString &targetVaultPassphrase,
                                                        const QString &targetVaultConfirmation);
    Q_INVOKABLE void changeCredentialVaultPassphrase(const QString &currentPassphrase,
                                                     const QString &newPassphrase,
                                                     const QString &confirmation);
    Q_INVOKABLE bool sendMessage(const QString &body);
    Q_INVOKABLE void setSelectedChatUnencryptedSendingEnabled(bool enabled);
    Q_INVOKABLE bool beginReply(const QString &messageId);
    Q_INVOKABLE void clearReplyTarget();
    Q_INVOKABLE bool editMessage(const QString &messageId, const QString &body);
    Q_INVOKABLE bool retryMessage(const QString &messageId);
    Q_INVOKABLE void uploadFile(const QUrl &localFileUrl);
    Q_INVOKABLE void cancelFileUpload();
    Q_INVOKABLE void downloadFile(const QUrl &remoteUrl, const QUrl &localFileUrl);
    Q_INVOKABLE void cancelFileDownload();
    Q_INVOKABLE void setLanguage(const QString &localeCode);

signals:
    void connectedChanged();
    void connectingChanged();
    void omemoReadyChanged();
    void omemoDevicesChanged();
    void chatStateChanged();
    void automaticReconnectEnabledChanged();
    void historyLoadingChanged();
    void historyHasMoreChanged();
    void historySearchChanged();
    void historyContextChanged();
    void historyRetentionChanged();
    void scheduledHistoryBackupChanged();
    void archiveDateFiltersChanged();
    void carbonEnabledChanged();
    void sendDisplayedMarkersEnabledChanged();
    void shareOperatingSystemInfoChanged();
    void credentialProviderChanged();
    void secretServiceCollectionsChanged();
    void secretServiceCollectionPathChanged();
    void rememberAccountPasswordChanged();
    void lastAccountJidChanged();
    void knownAccountJidsChanged();
    void rememberedPasswordRetrieved(const QString &jid, const QString &password,
                                     bool found, const QString &error);
    void secretStorageOperationFinished(const QString &operation, const QString &jid,
                                        bool success, const QString &error);
    void displayedMarkerSent();
    void replyTargetChanged();
    void messageCorrectionFinished(const QString &messageId, bool success);
    void selectedIsRoomChanged();
    void roomParticipantsChanged();
    void roomDetailsChanged();
    void roomInvitationsChanged();
    void mucDirectoryChanged();
    void uploadingChanged();
    void uploadProgressChanged();
    void downloadingChanged();
    void downloadProgressChanged();
    void statusChanged();
    void ownJidChanged();
    void selectedPeerChanged();
    void selectedChatEncryptionPolicyChanged();
    void contactsChanged();
    void contactPresenceChanged();
    void contactSubscriptionsChanged();
    void subscriptionRequestsChanged();
    void ownPresenceChanged();
    void languageChanged();

private:
    void setStatus(const QString &status);
    void sendChatState(const QString &peer, Asteria::LocalChatState state);
    void updateRemoteChatState(const QString &peer, int state);
    void resetChatStates(bool notifyPeer);
    void appendMessage(ChatMessage message);
    void restoreLocalHistory(const QString &peer);
    void flushQueuedMessages();
    void scheduleAutomaticMessageRetry(const ChatMessage &message, int attempt);
    void rescheduleAutomaticMessageRetries();
    bool networkDefinitelyDisconnected() const;
    void runScheduledHistoryBackup();
    void sendQueuedMessage(const ChatMessage &message);
    void sendQueuedMessageDirect(const ChatMessage &message, bool unencrypted);
    void prepareOmemoRecipient(const QString &peer);
    QString unencryptedSendingChatKey(const QString &peer) const;
    bool unencryptedSendingEnabledFor(const QString &peer) const;
    void requeueSendingMessages(const QString &accountJid);
    void setConnected(bool connected);
    void setConnecting(bool connecting);
    void setOmemoReady(bool ready);
    void clearOmemoDevices(const QString &status = QString());
    void invalidateOmemoDeviceReadiness(const QString &peer);
    void refreshOmemoDevicesIfSelected(const QString &peer);
    void refreshOmemoDeviceListSubscriptions();
    void disconnectFromServerAfterOmemoUnsubscribe(quint64 connectionRequest);
    void clearOmemoExtensions();
    void setHistoryLoading(bool loading);
    void setHistoryHasMore(bool hasMore);
    void maybeFetchRecentArchiveHistory();
    void retrieveArchivePage(const QString &peer, const QString &beforeCursor);
    void setSelectedIsRoom(bool isRoom);
    void setRoomParticipants(QVariantList participants);
    void setRoomDetails(const QString &subject, const QString &nickname,
                       bool canChangeSubject, bool canSetRoles);
    void setUploading(bool uploading);
    void setUploadProgress(qreal progress);
    void setDownloading(bool downloading);
    void setDownloadProgress(qreal progress);
    void writeDownloadChunk();
    bool sendMessageTo(const QString &peer, bool isRoom, const QString &body, const QString &outOfBandUrl = QString());
    void refreshRoster();
    QString presenceDisplayName(const QString &state) const;
    void refreshContactPresence(const QString &bareJid);
    void refreshAllContactPresence();
    void refreshContactSubscriptions();
    void removeSubscriptionRequest(const QString &bareJid);
    void handleIncomingMessage(const QXmppMessage &message);
    void handleRoomMessage(const QString &roomJid, const QXmppMessage &message);
    void appendArchivedMessage(const QXmppMessage &message, const QString &peer);
    bool applyIncomingMessageCorrection(const QXmppMessage &message,
                                        const QString &peer, bool outgoing);
    void joinRoomInternal(const QString &roomJid, const QString &nickname,
                          const QString &password);
    void removeRoomInvitation(const QString &roomJid);
    QStringList knownAccountJids() const;
    void persistPendingAccountPassword();
    void clearPendingAccountPassword();

    QXmppClient *m_client = nullptr;
    QXmppRosterManager *m_rosterManager = nullptr;
    QXmppVersionManager *m_versionManager = nullptr;
    QXmppMamManager *m_mamManager = nullptr;
    QXmppCarbonManagerV2 *m_carbonManager = nullptr;
    QXmppMessageReceiptManager *m_receiptManager = nullptr;
    QXmppMucManagerV2 *m_mucManager = nullptr;
    QXmppDiscoveryManager *m_discoveryManager = nullptr;
    QXmppHttpUploadManager *m_httpUploadManager = nullptr;
    QXmppPubSubManager *m_pubSubManager = nullptr;
    QXmppAtmManager *m_atmManager = nullptr;
    QXmppOmemoManager *m_omemoManager = nullptr;
    std::shared_ptr<EncryptedOmemoStorage> m_omemoStorage;
    std::shared_ptr<EncryptedOmemoTrustStorage> m_omemoTrustStorage;
    Asteria::OmemoDeviceReadiness m_omemoDeviceReadiness;
    Asteria::LocalChatState m_localChatState = Asteria::LocalChatState::None;
    QTimer m_localChatStatePauseTimer;
    QTimer m_remoteChatStateExpiryTimer;
    QString m_localChatStatePeer;
    QString m_remoteComposingPeer;
    QVariantList m_omemoDevices;
    QString m_omemoDevicesStatus;
    QString m_ownOmemoPublicationStatus;
    quint64 m_omemoDeviceRequestSerial = 0;
    quint64 m_ownOmemoPublicationRequestSerial = 0;
    bool m_ownOmemoPublicationLoading = false;
    bool m_ownOmemoPublicationChecked = false;
    bool m_ownOmemoBundlePublished = false;
    bool m_ownOmemoDeviceListNodeExists = false;
    bool m_ownOmemoDeviceListPublished = false;
    quint64 m_omemoTrustDecisionRequestSerial = 0;
    bool m_omemoDevicesLoading = false;
    bool m_omemoTrustDecisionLoading = false;
    QNetworkAccessManager *m_networkAccessManager = nullptr;
    QNetworkInformation *m_networkInformation = nullptr;
    QNetworkReply *m_activeDownload = nullptr;
    std::unique_ptr<QSaveFile> m_downloadFile;
    qint64 m_downloadedBytes = 0;
    QString m_downloadFailureReason;
    std::shared_ptr<QXmppHttpUpload> m_activeUpload;
    ChatHistoryStore m_historyStore;
    MessageModel m_messages;
    MessageModel m_historySearchResults;
    QString m_status = QStringLiteral("Not connected");
    QString m_ownJid;
    QString m_connectedAccountJid;
    QString m_lastAccountJid;
    QString m_pendingCredentialJid;
    QString m_pendingCredentialPassword;
    QString m_pendingCredentialPassphrase;
    QString m_pendingCredentialProvider;
    QString m_pendingCredentialCollectionPath;
    QString m_credentialProvider;
    bool m_credentialProviderChoiceRequired = false;
    QString m_secretServiceCollectionPath;
    Asteria::CredentialRequestEpoch m_rememberedPasswordLookupEpoch;
    QVariantList m_secretServiceCollections;
    quint64 m_secretServiceCollectionsRequest = 0;
    bool m_secretServiceCollectionsLoading = false;
    QHash<QString, quint64> m_outgoingSendGenerations;
    QElapsedTimer m_messageRetryClock;
    QTimer m_messageRetryTimer;
    QTimer m_historyBackupTimer;
    QSet<QString> m_pendingAutomaticRetries;
    QHash<QString, qint64> m_automaticRetryDueMs;
    QHash<QString, int> m_automaticRetryAttempts;
    QSet<QString> m_unencryptedSendingChatKeys;
    QString m_selectedPeer;
    QString m_replyTargetConversation;
    QString m_replyTargetId;
    QString m_replyTargetJid;
    QString m_replyTargetPreview;
    QStringList m_contacts;
    QVariantMap m_contactPresence;
    QVariantMap m_contactSubscriptions;
    QVariantList m_subscriptionRequests;
    QString m_ownPresenceStatus = QStringLiteral("online");
    QString m_ownPresenceText;
    QVariantList m_roomParticipants;
    QVariantList m_roomInvitations;
    QStringList m_mucServices;
    QVariantList m_discoveredRooms;
    QHash<QString, QString> m_pendingRoomPasswords;
    QHash<QString, QString> m_pendingRoomInviters;
    QPropertyNotifier m_mucServicesNotifier;
    QPropertyNotifier m_carbonEnabledNotifier;
    QSet<QString> m_displayedMarkerInFlight;
    QHash<QString, quint64> m_messageCorrectionsInFlight;
    quint64 m_messageCorrectionRequestSerial = 0;
    QSet<QString> m_omemoDeviceListSubscriptions;
    QSet<QString> m_omemoDeviceListSubscriptionsInFlight;
    QHash<QString, QString> m_omemoDeviceListSubscriptionErrors;
    QString m_roomSubject;
    QString m_roomNickname;
    QSet<QString> m_joinedRooms;
    QSet<QString> m_knownRoomJids;
    QHash<QString, QString> m_roomNicknames;
    QHash<QString, QString> m_archiveBeforeCursor;
    QHash<QString, bool> m_archiveHasMoreByPeer;
    QHash<QString, QDateTime> m_archiveStartByPeer;
    QHash<QString, QDateTime> m_archiveEndByPeer;
    Asteria::ArchiveAutoFetchPolicy m_archiveAutoFetchPolicy;
    quint64 m_historyRequestSerial = 0;
    QString m_language = QStringLiteral("en_GB");
    QString m_scheduledHistoryBackupDirectory;
    QTranslator m_translator;
    QQmlEngine *m_engine = nullptr;
    bool m_connected = false;
    bool m_connecting = false;
    bool m_omemoReady = false;
    bool m_omemoNeedsSetup = false;
    bool m_omemoStorageFailed = false;
    QString m_omemoFailureReason;
    bool m_automaticReconnectEnabled = true;
    bool m_historyLoading = false;
    bool m_historyHasMore = false;
    bool m_historySearchActive = false;
    bool m_historySearchAcrossConversations = false;
    bool m_historyContextActive = false;
    int m_historyRetentionDays = 0;
    bool m_scheduledHistoryBackupEnabled = false;
    bool m_historyBackupInProgress = false;
    bool m_sendDisplayedMarkersEnabled = false;
    bool m_shareOperatingSystemInfo = false;
    bool m_rememberAccountPassword = false;
    bool m_pendingCredentialRemember = false;
    bool m_selectedIsRoom = false;
    bool m_canChangeRoomSubject = false;
    bool m_canSetRoomRoles = false;
    bool m_uploading = false;
    bool m_downloading = false;
    quint64 m_sessionGeneration = 0;
    quint64 m_accountConnectionRequest = 0;
    qreal m_uploadProgress = 0.0;
    qreal m_downloadProgress = 0.0;
};
