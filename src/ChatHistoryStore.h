#pragma once

#include "MessageModel.h"

#include <QSqlDatabase>
#include <QString>
#include <QStringList>
#include <QVector>

class ChatHistoryStore final
{
public:
    static constexpr int CurrentSchemaVersion = 6;

    ChatHistoryStore() = default;
    ~ChatHistoryStore();

    ChatHistoryStore(const ChatHistoryStore &) = delete;
    ChatHistoryStore &operator=(const ChatHistoryStore &) = delete;

    bool open(const QString &databasePath, QString *error = nullptr);
    bool openDefault(QString *error = nullptr);
    void close();
    bool isOpen() const;

    bool saveMessage(const QString &accountJid, const ChatMessage &message,
                     QString *error = nullptr);
    QVector<ChatMessage> loadMessages(const QString &accountJid,
                                      const QString &conversationJid,
                                      int limit = 500,
                                      QString *error = nullptr);
    QVector<ChatMessage> searchMessages(const QString &accountJid,
                                        const QString &conversationJid,
                                        const QString &searchText,
                                        int limit = 200,
                                        QString *error = nullptr);
    QVector<ChatMessage> searchMessagesForConversations(
        const QString &accountJid, const QStringList &conversationJids,
        const QString &searchText, int limit = 200, QString *error = nullptr);
    QVector<ChatMessage> loadContextMessages(const QString &accountJid,
                                             const QString &conversationJid,
                                             qint64 historyRowId,
                                             int beforeLimit = 25,
                                             int afterLimit = 25,
                                             QString *error = nullptr);
    bool markDelivered(const QString &accountJid, const QString &peerJid,
                       const QString &messageId, QString *error = nullptr);
    bool markDisplayed(const QString &accountJid, const QString &peerJid,
                       const QString &messageId, QString *error = nullptr);
    bool markIncomingMarkerSent(const QString &accountJid, const QString &peerJid,
                                const QString &messageId, QString *error = nullptr);
    bool updateMessageStatus(const QString &accountJid, const QString &peerJid,
                             const QString &messageId, ChatMessageStatus status,
                             QString *error = nullptr,
                             const QString &failureReason = {});
    bool updateOutgoingMessageEncryptionState(const QString &accountJid,
                                              const QString &peerJid,
                                              const QString &messageId,
                                              ChatMessageEncryptionState state,
                                              QString *error = nullptr);
    bool loadCorrectableOutgoingMessage(const QString &accountJid, const QString &peerJid,
                                        const QString &messageId, ChatMessage *message,
                                        QString *error = nullptr);
    bool applyMessageCorrection(const QString &accountJid, const QString &peerJid,
                                const QString &originalMessageId, const QString &senderBareJid,
                                bool outgoing, const QString &body,
                                ChatMessageEncryptionState encryptionState,
                                QString *error = nullptr);
    bool requeueFailedMessage(const QString &accountJid, const QString &peerJid,
                              const QString &messageId, ChatMessage *message,
                              QString *error = nullptr);
    QVector<ChatMessage> loadQueuedMessages(const QString &accountJid,
                                            int limit = 250,
                                            QString *error = nullptr);
    bool requeueSendingMessages(const QString &accountJid, QString *error = nullptr);
    bool pruneMessagesBefore(const QDateTime &cutoffUtc, qint64 *deletedCount = nullptr,
                             QString *error = nullptr);
    bool exportMessages(const QString &accountJid, const QString &filePath,
                        QString *error = nullptr);
    bool importMessages(const QString &expectedAccountJid, const QString &filePath,
                        int *importedCount = nullptr, int *duplicateCount = nullptr,
                        QString *error = nullptr);

    // Returns distinct bare account JIDs present in local history.
    QStringList accountJids(QString *error = nullptr) const;

    int schemaVersion(QString *error = nullptr) const;

private:
    bool migrate(QString *error);

    QSqlDatabase m_database;
    QString m_connectionName;
};
