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
                    QStringLiteral("UPDATE messages SET status = 1 WHERE status = 2 AND delivered = 0"),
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
                "marker_id TEXT NOT NULL DEFAULT '')"),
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

    for (const QString &statement : migrationStatements) {
        if (!execute(m_database, statement, error)) {
            m_database.rollback();
            return false;
        }
    }

    if (!execute(m_database, QStringLiteral("PRAGMA user_version = 3"), error)) {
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
        "displayed, markable, marker_sent, marker_id) "
        "VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?)"));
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
        "displayed, markable, marker_sent, marker_id, row_id "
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
        message.historyRowId = query.value(14).toLongLong();
        messages.append(std::move(message));
    }

    std::reverse(messages.begin(), messages.end());
    return messages;
}

QVector<ChatMessage> ChatHistoryStore::searchMessages(const QString &accountJid,
                                                      const QString &conversationJid,
                                                      const QString &searchText,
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
    const QString needle = searchText.trimmed();
    if (account.isEmpty() || conversation.isEmpty()) {
        setError(error, QStringLiteral("A message history search needs an account and conversation JID"));
        return messages;
    }
    if (needle.isEmpty())
        return messages;

    // Treat %, _ and backslash as literal characters, not LIKE wildcards.
    QString escapedNeedle = needle;
    escapedNeedle.replace(u'\\', QStringLiteral("\\\\"));
    escapedNeedle.replace(u'%', QStringLiteral("\\%"));
    escapedNeedle.replace(u'_', QStringLiteral("\\_"));
    const QString pattern = QStringLiteral("%") + escapedNeedle + QStringLiteral("%");

    QSqlQuery query(m_database);
    query.prepare(QStringLiteral(
        "SELECT sender_jid, recipient_jid, body, message_id, sent_at_utc, "
        "outgoing, delivered, archived, out_of_band_url, status, "
        "displayed, markable, marker_sent, marker_id, row_id "
        "FROM messages WHERE account_jid = ? AND conversation_jid = ? "
        "AND (body LIKE ? ESCAPE '\\' COLLATE NOCASE "
        "OR out_of_band_url LIKE ? ESCAPE '\\' COLLATE NOCASE) "
        "ORDER BY sent_at_utc DESC, row_id DESC LIMIT ?"));
    query.addBindValue(account);
    query.addBindValue(conversation);
    query.addBindValue(pattern);
    query.addBindValue(pattern);
    query.addBindValue(qBound(1, limit, 500));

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
        message.historyRowId = query.value(14).toLongLong();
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
        message.historyRowId = row.value(14).toLongLong();
        return message;
    };

    // Include the selected row in the backward page, then reverse that page
    // so the combined result is always chronological.
    QVector<ChatMessage> beforeMessages;
    QSqlQuery beforeQuery(m_database);
    beforeQuery.prepare(QStringLiteral(
        "SELECT sender_jid, recipient_jid, body, message_id, sent_at_utc, "
        "outgoing, delivered, archived, out_of_band_url, status, "
        "displayed, markable, marker_sent, marker_id, row_id "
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
        "displayed, markable, marker_sent, marker_id, row_id "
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
                                           QString *error)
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
        "delivered = CASE WHEN status = 4 OR ? = 4 THEN 1 ELSE 0 END "
        "WHERE account_jid = ? AND conversation_jid = ? AND message_id = ? AND outgoing = 1"));
    query.addBindValue(static_cast<int>(status));
    query.addBindValue(static_cast<int>(status));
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
        "displayed, markable, marker_sent, marker_id, row_id "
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
    retry.historyRowId = select.value(15).toLongLong();
    select.finish();

    QSqlQuery update(m_database);
    update.prepare(QStringLiteral(
        "UPDATE messages SET status = ? WHERE account_jid = ? AND conversation_jid = ? "
        "AND message_id = ? AND outgoing = 1 AND status = ? AND delivered = 0"));
    update.addBindValue(static_cast<int>(ChatMessageStatus::Queued));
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
        "displayed, markable, marker_sent, marker_id "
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
        "UPDATE messages SET status = 1 "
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
        "displayed, markable, marker_sent, marker_id "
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
