#include "ChatHistoryStore.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDevice>
#include <QFileInfo>
#include <QSqlError>
#include <QSqlQuery>
#include <QStringList>
#include <QStandardPaths>
#include <QSaveFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QJsonParseError>
#include <QUuid>

#include <algorithm>
#include <utility>

namespace {
void setError(QString *error, const QString &message)
{
    if (error)
        *error = message;
}

QString bareJid(const QString &jid)
{
    return jid.trimmed().section(u'/', 0, 0);
}

QString nonNullText(const QString &value)
{
    return value.isNull() ? QStringLiteral("") : value;
}

bool parseEncryptionState(const QString &name, ChatMessageEncryptionState *state)
{
    if (!state)
        return false;
    for (const auto candidate : {
             ChatMessageEncryptionState::Unknown,
             ChatMessageEncryptionState::NotEncrypted,
             ChatMessageEncryptionState::Pending,
             ChatMessageEncryptionState::Omemo,
             ChatMessageEncryptionState::DecryptionFailed,
             ChatMessageEncryptionState::EncryptionFailed,
             ChatMessageEncryptionState::OtherEncryption}) {
        if (messageEncryptionStateName(candidate) == name) {
            *state = candidate;
            return true;
        }
    }
    return false;
}

bool execute(QSqlDatabase &database, const QString &statement, QString *error)
{
    QSqlQuery query(database);
    if (query.exec(statement))
        return true;

    setError(error, query.lastError().text());
    return false;
}
} // namespace

ChatHistoryStore::~ChatHistoryStore()
{
    close();
}

bool ChatHistoryStore::openDefault(QString *error)
{
    const QString dataDirectory =
        QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation);
    if (dataDirectory.isEmpty()) {
        setError(error, QStringLiteral("No application data directory is available"));
        return false;
    }

    return open(QDir(dataDirectory).filePath(QStringLiteral("history.sqlite3")), error);
}

bool ChatHistoryStore::open(const QString &databasePath, QString *error)
{
    if (error)
        error->clear();

    close();
    if (databasePath.trimmed().isEmpty()) {
        setError(error, QStringLiteral("The database path is empty"));
        return false;
    }

    const QFileInfo fileInfo(databasePath);
    if (!QDir().mkpath(fileInfo.absolutePath())) {
        setError(error, QStringLiteral("Could not create the local history directory"));
        return false;
    }

#if defined(Q_OS_UNIX)
    // Keep message history private on shared Unix systems. The parent directory
    // also protects SQLite's WAL and shared-memory sidecar files.
    constexpr auto directoryPermissions = QFileDevice::ReadOwner
        | QFileDevice::WriteOwner | QFileDevice::ExeOwner;
    if (!QFile::setPermissions(fileInfo.absolutePath(), directoryPermissions)) {
        setError(error, QStringLiteral("Could not restrict permissions on the local history directory"));
        return false;
    }
#endif

    m_connectionName = QStringLiteral("asteria-history-%1")
                           .arg(QUuid::createUuid().toString(QUuid::WithoutBraces));
    m_database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), m_connectionName);
    m_database.setDatabaseName(databasePath);
    m_database.setConnectOptions(QStringLiteral("QSQLITE_BUSY_TIMEOUT=5000"));

    if (!m_database.open()) {
        const QString message = m_database.lastError().text();
        close();
        setError(error, message);
        return false;
    }

#if defined(Q_OS_UNIX)
    if (!QFile::setPermissions(databasePath,
                               QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        close();
        setError(error, QStringLiteral("Could not restrict permissions on the local history database"));
        return false;
    }
#endif

    if (!execute(m_database, QStringLiteral("PRAGMA foreign_keys = ON"), error)
        || !execute(m_database, QStringLiteral("PRAGMA journal_mode = WAL"), error)
        || !execute(m_database, QStringLiteral("PRAGMA synchronous = FULL"), error)
        || !migrate(error)
        || !execute(m_database,
                    QStringLiteral("UPDATE messages SET status = 1, failure_reason = '' WHERE status = 2 AND delivered = 0"),
                    error)) {
        close();
        return false;
    }

    return true;
}

void ChatHistoryStore::close()
{
    if (m_connectionName.isEmpty())
        return;

    const QString connectionName = m_connectionName;
    if (m_database.isValid())
        m_database.close();

    m_database = QSqlDatabase();
    m_connectionName.clear();
    QSqlDatabase::removeDatabase(connectionName);
}

bool ChatHistoryStore::isOpen() const
{
    return m_database.isValid() && m_database.isOpen();
}

bool ChatHistoryStore::migrate(QString *error)
{
    QSqlQuery versionQuery(m_database);
    if (!versionQuery.exec(QStringLiteral("PRAGMA user_version"))) {
        setError(error, versionQuery.lastError().text());
        return false;
    }
    const int version = versionQuery.next() ? versionQuery.value(0).toInt() : 0;
    versionQuery.finish();

    if (version > CurrentSchemaVersion) {
        setError(error, QStringLiteral("The local history database was created by a newer Asteria version"));
        return false;
    }
    if (version == CurrentSchemaVersion)
        return true;

    if (!m_database.transaction()) {
        setError(error, m_database.lastError().text());
        return false;
    }

    QStringList migrationStatements;
    if (version == 0) {
        migrationStatements = {
            QStringLiteral(
                "CREATE TABLE messages ("
                "row_id INTEGER PRIMARY KEY AUTOINCREMENT,"
                "account_jid TEXT NOT NULL,"
                "conversation_jid TEXT NOT NULL,"
                "sender_jid TEXT NOT NULL,"
                "recipient_jid TEXT NOT NULL,"
                "body TEXT NOT NULL,"
                "message_id TEXT NOT NULL DEFAULT '',"
                "sent_at_utc TEXT NOT NULL,"
                "outgoing INTEGER NOT NULL,"
                "delivered INTEGER NOT NULL DEFAULT 0,"
                "archived INTEGER NOT NULL DEFAULT 0,"
                "out_of_band_url TEXT NOT NULL DEFAULT '',"
                "status INTEGER NOT NULL DEFAULT 3,"
                "displayed INTEGER NOT NULL DEFAULT 0,"
                "markable INTEGER NOT NULL DEFAULT 0,"
                "marker_sent INTEGER NOT NULL DEFAULT 0,"
                "marker_id TEXT NOT NULL DEFAULT '',"
                "failure_reason TEXT NOT NULL DEFAULT '',"
                "encryption_state INTEGER NOT NULL DEFAULT 0,"
                "edited INTEGER NOT NULL DEFAULT 0,"
                "reply_to_id TEXT NOT NULL DEFAULT '',"
                "reply_to_jid TEXT NOT NULL DEFAULT '',"
                "reply_preview TEXT NOT NULL DEFAULT '')"),
            QStringLiteral(
                "CREATE UNIQUE INDEX messages_identity ON messages "
                "(account_jid, conversation_jid, sender_jid, message_id) "
                "WHERE message_id <> ''"),
            QStringLiteral(
                "CREATE INDEX messages_conversation_time ON messages "
                "(account_jid, conversation_jid, sent_at_utc DESC, row_id DESC)")
        };
    } else if (version == 1) {
        migrationStatements = {
            QStringLiteral("ALTER TABLE messages ADD COLUMN status INTEGER NOT NULL DEFAULT 3"),
            QStringLiteral(
                "UPDATE messages SET status = CASE "
                "WHEN outgoing = 0 THEN 0 "
                "WHEN delivered <> 0 THEN 4 "
                "ELSE 3 END"),
            QStringLiteral("ALTER TABLE messages ADD COLUMN displayed INTEGER NOT NULL DEFAULT 0"),
            QStringLiteral("ALTER TABLE messages ADD COLUMN markable INTEGER NOT NULL DEFAULT 0"),
            QStringLiteral("ALTER TABLE messages ADD COLUMN marker_sent INTEGER NOT NULL DEFAULT 0"),
            QStringLiteral("ALTER TABLE messages ADD COLUMN marker_id TEXT NOT NULL DEFAULT ''")
        };
    } else if (version == 2) {
        migrationStatements = {
            QStringLiteral("ALTER TABLE messages ADD COLUMN displayed INTEGER NOT NULL DEFAULT 0"),
            QStringLiteral("ALTER TABLE messages ADD COLUMN markable INTEGER NOT NULL DEFAULT 0"),
            QStringLiteral("ALTER TABLE messages ADD COLUMN marker_sent INTEGER NOT NULL DEFAULT 0"),
            QStringLiteral("ALTER TABLE messages ADD COLUMN marker_id TEXT NOT NULL DEFAULT ''")
        };
    }

    if (version > 0 && version < 4)
        migrationStatements.append(QStringLiteral(
            "ALTER TABLE messages ADD COLUMN failure_reason TEXT NOT NULL DEFAULT ''"));
    if (version > 0 && version < 5)
        migrationStatements.append(QStringLiteral(
            "ALTER TABLE messages ADD COLUMN encryption_state INTEGER NOT NULL DEFAULT 0"));
    if (version > 0 && version < 6)
        migrationStatements.append(QStringLiteral(
            "ALTER TABLE messages ADD COLUMN edited INTEGER NOT NULL DEFAULT 0"));
    if (version > 0 && version < 7) {
        migrationStatements.append(QStringLiteral(
            "ALTER TABLE messages ADD COLUMN reply_to_id TEXT NOT NULL DEFAULT ''"));
        migrationStatements.append(QStringLiteral(
            "ALTER TABLE messages ADD COLUMN reply_to_jid TEXT NOT NULL DEFAULT ''"));
        migrationStatements.append(QStringLiteral(
            "ALTER TABLE messages ADD COLUMN reply_preview TEXT NOT NULL DEFAULT ''"));
    }

    for (const QString &statement : migrationStatements) {
        if (!execute(m_database, statement, error)) {
            m_database.rollback();
            return false;
        }
    }

    if (!execute(m_database, QStringLiteral("PRAGMA user_version = 7"), error)) {
        m_database.rollback();
        return false;
    }

    if (!m_database.commit()) {
        setError(error, m_database.lastError().text());
        m_database.rollback();
        return false;
    }

    return true;
}

bool ChatHistoryStore::saveMessage(const QString &accountJid,
                                   const ChatMessage &message, QString *error)
{
    if (error)
        error->clear();
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return false;
    }

    const QString account = bareJid(accountJid);
    const QString conversation = bareJid(
        message.conversationJid.isEmpty()
            ? (message.outgoing ? message.to : message.from)
            : message.conversationJid);
    if (account.isEmpty() || conversation.isEmpty()) {
        setError(error, QStringLiteral("A message needs an account and conversation JID"));
        return false;
    }

    const QDateTime timestamp = message.timestamp.isValid()
        ? message.timestamp.toUTC()
        : QDateTime::currentDateTimeUtc();

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO messages "
        "(account_jid, conversation_jid, sender_jid, recipient_jid, body, message_id, "
        "sent_at_utc, outgoing, delivered, archived, out_of_band_url, status, "
        "displayed, markable, marker_sent, marker_id, failure_reason, encryption_state, edited, reply_to_id, reply_to_jid, reply_preview) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    query.addBindValue(account);
    query.addBindValue(conversation);
    query.addBindValue(nonNullText(message.from));
    query.addBindValue(nonNullText(message.to));
    query.addBindValue(nonNullText(message.body));
    query.addBindValue(nonNullText(message.id));
    query.addBindValue(timestamp.toString(Qt::ISODateWithMs));
    query.addBindValue(message.outgoing);
    query.addBindValue(message.delivered);
    query.addBindValue(message.archived);
    query.addBindValue(nonNullText(message.outOfBandUrl));
    query.addBindValue(static_cast<int>(message.status));
    query.addBindValue(message.displayed);
    query.addBindValue(message.markable);
    query.addBindValue(message.markerSent);
    // A null QString is bound as SQL NULL by Qt's SQLite driver, while the
    // schema deliberately keeps marker_id NOT NULL. Use an empty text value
    // for messages which do not carry a wire stanza ID.
    query.addBindValue(nonNullText(message.markerId));
    query.addBindValue(nonNullText(message.failureReason.left(512)));
    query.addBindValue(static_cast<int>(message.encryptionState));
    query.addBindValue(message.edited);
    query.addBindValue(nonNullText(message.replyToId));
    query.addBindValue(nonNullText(message.replyToJid));
    query.addBindValue(nonNullText(message.replyPreview));

    if (query.exec())
        return true;

    setError(error, query.lastError().text());
    return false;
}

QVector<ChatMessage> ChatHistoryStore::loadMessages(const QString &accountJid,
                                                    const QString &conversationJid,
                                                    int limit, QString *error)
{
    if (error)
        error->clear();

    QVector<ChatMessage> messages;
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return messages;
    }

    const QString account = bareJid(accountJid);
    const QString conversation = bareJid(conversationJid);
    if (account.isEmpty() || conversation.isEmpty()) {
        setError(error, QStringLiteral("A message history query needs an account and conversation JID"));
        return messages;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT sender_jid, recipient_jid, body, message_id, sent_at_utc, "
        "outgoing, delivered, archived, out_of_band_url, status, "
        "displayed, markable, marker_sent, marker_id, failure_reason, encryption_state, edited, reply_to_id, reply_to_jid, reply_preview, row_id "
        "FROM messages WHERE account_jid = ? AND conversation_jid = ? "
        "ORDER BY sent_at_utc DESC, row_id DESC LIMIT ?"));
    query.addBindValue(account);
    query.addBindValue(conversation);
    query.addBindValue(qBound(1, limit, 5000));

    if (!query.exec()) {
        setError(error, query.lastError().text());
        return messages;
    }

    while (query.next()) {
        ChatMessage message;
        message.from = query.value(0).toString();
        message.to = query.value(1).toString();
        message.body = query.value(2).toString();
        message.id = query.value(3).toString();
        message.timestamp = QDateTime::fromString(query.value(4).toString(),
                                                  Qt::ISODateWithMs);
        message.outgoing = query.value(5).toBool();
        message.delivered = query.value(6).toBool();
        message.archived = query.value(7).toBool();
        message.conversationJid = conversation;
        message.outOfBandUrl = query.value(8).toString();
        message.status = static_cast<ChatMessageStatus>(query.value(9).toInt());
        message.displayed = query.value(10).toBool();
        message.markable = query.value(11).toBool();
        message.markerSent = query.value(12).toBool();
        message.markerId = query.value(13).toString();
        message.failureReason = query.value(14).toString();
        message.encryptionState = static_cast<ChatMessageEncryptionState>(query.value(15).toInt());
        message.edited = query.value(16).toBool();
        message.replyToId = query.value(17).toString();
        message.replyToJid = query.value(18).toString();
        message.replyPreview = query.value(19).toString();
        message.historyRowId = query.value(20).toLongLong();
        messages.append(std::move(message));
    }

    std::reverse(messages.begin(), messages.end());
    return messages;
}

QVector<ChatMessage> ChatHistoryStore::searchMessages(
    const QString &accountJid, const QString &conversationJid,
    const QString &searchText, int limit, QString *error)
{
    const QString conversation = bareJid(conversationJid);
    if (conversation.isEmpty()) {
        if (error)
            *error = QStringLiteral("A conversation JID is required for a scoped history search");
        return {};
    }
    return searchMessagesForConversations(accountJid, QStringList{conversation},
                                          searchText, limit, error);
}

QVector<ChatMessage> ChatHistoryStore::searchMessagesForConversations(
    const QString &accountJid, const QStringList &conversationJids,
    const QString &searchText, int limit, QString *error)
{
    if (error)
        error->clear();

    QVector<ChatMessage> messages;
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return messages;
    }

    const QString account = bareJid(accountJid);
    const QString needle = searchText.trimmed();
    if (account.isEmpty() || conversationJids.isEmpty()) {
        setError(error, QStringLiteral(
            "A message history search needs an account and at least one conversation"));
        return messages;
    }
    if (needle.isEmpty())
        return messages;

    QStringList conversations;
    for (const QString &jid : conversationJids) {
        const QString conversation = bareJid(jid);
        if (!conversation.isEmpty() && !conversations.contains(conversation))
            conversations.append(conversation);
    }
    if (conversations.isEmpty()) {
        setError(error, QStringLiteral("No valid direct conversations were supplied"));
        return messages;
    }

    // Treat %, _ and backslash as literal characters, not LIKE wildcards.
    QString escapedNeedle = needle;
    escapedNeedle.replace(u'\\', QStringLiteral("\\\\"));
    escapedNeedle.replace(u'%', QStringLiteral("\\%"));
    escapedNeedle.replace(u'_', QStringLiteral("\\_"));
    const QString pattern = QStringLiteral("%") + escapedNeedle + QStringLiteral("%");

    QStringList placeholders;
    placeholders.reserve(conversations.size());
    for (qsizetype i = 0; i < conversations.size(); ++i)
        placeholders.append(QStringLiteral("?"));

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT conversation_jid, sender_jid, recipient_jid, body, message_id, sent_at_utc, "
        "outgoing, delivered, archived, out_of_band_url, status, "
        "displayed, markable, marker_sent, marker_id, failure_reason, encryption_state, edited, reply_to_id, reply_to_jid, reply_preview, row_id "
        "FROM messages WHERE account_jid = ? AND conversation_jid IN (%1) "
        "AND (body LIKE ? ESCAPE char(92) COLLATE NOCASE "
        "OR out_of_band_url LIKE ? ESCAPE char(92) COLLATE NOCASE) "
        "ORDER BY sent_at_utc DESC, row_id DESC LIMIT ?")
            .arg(placeholders.join(QStringLiteral(", "))));
    query.addBindValue(account);
    for (const QString &conversation : conversations)
        query.addBindValue(conversation);
    query.addBindValue(pattern);
    query.addBindValue(pattern);
    query.addBindValue(qBound(1, limit, 200));

    if (!query.exec()) {
        setError(error, query.lastError().text());
        return messages;
    }

    while (query.next()) {
        ChatMessage message;
        message.conversationJid = bareJid(query.value(0).toString());
        message.from = query.value(1).toString();
        message.to = query.value(2).toString();
        message.body = query.value(3).toString();
        message.id = query.value(4).toString();
        message.timestamp = QDateTime::fromString(query.value(5).toString(),
                                                  Qt::ISODateWithMs);
        message.outgoing = query.value(6).toBool();
        message.delivered = query.value(7).toBool();
        message.archived = query.value(8).toBool();
        message.outOfBandUrl = query.value(9).toString();
        message.status = static_cast<ChatMessageStatus>(query.value(10).toInt());
        message.displayed = query.value(11).toBool();
        message.markable = query.value(12).toBool();
        message.markerSent = query.value(13).toBool();
        message.markerId = query.value(14).toString();
        message.failureReason = query.value(15).toString();
        message.encryptionState = static_cast<ChatMessageEncryptionState>(query.value(16).toInt());
        message.edited = query.value(17).toBool();
        message.replyToId = query.value(18).toString();
        message.replyToJid = query.value(19).toString();
        message.replyPreview = query.value(20).toString();
        message.historyRowId = query.value(21).toLongLong();
        messages.append(std::move(message));
    }

    std::reverse(messages.begin(), messages.end());
    return messages;
}


QVector<ChatMessage> ChatHistoryStore::loadContextMessages(const QString &accountJid,
                                                           const QString &conversationJid,
                                                           qint64 historyRowId,
                                                           int beforeLimit, int afterLimit,
                                                           QString *error)
{
    if (error)
        error->clear();

    QVector<ChatMessage> messages;
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return messages;
    }

    const QString account = bareJid(accountJid);
    const QString conversation = bareJid(conversationJid);
    if (account.isEmpty() || conversation.isEmpty() || historyRowId <= 0) {
        setError(error, QStringLiteral("A valid account, conversation and history row are required"));
        return messages;
    }

    QSqlQuery target(m_database);
    target.prepare(QStringLiteral(
        "SELECT sent_at_utc FROM messages "
        "WHERE account_jid = ? AND conversation_jid = ? AND row_id = ?"));
    target.addBindValue(account);
    target.addBindValue(conversation);
    target.addBindValue(historyRowId);
    if (!target.exec()) {
        setError(error, target.lastError().text());
        return messages;
    }
    if (!target.next()) {
        setError(error, QStringLiteral("The selected history message is no longer available"));
        return messages;
    }
    const QString timestamp = target.value(0).toString();
    target.finish();

    const auto readMessage = [&conversation](const QSqlQuery &row) {
        ChatMessage message;
        message.from = row.value(0).toString();
        message.to = row.value(1).toString();
        message.body = row.value(2).toString();
        message.id = row.value(3).toString();
        message.timestamp = QDateTime::fromString(row.value(4).toString(),
                                                  Qt::ISODateWithMs);
        message.outgoing = row.value(5).toBool();
        message.delivered = row.value(6).toBool();
        message.archived = row.value(7).toBool();
        message.conversationJid = conversation;
        message.outOfBandUrl = row.value(8).toString();
        message.status = static_cast<ChatMessageStatus>(row.value(9).toInt());
        message.displayed = row.value(10).toBool();
        message.markable = row.value(11).toBool();
        message.markerSent = row.value(12).toBool();
        message.markerId = row.value(13).toString();
        message.failureReason = row.value(14).toString();
        message.encryptionState = static_cast<ChatMessageEncryptionState>(row.value(15).toInt());
        message.edited = row.value(16).toBool();
        message.replyToId = row.value(17).toString();
        message.replyToJid = row.value(18).toString();
        message.replyPreview = row.value(19).toString();
        message.historyRowId = row.value(20).toLongLong();
        return message;
    };

    // Include the selected row in the backward page, then reverse that page
    // so the combined result is always chronological.
    QVector<ChatMessage> beforeMessages;
    QSqlQuery beforeQuery(m_database);
    beforeQuery.prepare(QStringLiteral(
        "SELECT sender_jid, recipient_jid, body, message_id, sent_at_utc, "
        "outgoing, delivered, archived, out_of_band_url, status, "
        "displayed, markable, marker_sent, marker_id, failure_reason, encryption_state, edited, reply_to_id, reply_to_jid, reply_preview, row_id "
        "FROM messages WHERE account_jid = ? AND conversation_jid = ? "
        "AND (sent_at_utc < ? OR (sent_at_utc = ? AND row_id <= ?)) "
        "ORDER BY sent_at_utc DESC, row_id DESC LIMIT ?"));
    beforeQuery.addBindValue(account);
    beforeQuery.addBindValue(conversation);
    beforeQuery.addBindValue(timestamp);
    beforeQuery.addBindValue(timestamp);
    beforeQuery.addBindValue(historyRowId);
    beforeQuery.addBindValue(qBound(0, beforeLimit, 50) + 1);
    if (!beforeQuery.exec()) {
        setError(error, beforeQuery.lastError().text());
        return messages;
    }
    while (beforeQuery.next())
        beforeMessages.append(readMessage(beforeQuery));
    std::reverse(beforeMessages.begin(), beforeMessages.end());

    QSqlQuery afterQuery(m_database);
    afterQuery.prepare(QStringLiteral(
        "SELECT sender_jid, recipient_jid, body, message_id, sent_at_utc, "
        "outgoing, delivered, archived, out_of_band_url, status, "
        "displayed, markable, marker_sent, marker_id, failure_reason, encryption_state, edited, reply_to_id, reply_to_jid, reply_preview, row_id "
        "FROM messages WHERE account_jid = ? AND conversation_jid = ? "
        "AND (sent_at_utc > ? OR (sent_at_utc = ? AND row_id > ?)) "
        "ORDER BY sent_at_utc ASC, row_id ASC LIMIT ?"));
    afterQuery.addBindValue(account);
    afterQuery.addBindValue(conversation);
    afterQuery.addBindValue(timestamp);
    afterQuery.addBindValue(timestamp);
    afterQuery.addBindValue(historyRowId);
    afterQuery.addBindValue(qBound(0, afterLimit, 50));
    if (!afterQuery.exec()) {
        setError(error, afterQuery.lastError().text());
        return {};
    }

    messages.reserve(beforeMessages.size() + qBound(0, afterLimit, 50));
    for (auto &message : beforeMessages)
        messages.append(std::move(message));
    while (afterQuery.next())
        messages.append(readMessage(afterQuery));

    return messages;
}

bool ChatHistoryStore::markDelivered(const QString &accountJid, const QString &peerJid,
                                     const QString &messageId, QString *error)
{
    return updateMessageStatus(accountJid, peerJid, messageId,
                               ChatMessageStatus::Delivered, error);
}

bool ChatHistoryStore::markDisplayed(const QString &accountJid, const QString &peerJid,
                                     const QString &messageId, QString *error)
{
    if (error)
        error->clear();
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return false;
    }
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "UPDATE messages AS candidate SET displayed = 1 "
        "WHERE candidate.account_jid = ? AND candidate.conversation_jid = ? "
        "AND candidate.outgoing = 1 AND EXISTS ("
        "SELECT 1 FROM messages AS target "
        "WHERE target.account_jid = candidate.account_jid "
        "AND target.conversation_jid = candidate.conversation_jid "
        "AND target.message_id = ? AND target.outgoing = 1 "
        "AND (candidate.sent_at_utc < target.sent_at_utc OR "
        "(candidate.sent_at_utc = target.sent_at_utc AND candidate.row_id <= target.row_id)))"));
    query.addBindValue(bareJid(accountJid));
    query.addBindValue(bareJid(peerJid));
    query.addBindValue(messageId);
    if (!query.exec()) {
        setError(error, query.lastError().text());
        return false;
    }
    if (query.numRowsAffected() == 0) {
        setError(error, QStringLiteral("No matching outgoing message was found in local history"));
        return false;
    }
    return true;
}

bool ChatHistoryStore::markIncomingMarkerSent(const QString &accountJid, const QString &peerJid,
                                               const QString &messageId, QString *error)
{
    if (error)
        error->clear();
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return false;
    }
    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "UPDATE messages AS candidate SET marker_sent = 1 "
        "WHERE candidate.account_jid = ? AND candidate.conversation_jid = ? "
        "AND candidate.outgoing = 0 AND candidate.markable = 1 AND EXISTS ("
        "SELECT 1 FROM messages AS target "
        "WHERE target.account_jid = candidate.account_jid "
        "AND target.conversation_jid = candidate.conversation_jid "
        "AND target.message_id = ? AND target.outgoing = 0 AND target.markable = 1 "
        "AND (candidate.sent_at_utc < target.sent_at_utc OR "
        "(candidate.sent_at_utc = target.sent_at_utc AND candidate.row_id <= target.row_id)))"));
    query.addBindValue(bareJid(accountJid));
    query.addBindValue(bareJid(peerJid));
    query.addBindValue(messageId);
    if (!query.exec()) {
        setError(error, query.lastError().text());
        return false;
    }
    if (query.numRowsAffected() == 0) {
        setError(error, QStringLiteral("No matching incoming markable message was found in local history"));
        return false;
    }
    return true;
}

bool ChatHistoryStore::updateMessageStatus(const QString &accountJid, const QString &peerJid,
                                           const QString &messageId, ChatMessageStatus status,
                                           QString *error, const QString &failureReason)
{
    if (error)
        error->clear();
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return false;
    }

    const QString account = bareJid(accountJid);
    const QString peer = bareJid(peerJid);
    if (account.isEmpty() || peer.isEmpty() || messageId.isEmpty()) {
        setError(error, QStringLiteral("A message-state update needs an account, peer and message ID"));
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "UPDATE messages SET "
        "status = CASE WHEN status = 4 THEN status ELSE ? END, "
        "delivered = CASE WHEN status = 4 OR ? = 4 THEN 1 ELSE 0 END, "
        "failure_reason = CASE WHEN status = 4 THEN '' WHEN ? = 5 THEN ? ELSE '' END "
        "WHERE account_jid = ? AND conversation_jid = ? AND message_id = ? AND outgoing = 1"));
    query.addBindValue(static_cast<int>(status));
    query.addBindValue(static_cast<int>(status));
    query.addBindValue(static_cast<int>(status));
    query.addBindValue(nonNullText(failureReason.left(512)));
    query.addBindValue(account);
    query.addBindValue(peer);
    query.addBindValue(messageId);

    if (!query.exec()) {
        setError(error, query.lastError().text());
        return false;
    }
    if (query.numRowsAffected() == 0) {
        setError(error, QStringLiteral("No matching outgoing message was found in local history"));
        return false;
    }
    return true;
}


bool ChatHistoryStore::updateOutgoingMessageEncryptionState(
    const QString &accountJid, const QString &peerJid, const QString &messageId,
    ChatMessageEncryptionState state, QString *error)
{
    if (error)
        error->clear();
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return false;
    }

    const QString account = bareJid(accountJid);
    const QString peer = bareJid(peerJid);
    if (account.isEmpty() || peer.isEmpty() || messageId.isEmpty()) {
        setError(error, QStringLiteral("An account, peer and message ID are required"));
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "UPDATE messages SET encryption_state = ? "
        "WHERE account_jid = ? AND conversation_jid = ? AND message_id = ? AND outgoing = 1"));
    query.addBindValue(static_cast<int>(state));
    query.addBindValue(account);
    query.addBindValue(peer);
    query.addBindValue(messageId);
    if (!query.exec()) {
        setError(error, query.lastError().text());
        return false;
    }
    if (query.numRowsAffected() == 0) {
        setError(error, QStringLiteral("No matching outgoing message was found in local history"));
        return false;
    }
    return true;
}


bool ChatHistoryStore::loadCorrectableOutgoingMessage(
    const QString &accountJid, const QString &peerJid, const QString &messageId,
    ChatMessage *message, QString *error)
{
    if (error)
        error->clear();
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return false;
    }
    if (!message) {
        setError(error, QStringLiteral("A destination is required for the correctable message"));
        return false;
    }

    const QString account = bareJid(accountJid);
    const QString peer = bareJid(peerJid);
    if (account.isEmpty() || peer.isEmpty() || messageId.isEmpty()) {
        setError(error, QStringLiteral("An account, peer and message ID are required"));
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT sender_jid, recipient_jid, body, message_id, sent_at_utc, "
        "outgoing, delivered, archived, conversation_jid, out_of_band_url, status, "
        "displayed, markable, marker_sent, marker_id, failure_reason, encryption_state, "
        "edited, reply_to_id, reply_to_jid, reply_preview, row_id FROM messages "
        "WHERE account_jid = ? AND conversation_jid = ? AND (message_id = ? OR marker_id = ?) "
        "AND outgoing = 1 AND out_of_band_url = '' AND status IN (?, ?) "
        "AND row_id = ("
        "SELECT row_id FROM messages WHERE account_jid = ? AND conversation_jid = ? "
        "AND outgoing = 1 AND "
        "(CASE WHEN instr(sender_jid, '/') > 0 "
        "THEN substr(sender_jid, 1, instr(sender_jid, '/') - 1) ELSE sender_jid END) = ? "
        "AND status IN (?, ?) "
        "ORDER BY sent_at_utc DESC, row_id DESC LIMIT 1)"));
    query.addBindValue(account);
    query.addBindValue(peer);
    query.addBindValue(messageId);
    query.addBindValue(messageId);
    query.addBindValue(static_cast<int>(ChatMessageStatus::Sent));
    query.addBindValue(static_cast<int>(ChatMessageStatus::Delivered));
    query.addBindValue(account);
    query.addBindValue(peer);
    query.addBindValue(account);
    query.addBindValue(static_cast<int>(ChatMessageStatus::Sent));
    query.addBindValue(static_cast<int>(ChatMessageStatus::Delivered));

    if (!query.exec()) {
        setError(error, query.lastError().text());
        return false;
    }
    if (!query.next()) {
        setError(error, QStringLiteral(
            "Only the latest successfully sent plain-text direct message can be edited"));
        return false;
    }

    ChatMessage result;
    result.from = query.value(0).toString();
    result.to = query.value(1).toString();
    result.body = query.value(2).toString();
    result.id = query.value(3).toString();
    result.timestamp = QDateTime::fromString(query.value(4).toString(), Qt::ISODateWithMs);
    result.outgoing = query.value(5).toBool();
    result.delivered = query.value(6).toBool();
    result.archived = query.value(7).toBool();
    result.conversationJid = query.value(8).toString();
    result.outOfBandUrl = query.value(9).toString();
    result.status = static_cast<ChatMessageStatus>(query.value(10).toInt());
    result.displayed = query.value(11).toBool();
    result.markable = query.value(12).toBool();
    result.markerSent = query.value(13).toBool();
    result.markerId = query.value(14).toString();
    result.failureReason = query.value(15).toString();
    result.encryptionState = static_cast<ChatMessageEncryptionState>(query.value(16).toInt());
    result.edited = query.value(17).toBool();
    result.replyToId = query.value(18).toString();
    result.replyToJid = query.value(19).toString();
    result.replyPreview = query.value(20).toString();
    result.historyRowId = query.value(21).toLongLong();
    *message = std::move(result);
    return true;
}

bool ChatHistoryStore::applyMessageCorrection(
    const QString &accountJid, const QString &peerJid, const QString &originalMessageId,
    const QString &senderBareJid, bool outgoing, const QString &body,
    ChatMessageEncryptionState encryptionState, QString *error)
{
    if (error)
        error->clear();
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return false;
    }

    const QString account = bareJid(accountJid);
    const QString peer = bareJid(peerJid);
    const QString sender = bareJid(senderBareJid);
    const QString expectedSender = outgoing ? account : peer;
    if (account.isEmpty() || peer.isEmpty() || sender.isEmpty()
        || sender != expectedSender || originalMessageId.isEmpty()
        || body.trimmed().isEmpty()) {
        setError(error, QStringLiteral("The correction has invalid account, sender, target or body data"));
        return false;
    }

    if (!m_database.transaction()) {
        setError(error, m_database.lastError().text());
        return false;
    }
    auto fail = [&](const QString &reason) {
        setError(error, reason);
        m_database.rollback();
        return false;
    };

    QSqlQuery original(m_database);
    original.prepare(QStringLiteral(
        "SELECT row_id, sender_jid, outgoing, out_of_band_url, status "
        "FROM messages WHERE account_jid = ? AND conversation_jid = ? "
        "AND (message_id = ? OR marker_id = ?) AND outgoing = ? AND "
        "(CASE WHEN instr(sender_jid, '/') > 0 "
        "THEN substr(sender_jid, 1, instr(sender_jid, '/') - 1) ELSE sender_jid END) = ? "
        "ORDER BY CASE WHEN message_id = ? THEN 0 ELSE 1 END LIMIT 1"));
    original.addBindValue(account);
    original.addBindValue(peer);
    original.addBindValue(originalMessageId);
    original.addBindValue(originalMessageId);
    original.addBindValue(outgoing);
    original.addBindValue(sender);
    original.addBindValue(originalMessageId);
    if (!original.exec())
        return fail(original.lastError().text());
    if (!original.next())
        return fail(QStringLiteral("The message targeted by this correction is not in local history"));

    const qint64 rowId = original.value(0).toLongLong();
    const QString originalSender = original.value(1).toString();
    const bool originalOutgoing = original.value(2).toBool();
    const QString originalOutOfBand = original.value(3).toString();
    const auto originalStatus = static_cast<ChatMessageStatus>(original.value(4).toInt());
    original.finish();

    const bool statusAllowsCorrection = outgoing
        ? (originalStatus == ChatMessageStatus::Sent
           || originalStatus == ChatMessageStatus::Delivered)
        : originalStatus == ChatMessageStatus::Received;
    if (bareJid(originalSender) != sender || originalOutgoing != outgoing
        || !originalOutOfBand.isEmpty() || !statusAllowsCorrection) {
        return fail(QStringLiteral("The correction sender does not own an eligible plain-text message"));
    }

    QSqlQuery latest(m_database);
    latest.prepare(QStringLiteral(
        "SELECT row_id FROM messages WHERE account_jid = ? AND conversation_jid = ? "
        "AND (CASE WHEN instr(sender_jid, '/') > 0 "
        "THEN substr(sender_jid, 1, instr(sender_jid, '/') - 1) ELSE sender_jid END) = ? "
        "AND status IN (?, ?) "
        "ORDER BY sent_at_utc DESC, row_id DESC LIMIT 1"));
    latest.addBindValue(account);
    latest.addBindValue(peer);
    latest.addBindValue(sender);
    latest.addBindValue(static_cast<int>(outgoing ? ChatMessageStatus::Sent
                                                  : ChatMessageStatus::Received));
    latest.addBindValue(static_cast<int>(outgoing ? ChatMessageStatus::Delivered
                                                  : ChatMessageStatus::Received));
    if (!latest.exec())
        return fail(latest.lastError().text());
    const qint64 latestRowId = latest.next() ? latest.value(0).toLongLong() : 0;
    latest.finish();
    if (latestRowId != rowId) {
        return fail(QStringLiteral("Only the sender's latest direct message can be corrected"));
    }

    QSqlQuery update(m_database);
    update.prepare(QStringLiteral(
        "UPDATE messages SET body = ?, edited = 1, encryption_state = ?, failure_reason = '', "
        "status = CASE WHEN outgoing = 1 THEN ? ELSE status END, "
        "delivered = CASE WHEN outgoing = 1 THEN 0 ELSE delivered END "
        "WHERE row_id = ?"));
    update.addBindValue(nonNullText(body));
    update.addBindValue(static_cast<int>(encryptionState));
    update.addBindValue(static_cast<int>(ChatMessageStatus::Sent));
    update.addBindValue(rowId);
    if (!update.exec())
        return fail(update.lastError().text());
    if (update.numRowsAffected() != 1)
        return fail(QStringLiteral("The message changed while its correction was being applied"));

    if (!m_database.commit()) {
        const QString reason = m_database.lastError().text();
        m_database.rollback();
        setError(error, reason);
        return false;
    }
    return true;
}

bool ChatHistoryStore::requeueFailedMessage(const QString &accountJid,
                                             const QString &peerJid,
                                             const QString &messageId,
                                             ChatMessage *message, QString *error)
{
    if (error)
        error->clear();
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return false;
    }
    if (!message) {
        setError(error, QStringLiteral("A destination is required for the retried message"));
        return false;
    }

    const QString account = bareJid(accountJid);
    const QString peer = bareJid(peerJid);
    if (account.isEmpty() || peer.isEmpty() || messageId.isEmpty()) {
        setError(error, QStringLiteral("A retry needs an account, peer and message ID"));
        return false;
    }

    if (!m_database.transaction()) {
        setError(error, m_database.lastError().text());
        return false;
    }

    QSqlQuery select(m_database);
    select.prepare(QStringLiteral(
        "SELECT sender_jid, recipient_jid, body, message_id, sent_at_utc, "
        "outgoing, delivered, archived, conversation_jid, out_of_band_url, status, "
        "displayed, markable, marker_sent, marker_id, failure_reason, encryption_state, edited, reply_to_id, reply_to_jid, reply_preview, row_id "
        "FROM messages WHERE account_jid = ? AND conversation_jid = ? "
        "AND message_id = ? AND outgoing = 1 AND status = ? AND delivered = 0"));
    select.addBindValue(account);
    select.addBindValue(peer);
    select.addBindValue(messageId);
    select.addBindValue(static_cast<int>(ChatMessageStatus::Failed));
    if (!select.exec()) {
        setError(error, select.lastError().text());
        m_database.rollback();
        return false;
    }
    if (!select.next()) {
        select.finish();
        setError(error, QStringLiteral("The message is not eligible for retry"));
        m_database.rollback();
        return false;
    }

    ChatMessage retry;
    retry.from = select.value(0).toString();
    retry.to = select.value(1).toString();
    retry.body = select.value(2).toString();
    retry.id = select.value(3).toString();
    retry.timestamp = QDateTime::fromString(select.value(4).toString(), Qt::ISODateWithMs);
    retry.outgoing = select.value(5).toBool();
    retry.delivered = select.value(6).toBool();
    retry.archived = select.value(7).toBool();
    retry.conversationJid = select.value(8).toString();
    retry.outOfBandUrl = select.value(9).toString();
    retry.status = static_cast<ChatMessageStatus>(select.value(10).toInt());
    retry.displayed = select.value(11).toBool();
    retry.markable = select.value(12).toBool();
    retry.markerSent = select.value(13).toBool();
    retry.markerId = select.value(14).toString();
    retry.failureReason = select.value(15).toString();
    retry.encryptionState = static_cast<ChatMessageEncryptionState>(select.value(16).toInt());
    retry.edited = select.value(17).toBool();
    retry.replyToId = select.value(18).toString();
    retry.replyToJid = select.value(19).toString();
    retry.replyPreview = select.value(20).toString();
    retry.historyRowId = select.value(21).toLongLong();
    select.finish();

    const auto retryEncryptionState =
        retry.encryptionState == ChatMessageEncryptionState::NotEncrypted
            ? ChatMessageEncryptionState::NotEncrypted
            : ChatMessageEncryptionState::Pending;
    QSqlQuery update(m_database);
    update.prepare(QStringLiteral(
        "UPDATE messages SET status = ?, failure_reason = '', encryption_state = ? WHERE account_jid = ? AND conversation_jid = ? "
        "AND message_id = ? AND outgoing = 1 AND status = ? AND delivered = 0"));
    update.addBindValue(static_cast<int>(ChatMessageStatus::Queued));
    update.addBindValue(static_cast<int>(retryEncryptionState));
    update.addBindValue(account);
    update.addBindValue(peer);
    update.addBindValue(messageId);
    update.addBindValue(static_cast<int>(ChatMessageStatus::Failed));
    if (!update.exec()) {
        setError(error, update.lastError().text());
        m_database.rollback();
        return false;
    }
    if (update.numRowsAffected() != 1) {
        update.finish();
        setError(error, QStringLiteral("The failed message changed before it could be queued"));
        m_database.rollback();
        return false;
    }
    update.finish();
    if (!m_database.commit()) {
        setError(error, m_database.lastError().text());
        m_database.rollback();
        return false;
    }

    retry.status = ChatMessageStatus::Queued;
    retry.delivered = false;
    retry.failureReason.clear();
    retry.encryptionState = retryEncryptionState;
    *message = std::move(retry);
    return true;
}

QVector<ChatMessage> ChatHistoryStore::loadQueuedMessages(const QString &accountJid,
                                                          int limit, QString *error)
{
    if (error)
        error->clear();

    QVector<ChatMessage> messages;
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return messages;
    }

    const QString account = bareJid(accountJid);
    if (account.isEmpty()) {
        setError(error, QStringLiteral("An account JID is required to load queued messages"));
        return messages;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT sender_jid, recipient_jid, body, message_id, sent_at_utc, "
        "outgoing, delivered, archived, conversation_jid, out_of_band_url, status, "
        "displayed, markable, marker_sent, marker_id, failure_reason, encryption_state, edited, reply_to_id, reply_to_jid, reply_preview "
        "FROM messages WHERE account_jid = ? AND outgoing = 1 AND status = 1 "
        "ORDER BY sent_at_utc ASC, row_id ASC LIMIT ?"));
    query.addBindValue(account);
    query.addBindValue(qBound(1, limit, 1000));

    if (!query.exec()) {
        setError(error, query.lastError().text());
        return messages;
    }

    while (query.next()) {
        ChatMessage message;
        message.from = query.value(0).toString();
        message.to = query.value(1).toString();
        message.body = query.value(2).toString();
        message.id = query.value(3).toString();
        message.timestamp = QDateTime::fromString(query.value(4).toString(), Qt::ISODateWithMs);
        message.outgoing = query.value(5).toBool();
        message.delivered = query.value(6).toBool();
        message.archived = query.value(7).toBool();
        message.conversationJid = query.value(8).toString();
        message.outOfBandUrl = query.value(9).toString();
        message.status = static_cast<ChatMessageStatus>(query.value(10).toInt());
        message.displayed = query.value(11).toBool();
        message.markable = query.value(12).toBool();
        message.markerSent = query.value(13).toBool();
        message.markerId = query.value(14).toString();
        message.failureReason = query.value(15).toString();
        message.encryptionState = static_cast<ChatMessageEncryptionState>(query.value(16).toInt());
        message.edited = query.value(17).toBool();
        message.replyToId = query.value(18).toString();
        message.replyToJid = query.value(19).toString();
        message.replyPreview = query.value(20).toString();
        messages.append(std::move(message));
    }

    return messages;
}

bool ChatHistoryStore::requeueSendingMessages(const QString &accountJid, QString *error)
{
    if (error)
        error->clear();
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return false;
    }

    const QString account = bareJid(accountJid);
    if (account.isEmpty()) {
        setError(error, QStringLiteral("An account JID is required to recover pending messages"));
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "UPDATE messages SET status = 1, failure_reason = '' "
        "WHERE account_jid = ? AND outgoing = 1 AND status = 2"));
    query.addBindValue(account);
    if (query.exec())
        return true;

    setError(error, query.lastError().text());
    return false;
}


bool ChatHistoryStore::pruneMessagesBefore(const QDateTime &cutoffUtc,
                                           qint64 *deletedCount, QString *error)
{
    if (error)
        error->clear();
    if (deletedCount)
        *deletedCount = 0;
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return false;
    }
    if (!cutoffUtc.isValid()) {
        setError(error, QStringLiteral("A valid UTC retention cutoff is required"));
        return false;
    }

    if (!m_database.transaction()) {
        setError(error, m_database.lastError().text());
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "DELETE FROM messages WHERE sent_at_utc < ? "
        "AND (outgoing = 0 OR delivered = 1)"));
    query.addBindValue(cutoffUtc.toUTC().toString(Qt::ISODateWithMs));
    if (!query.exec()) {
        setError(error, query.lastError().text());
        m_database.rollback();
        return false;
    }

    const qint64 removed = query.numRowsAffected();
    query.finish();
    if (!m_database.commit()) {
        setError(error, m_database.lastError().text());
        m_database.rollback();
        return false;
    }
    if (deletedCount)
        *deletedCount = removed;
    return true;
}

bool ChatHistoryStore::exportMessages(const QString &accountJid,
                                      const QString &filePath, QString *error)
{
    if (error)
        error->clear();
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return false;
    }

    const QString account = bareJid(accountJid);
    if (account.isEmpty() || filePath.trimmed().isEmpty()) {
        setError(error, QStringLiteral("An account JID and export path are required"));
        return false;
    }

    QSaveFile output(filePath);
    output.setDirectWriteFallback(false);
    if (!output.open(QIODevice::WriteOnly)) {
        setError(error, output.errorString());
        return false;
    }
#if defined(Q_OS_UNIX)
    if (!output.setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner)) {
        setError(error, QStringLiteral("Could not restrict permissions on the history export"));
        output.cancelWriting();
        return false;
    }
#endif

    const auto writeRecord = [&output, error](const QJsonObject &record) {
        const QByteArray line = QJsonDocument(record).toJson(QJsonDocument::Compact)
            + '\n';
        if (output.write(line) != line.size()) {
            setError(error, output.errorString());
            return false;
        }
        return true;
    };

    QJsonObject header;
    header.insert(QStringLiteral("record"), QStringLiteral("metadata"));
    header.insert(QStringLiteral("format"), QStringLiteral("asteria-chat-history"));
    header.insert(QStringLiteral("version"), 1);
    header.insert(QStringLiteral("accountJid"), account);
    header.insert(QStringLiteral("exportedAt"),
                  QDateTime::currentDateTimeUtc().toString(Qt::ISODateWithMs));
    if (!writeRecord(header)) {
        output.cancelWriting();
        return false;
    }

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT conversation_jid, sender_jid, recipient_jid, body, message_id, "
        "sent_at_utc, outgoing, delivered, archived, out_of_band_url, status, "
        "displayed, markable, marker_sent, marker_id, failure_reason, encryption_state, edited, reply_to_id, reply_to_jid, reply_preview "
        "FROM messages WHERE account_jid = ? "
        "ORDER BY conversation_jid COLLATE NOCASE, sent_at_utc ASC, row_id ASC"));
    query.addBindValue(account);
    if (!query.exec()) {
        setError(error, query.lastError().text());
        output.cancelWriting();
        return false;
    }

    while (query.next()) {
        QJsonObject record;
        record.insert(QStringLiteral("record"), QStringLiteral("message"));
        record.insert(QStringLiteral("conversationJid"), query.value(0).toString());
        record.insert(QStringLiteral("from"), query.value(1).toString());
        record.insert(QStringLiteral("to"), query.value(2).toString());
        record.insert(QStringLiteral("body"), query.value(3).toString());
        record.insert(QStringLiteral("messageId"), query.value(4).toString());
        record.insert(QStringLiteral("sentAt"), query.value(5).toString());
        record.insert(QStringLiteral("outgoing"), query.value(6).toBool());
        record.insert(QStringLiteral("delivered"), query.value(7).toBool());
        record.insert(QStringLiteral("archived"), query.value(8).toBool());
        record.insert(QStringLiteral("outOfBandUrl"), query.value(9).toString());
        record.insert(QStringLiteral("status"), query.value(10).toInt());
        record.insert(QStringLiteral("displayed"), query.value(11).toBool());
        record.insert(QStringLiteral("markable"), query.value(12).toBool());
        record.insert(QStringLiteral("markerSent"), query.value(13).toBool());
        record.insert(QStringLiteral("markerId"), query.value(14).toString());
        record.insert(QStringLiteral("failureReason"), query.value(15).toString());
        record.insert(QStringLiteral("encryptionState"),
                      messageEncryptionStateName(static_cast<ChatMessageEncryptionState>(query.value(16).toInt())));
        record.insert(QStringLiteral("edited"), query.value(17).toBool());
        record.insert(QStringLiteral("replyToId"), query.value(18).toString());
        record.insert(QStringLiteral("replyToJid"), query.value(19).toString());
        record.insert(QStringLiteral("replyPreview"), query.value(20).toString());
        if (!writeRecord(record)) {
            query.finish();
            output.cancelWriting();
            return false;
        }
    }
    query.finish();

    if (!output.commit()) {
        setError(error, output.errorString());
        return false;
    }
    return true;
}


bool ChatHistoryStore::importMessages(const QString &expectedAccountJid,
                                      const QString &filePath,
                                      int *importedCount,
                                      int *duplicateCount,
                                      QString *error)
{
    if (error) error->clear();
    if (importedCount) *importedCount = 0;
    if (duplicateCount) *duplicateCount = 0;
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return false;
    }

    constexpr qint64 MaxImportBytes = 256LL * 1024 * 1024;
    constexpr qsizetype MaxLineBytes = 4 * 1024 * 1024;
    constexpr int MaxMessageRecords = 1000000;
    const QString account = bareJid(expectedAccountJid);
    if (account.isEmpty() || account != expectedAccountJid.trimmed()
        || account.contains(u'/') || filePath.trimmed().isEmpty()) {
        setError(error, QStringLiteral("A bare account JID and import path are required"));
        return false;
    }

    QFile input(filePath);
    if (!input.open(QIODevice::ReadOnly | QIODevice::Text)) {
        setError(error, input.errorString());
        return false;
    }
    if (QFileInfo(filePath).size() > MaxImportBytes) {
        setError(error, QStringLiteral("The history export exceeds the 256 MiB import limit"));
        return false;
    }

    const auto validJidText = [](const QString &jid, bool allowResource) {
        if (jid.isEmpty() || jid != jid.trimmed() || (!allowResource && jid.contains(u'/')))
            return false;
        for (const QChar character : jid) {
            if (character.isSpace() || character.isNull())
                return false;
        }
        return true;
    };
    const auto parseUtcTimestamp = [](const QString &value, QDateTime *timestamp) {
        if (!(value.endsWith(u'Z', Qt::CaseInsensitive)
              || value.endsWith(QStringLiteral("+00:00"))))
            return false;
        QDateTime parsed = QDateTime::fromString(value, Qt::ISODateWithMs);
        if (!parsed.isValid())
            parsed = QDateTime::fromString(value, Qt::ISODate);
        if (!parsed.isValid())
            return false;
        *timestamp = parsed.toUTC();
        return true;
    };
    const auto parseObject = [](const QByteArray &line, QJsonObject *object,
                                QString *reason) {
        QJsonParseError parseError;
        const QJsonDocument document = QJsonDocument::fromJson(line, &parseError);
        if (parseError.error != QJsonParseError::NoError || !document.isObject()) {
            *reason = parseError.error == QJsonParseError::NoError
                ? QStringLiteral("each JSON Lines record must be an object")
                : parseError.errorString();
            return false;
        }
        *object = document.object();
        return true;
    };

    QByteArray firstLine;
    int lineNumber = 0;
    while (!input.atEnd()) {
        firstLine = input.readLine(MaxLineBytes + 1);
        ++lineNumber;
        if (firstLine.size() > MaxLineBytes) {
            setError(error, QStringLiteral("History export line %1 exceeds the 4 MiB record limit")
                                 .arg(lineNumber));
            return false;
        }
        if (!firstLine.trimmed().isEmpty())
            break;
    }
    if (firstLine.trimmed().isEmpty()) {
        setError(error, QStringLiteral("The history export is empty"));
        return false;
    }

    QJsonObject metadata;
    QString parseReason;
    if (!parseObject(firstLine.trimmed(), &metadata, &parseReason)) {
        setError(error, QStringLiteral("Invalid history metadata at line %1: %2")
                             .arg(lineNumber).arg(parseReason));
        return false;
    }
    QDateTime exportedAt;
    const QString metadataAccount = metadata.value(QStringLiteral("accountJid")).toString();
    if (metadata.value(QStringLiteral("record")).toString() != QStringLiteral("metadata")
        || metadata.value(QStringLiteral("format")).toString()
            != QStringLiteral("asteria-chat-history")
        || metadata.value(QStringLiteral("version")).toInt(-1) != 1
        || !validJidText(metadataAccount, false)
        || !parseUtcTimestamp(metadata.value(QStringLiteral("exportedAt")).toString(),
                              &exportedAt)) {
        setError(error, QStringLiteral("Unsupported or invalid Asteria history metadata"));
        return false;
    }
    if (metadataAccount != account) {
        setError(error, QStringLiteral("The export belongs to %1, not the selected account %2")
                             .arg(metadataAccount, account));
        return false;
    }

    if (!m_database.transaction()) {
        setError(error, m_database.lastError().text());
        return false;
    }
    auto rollbackFailure = [&](const QString &reason) {
        setError(error, QStringLiteral("Invalid history export at line %1: %2")
                             .arg(lineNumber).arg(reason));
        m_database.rollback();
        if (importedCount) *importedCount = 0;
        if (duplicateCount) *duplicateCount = 0;
        return false;
    };

    QSqlQuery insert(m_database);
    insert.prepare(QStringLiteral(
        "INSERT OR IGNORE INTO messages "
        "(account_jid, conversation_jid, sender_jid, recipient_jid, body, message_id, "
        "sent_at_utc, outgoing, delivered, archived, out_of_band_url, status, "
        "displayed, markable, marker_sent, marker_id, failure_reason, encryption_state, edited, reply_to_id, reply_to_jid, reply_preview) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
    QSqlQuery duplicateWithoutId(m_database);
    duplicateWithoutId.prepare(QStringLiteral(
        "SELECT 1 FROM messages WHERE account_jid = ? AND conversation_jid = ? "
        "AND sender_jid = ? AND recipient_jid = ? AND body = ? AND message_id = '' "
        "AND sent_at_utc = ? AND outgoing = ? AND delivered = ? AND archived = ? "
        "AND out_of_band_url = ? AND status = ? AND displayed = ? AND markable = ? "
        "AND marker_sent = ? AND marker_id = ? AND failure_reason = ? "
        "AND encryption_state = ? AND edited = ? "
        "AND reply_to_id = ? AND reply_to_jid = ? AND reply_preview = ? LIMIT 1"));

    const auto bindMessage = [&account](QSqlQuery &query, const ChatMessage &message) {
        query.bindValue(0, account);
        query.bindValue(1, message.conversationJid);
        query.bindValue(2, nonNullText(message.from));
        query.bindValue(3, nonNullText(message.to));
        query.bindValue(4, nonNullText(message.body));
        query.bindValue(5, nonNullText(message.id));
        query.bindValue(6, message.timestamp.toUTC().toString(Qt::ISODateWithMs));
        query.bindValue(7, message.outgoing);
        query.bindValue(8, message.delivered);
        query.bindValue(9, message.archived);
        query.bindValue(10, nonNullText(message.outOfBandUrl));
        query.bindValue(11, static_cast<int>(message.status));
        query.bindValue(12, message.displayed);
        query.bindValue(13, message.markable);
        query.bindValue(14, message.markerSent);
        query.bindValue(15, nonNullText(message.markerId));
        query.bindValue(16, nonNullText(message.failureReason.left(512)));
        query.bindValue(17, static_cast<int>(message.encryptionState));
        query.bindValue(18, message.edited);
        query.bindValue(19, nonNullText(message.replyToId));
        query.bindValue(20, nonNullText(message.replyToJid));
        query.bindValue(21, nonNullText(message.replyPreview));
    };

    int insertedRecords = 0;
    int skippedDuplicates = 0;
    int messageRecords = 0;
    while (!input.atEnd()) {
        const QByteArray line = input.readLine(MaxLineBytes + 1);
        ++lineNumber;
        if (line.size() > MaxLineBytes)
            return rollbackFailure(QStringLiteral("the record exceeds the 4 MiB line limit"));
        const QByteArray trimmedLine = line.trimmed();
        if (trimmedLine.isEmpty())
            continue;

        QJsonObject record;
        if (!parseObject(trimmedLine, &record, &parseReason))
            return rollbackFailure(parseReason);
        if (record.value(QStringLiteral("record")).toString() != QStringLiteral("message"))
            return rollbackFailure(QStringLiteral("only message records may follow the metadata record"));
        if (++messageRecords > MaxMessageRecords)
            return rollbackFailure(QStringLiteral("the export exceeds the one-million-message limit"));

        const auto readString = [&record](const QString &key, QString *value) {
            const QJsonValue field = record.value(key);
            if (!field.isString()) return false;
            *value = field.toString();
            return true;
        };
        ChatMessage message;
        QString sentAt;
        if (!readString(QStringLiteral("conversationJid"), &message.conversationJid)
            || !readString(QStringLiteral("from"), &message.from)
            || !readString(QStringLiteral("to"), &message.to)
            || !readString(QStringLiteral("body"), &message.body)
            || !readString(QStringLiteral("messageId"), &message.id)
            || !readString(QStringLiteral("sentAt"), &sentAt)
            || !readString(QStringLiteral("outOfBandUrl"), &message.outOfBandUrl)
            || !readString(QStringLiteral("markerId"), &message.markerId)) {
            return rollbackFailure(QStringLiteral("a required string field is missing or has the wrong type"));
        }
        if (!validJidText(message.conversationJid, false)
            || bareJid(message.conversationJid) != message.conversationJid
            || !validJidText(message.from, true)
            || !validJidText(message.to, true)) {
            return rollbackFailure(QStringLiteral("the message contains an invalid or non-bare conversation JID"));
        }
        if (!parseUtcTimestamp(sentAt, &message.timestamp))
            return rollbackFailure(QStringLiteral("sentAt must be a valid UTC ISO 8601 timestamp"));

        const auto readBoolean = [&record](const QString &key, bool *value) {
            const QJsonValue field = record.value(key);
            if (!field.isBool()) return false;
            *value = field.toBool();
            return true;
        };
        if (!readBoolean(QStringLiteral("outgoing"), &message.outgoing)
            || !readBoolean(QStringLiteral("delivered"), &message.delivered)
            || !readBoolean(QStringLiteral("archived"), &message.archived)
            || !readBoolean(QStringLiteral("displayed"), &message.displayed)
            || !readBoolean(QStringLiteral("markable"), &message.markable)
            || !readBoolean(QStringLiteral("markerSent"), &message.markerSent)) {
            return rollbackFailure(QStringLiteral("a required boolean field is missing or has the wrong type"));
        }

        const QJsonValue statusValue = record.value(QStringLiteral("status"));
        const int status = statusValue.toInt(-1);
        if (!statusValue.isDouble() || status < 0 || status > 5)
            return rollbackFailure(QStringLiteral("status must be an integer between 0 and 5"));
        message.status = static_cast<ChatMessageStatus>(status);
        if (record.contains(QStringLiteral("failureReason"))) {
            if (!readString(QStringLiteral("failureReason"), &message.failureReason))
                return rollbackFailure(QStringLiteral("failureReason must be a string when present"));
        }
        message.failureReason = message.failureReason.left(512);
        if (record.contains(QStringLiteral("encryptionState"))) {
            QString stateName;
            if (!readString(QStringLiteral("encryptionState"), &stateName)
                || !parseEncryptionState(stateName, &message.encryptionState)) {
                return rollbackFailure(QStringLiteral("encryptionState is not a supported string value"));
            }
        }
        if (record.contains(QStringLiteral("edited"))) {
            if (!readBoolean(QStringLiteral("edited"), &message.edited))
                return rollbackFailure(QStringLiteral("edited must be a boolean when present"));
        }
        if (record.contains(QStringLiteral("replyToId"))
            && !readString(QStringLiteral("replyToId"), &message.replyToId)) {
            return rollbackFailure(QStringLiteral("replyToId must be a string when present"));
        }
        if (record.contains(QStringLiteral("replyToJid"))
            && !readString(QStringLiteral("replyToJid"), &message.replyToJid)) {
            return rollbackFailure(QStringLiteral("replyToJid must be a string when present"));
        }
        if (record.contains(QStringLiteral("replyPreview"))
            && !readString(QStringLiteral("replyPreview"), &message.replyPreview)) {
            return rollbackFailure(QStringLiteral("replyPreview must be a string when present"));
        }
        // Do not silently resend messages whose original send outcome is uncertain.
        if (message.outgoing
            && (message.status == ChatMessageStatus::Queued
                || message.status == ChatMessageStatus::Sending)) {
            message.status = ChatMessageStatus::Failed;
            message.delivered = false;
            message.encryptionState = ChatMessageEncryptionState::Pending;
            message.failureReason = QStringLiteral(
                "Restored from backup; review before retrying");
        }

        if (message.id.isEmpty()) {
            duplicateWithoutId.bindValue(0, account);
            duplicateWithoutId.bindValue(1, message.conversationJid);
            duplicateWithoutId.bindValue(2, nonNullText(message.from));
            duplicateWithoutId.bindValue(3, nonNullText(message.to));
            duplicateWithoutId.bindValue(4, nonNullText(message.body));
            duplicateWithoutId.bindValue(5, message.timestamp.toUTC().toString(Qt::ISODateWithMs));
            duplicateWithoutId.bindValue(6, message.outgoing);
            duplicateWithoutId.bindValue(7, message.delivered);
            duplicateWithoutId.bindValue(8, message.archived);
            duplicateWithoutId.bindValue(9, nonNullText(message.outOfBandUrl));
            duplicateWithoutId.bindValue(10, static_cast<int>(message.status));
            duplicateWithoutId.bindValue(11, message.displayed);
            duplicateWithoutId.bindValue(12, message.markable);
            duplicateWithoutId.bindValue(13, message.markerSent);
            duplicateWithoutId.bindValue(14, nonNullText(message.markerId));
            duplicateWithoutId.bindValue(15, nonNullText(message.failureReason));
            duplicateWithoutId.bindValue(16, static_cast<int>(message.encryptionState));
            duplicateWithoutId.bindValue(17, message.edited);
            duplicateWithoutId.bindValue(18, nonNullText(message.replyToId));
            duplicateWithoutId.bindValue(19, nonNullText(message.replyToJid));
            duplicateWithoutId.bindValue(20, nonNullText(message.replyPreview));
            if (!duplicateWithoutId.exec())
                return rollbackFailure(duplicateWithoutId.lastError().text());
            const bool alreadyExists = duplicateWithoutId.next();
            duplicateWithoutId.finish();
            if (alreadyExists) {
                ++skippedDuplicates;
                continue;
            }
        }

        bindMessage(insert, message);
        if (!insert.exec())
            return rollbackFailure(insert.lastError().text());
        if (insert.numRowsAffected() == 1) ++insertedRecords;
        else ++skippedDuplicates;
        insert.finish();
    }

    if (input.error() != QFileDevice::NoError)
        return rollbackFailure(input.errorString());
    if (!m_database.commit()) {
        setError(error, m_database.lastError().text());
        m_database.rollback();
        return false;
    }
    if (importedCount) *importedCount = insertedRecords;
    if (duplicateCount) *duplicateCount = skippedDuplicates;
    return true;
}

QStringList ChatHistoryStore::accountJids(QString *error) const
{
    if (error)
        error->clear();
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return {};
    }

    QSqlQuery query(m_database);
    if (!query.exec(QStringLiteral(
            "SELECT DISTINCT account_jid FROM messages ORDER BY account_jid"))) {
        setError(error, query.lastError().text());
        return {};
    }

    QStringList accounts;
    while (query.next()) {
        const QString account = bareJid(query.value(0).toString());
        if (!account.isEmpty() && !accounts.contains(account))
            accounts.append(account);
    }
    accounts.sort(Qt::CaseSensitive);
    return accounts;
}

int ChatHistoryStore::schemaVersion(QString *error) const
{
    if (error)
        error->clear();
    if (!isOpen()) {
        setError(error, QStringLiteral("The local history database is not open"));
        return 0;
    }

    QSqlQuery query(m_database);
    if (!query.exec(QStringLiteral("PRAGMA user_version"))) {
        setError(error, query.lastError().text());
        return 0;
    }
    return query.next() ? query.value(0).toInt() : 0;
}
