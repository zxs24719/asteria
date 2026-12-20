#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QSet>
#include <QVector>

enum class ChatMessageStatus : int {
    Received = 0,
    Queued = 1,
    Sending = 2,
    Sent = 3,
    Delivered = 4,
    Failed = 5
};

enum class ChatMessageEncryptionState : int {
    Unknown = 0,
    NotEncrypted = 1,
    Pending = 2,
    Omemo = 3,
    DecryptionFailed = 4,
    EncryptionFailed = 5,
    OtherEncryption = 6
};

QString messageEncryptionStateName(ChatMessageEncryptionState state);

struct ChatMessage final {
    QString from;
    QString to;
    QString body;
    QString id;
    QDateTime timestamp;
    bool outgoing = false;
    bool delivered = false;
    bool archived = false;
    QString conversationJid;
    QString outOfBandUrl;
    ChatMessageStatus status = ChatMessageStatus::Sent;
    bool displayed = false;
    bool markable = false;
    bool markerSent = false;
    QString markerId;
    QString failureReason;
    QString replyToId;
    QString replyToJid;
    QString replyPreview;
    ChatMessageEncryptionState encryptionState = ChatMessageEncryptionState::Unknown;
    bool edited = false;
    qint64 historyRowId = 0;
};

class MessageModel final : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Roles {
        FromRole = Qt::UserRole + 1,
        ToRole,
        BodyRole,
        IdRole,
        TimeRole,
        OutgoingRole,
        DeliveredRole,
        ArchivedRole,
        OutOfBandUrlRole,
        StatusRole,
        DisplayedRole,
        MarkableRole,
        MarkerSentRole,
        MarkerIdRole,
        FailureReasonRole,
        HistoryRowIdRole,
        ConversationJidRole,
        EncryptionStateRole,
        EditedRole,
        CanCorrectRole,
        ReplyToIdRole,
        ReplyToJidRole,
        ReplyPreviewRole
    };
    Q_ENUM(Roles)

    explicit MessageModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setConversation(const QString &bareJid);
    QString conversationForHistoryRowId(qint64 historyRowId) const;
    bool append(ChatMessage message);
    bool findMessage(const QString &peerJid, const QString &messageId,
                     ChatMessage *message) const;
    bool markDelivered(const QString &peerJid, const QString &messageId);
    bool markDisplayed(const QString &peerJid, const QString &messageId);
    bool isIncomingMarkable(const QString &peerJid, const QString &messageId,
                            const QString &markerId) const;
    bool markIncomingMarkerSent(const QString &peerJid, const QString &messageId);
    bool setMessageStatus(const QString &peerJid, const QString &messageId,
                          ChatMessageStatus status, const QString &failureReason = {});
    bool setMessageEncryptionState(const QString &peerJid, const QString &messageId,
                                   ChatMessageEncryptionState state);
    bool applyMessageCorrection(const QString &peerJid, const QString &messageId,
                                const QString &senderBareJid, bool outgoing,
                                const QString &body,
                                ChatMessageEncryptionState encryptionState);
    void clearAll();

private:
    QVector<int> visibleMessageIndices() const;

    QVector<ChatMessage> m_messages;
    QSet<QString> m_knownMessageKeys;
    QString m_conversation;
};
