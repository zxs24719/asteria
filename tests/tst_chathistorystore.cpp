#include "ChatHistoryStore.h"

#include <QtTest>

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QTemporaryDir>

class ChatHistoryStoreTest final : public QObject
{
    Q_OBJECT

private:
    static QString databasePath(const QTemporaryDir &directory)
    {
        return directory.filePath(QStringLiteral("history.sqlite3"));
    }

    static ChatMessage sampleMessage(const QString &id, const QString &body,
                                     const QDateTime &timestamp)
    {
        return {
            QStringLiteral("alice@example.org/mobile"),
            QStringLiteral("bob@example.org"),
            body,
            id,
            timestamp,
            true,
            false,
            false,
            QStringLiteral("bob@example.org"),
            QStringLiteral("https://files.example.org/report.pdf")
        };
    }

private slots:
    void initTestCase()
    {
        QVERIFY2(QSqlDatabase::isDriverAvailable(QStringLiteral("QSQLITE")),
                 "The Qt SQLite driver must be installed for history tests");
    }

    void createsAndMigratesDatabase()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));
        QVERIFY(store.isOpen());
        QCOMPARE(store.schemaVersion(&error), ChatHistoryStore::CurrentSchemaVersion);
        QVERIFY(error.isEmpty());
    }

    void roundTripsMessageFieldsAndRestoresChronologicalOrder()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        const QDateTime older(QDate(2026, 11, 29), QTime(10, 0, 0, 125), Qt::UTC);
        const QDateTime newer(QDate(2026, 11, 29), QTime(11, 0, 0, 875), Qt::UTC);
        const ChatMessage olderMessage = sampleMessage(QStringLiteral("old-1"),
                                                       QStringLiteral("Older message"), older);
        const ChatMessage newerMessage = sampleMessage(QStringLiteral("new-1"),
                                                       QStringLiteral("Newer message"), newer);

        {
            ChatHistoryStore store;
            QString error;
            QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));
            QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"),
                                       newerMessage, &error), qPrintable(error));
            QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"),
                                       olderMessage, &error), qPrintable(error));
        }

        ChatHistoryStore reopened;
        QString error;
        QVERIFY2(reopened.open(databasePath(directory), &error), qPrintable(error));
        const auto messages = reopened.loadMessages(QStringLiteral("me@example.org"),
                                                    QStringLiteral("bob@example.org"),
                                                    500, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(messages.size(), 2);
        QCOMPARE(messages.at(0).body, QStringLiteral("Older message"));
        QCOMPARE(messages.at(0).timestamp, older);
        QCOMPARE(messages.at(0).from, olderMessage.from);
        QCOMPARE(messages.at(0).to, olderMessage.to);
        QCOMPARE(messages.at(0).id, QStringLiteral("old-1"));
        QVERIFY(messages.at(0).outgoing);
        QVERIFY(!messages.at(0).delivered);
        QVERIFY(!messages.at(0).archived);
        QCOMPARE(messages.at(0).conversationJid, QStringLiteral("bob@example.org"));
        QCOMPARE(messages.at(0).outOfBandUrl, olderMessage.outOfBandUrl);
        QCOMPARE(messages.at(1).body, QStringLiteral("Newer message"));
        QCOMPARE(messages.at(1).timestamp, newer);
    }

    void scopesHistoryByAccountAndConversation()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));

        const auto timestamp = QDateTime::currentDateTimeUtc();
        QVERIFY(store.saveMessage(QStringLiteral("me@example.org"),
                                  sampleMessage(QStringLiteral("same-id"),
                                                QStringLiteral("For Bob"), timestamp), &error));

        ChatMessage forCarol = sampleMessage(QStringLiteral("same-id"),
                                             QStringLiteral("For Carol"), timestamp);
        forCarol.conversationJid = QStringLiteral("carol@example.org");
        forCarol.to = QStringLiteral("carol@example.org");
        QVERIFY(store.saveMessage(QStringLiteral("me@example.org"), forCarol, &error));

        ChatMessage forAnotherAccount = sampleMessage(QStringLiteral("same-id"),
                                                       QStringLiteral("Other account"), timestamp);
        QVERIFY(store.saveMessage(QStringLiteral("other@example.org"),
                                  forAnotherAccount, &error));

        QCOMPARE(store.loadMessages(QStringLiteral("me@example.org"),
                                    QStringLiteral("bob@example.org")).size(), 1);
        QCOMPARE(store.loadMessages(QStringLiteral("me@example.org"),
                                    QStringLiteral("carol@example.org")).size(), 1);
        QCOMPARE(store.loadMessages(QStringLiteral("other@example.org"),
                                    QStringLiteral("bob@example.org")).size(), 1);
    }

    void searchesLiteralTextWithinOneAccountAndConversation()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));

        const QDateTime older(QDate(2026, 11, 30), QTime(8, 0), Qt::UTC);
        const QDateTime newer(QDate(2026, 11, 30), QTime(9, 0), Qt::UTC);
        ChatMessage olderMatch = sampleMessage(QStringLiteral("match-old"),
                                               QStringLiteral("The needle is here"), older);
        olderMatch.outOfBandUrl.clear();
        ChatMessage newerMatch = sampleMessage(QStringLiteral("match-new"),
                                               QStringLiteral("A 100% complete result"), newer);
        ChatMessage nonMatch = sampleMessage(QStringLiteral("non-match"),
                                              QStringLiteral("A 100x complete result"), newer);
        ChatMessage underscoreMatch = sampleMessage(QStringLiteral("underscore-match"),
                                                     QStringLiteral("The file_name marker"), newer);
        underscoreMatch.outOfBandUrl.clear();
        ChatMessage underscoreNonMatch = sampleMessage(QStringLiteral("underscore-non-match"),
                                                        QStringLiteral("The fileXname marker"), newer);
        underscoreNonMatch.outOfBandUrl.clear();
        ChatMessage anotherConversation = sampleMessage(QStringLiteral("other-peer"),
                                                          QStringLiteral("The needle is elsewhere"), newer);
        anotherConversation.conversationJid = QStringLiteral("carol@example.org");
        anotherConversation.to = QStringLiteral("carol@example.org");
        ChatMessage anotherAccount = sampleMessage(QStringLiteral("other-account"),
                                                     QStringLiteral("The needle is elsewhere"), newer);

        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), olderMatch, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), newerMatch, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), nonMatch, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), underscoreMatch, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), underscoreNonMatch, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), anotherConversation, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("other@example.org"), anotherAccount, &error), qPrintable(error));

        const auto needleResults = store.searchMessages(QStringLiteral("me@example.org"),
                                                        QStringLiteral("bob@example.org"),
                                                        QStringLiteral("NEEDLE"), 20, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(needleResults.size(), 1);
        QCOMPARE(needleResults.constFirst().id, QStringLiteral("match-old"));

        const auto percentResults = store.searchMessages(QStringLiteral("me@example.org"),
                                                         QStringLiteral("bob@example.org"),
                                                         QStringLiteral("100%"), 20, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(percentResults.size(), 1);
        QCOMPARE(percentResults.constFirst().id, QStringLiteral("match-new"));

        const auto underscoreResults = store.searchMessages(QStringLiteral("me@example.org"),
                                                            QStringLiteral("bob@example.org"),
                                                            QStringLiteral("file_name"), 20, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(underscoreResults.size(), 1);
        QCOMPARE(underscoreResults.constFirst().id, QStringLiteral("underscore-match"));

        const auto urlResults = store.searchMessages(QStringLiteral("me@example.org"),
                                                      QStringLiteral("bob@example.org"),
                                                      QStringLiteral("report.pdf"), 20, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(urlResults.size(), 2);
        QCOMPARE(urlResults.first().id, QStringLiteral("match-new"));
        QCOMPARE(urlResults.last().id, QStringLiteral("non-match"));
    }

    void searchReturnsChronologicalResultsAndHonoursLimit()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));
        for (int i = 0; i < 4; ++i) {
            const auto timestamp = QDateTime::fromSecsSinceEpoch(1796032800 + i * 60, Qt::UTC);
            ChatMessage message = sampleMessage(QStringLiteral("hit-%1").arg(i),
                                                 QStringLiteral("repeatable hit %1").arg(i),
                                                 timestamp);
            message.outOfBandUrl.clear();
            QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), message, &error),
                     qPrintable(error));
        }
        const auto results = store.searchMessages(QStringLiteral("me@example.org"),
                                                  QStringLiteral("bob@example.org"),
                                                  QStringLiteral("repeatable"), 2, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(results.size(), 2);
        QCOMPARE(results.at(0).id, QStringLiteral("hit-2"));
        QCOMPARE(results.at(1).id, QStringLiteral("hit-3"));
        QVERIFY(store.searchMessages(QStringLiteral("me@example.org"),
                                     QStringLiteral("bob@example.org"),
                                     QString(), 20, &error).isEmpty());
        QVERIFY(error.isEmpty());
    }


    void loadsBoundedContextAroundSearchResultInChronologicalOrder()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));

        const auto at = [](int hour) {
            return QDateTime(QDate(2026, 12, 1), QTime(hour, 0), Qt::UTC);
        };
        auto makeMessage = [](const QString &id, const QString &body,
                              const QDateTime &timestamp) {
            ChatMessage message = sampleMessage(id, body, timestamp);
            message.outOfBandUrl.clear();
            return message;
        };

        // Deliberately save these out of chronological order. Navigation must
        // follow message timestamps, not SQLite insertion order.
        const auto after2 = makeMessage(QStringLiteral("after-2"), QStringLiteral("After two"), at(12));
        const auto before1 = makeMessage(QStringLiteral("before-1"), QStringLiteral("Before one"), at(8));
        const auto target = makeMessage(QStringLiteral("target"), QStringLiteral("Needle target"), at(10));
        const auto after1 = makeMessage(QStringLiteral("after-1"), QStringLiteral("After one"), at(11));
        const auto before2 = makeMessage(QStringLiteral("before-2"), QStringLiteral("Before two"), at(9));

        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), after2, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), before1, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), target, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), after1, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), before2, &error), qPrintable(error));

        const auto matches = store.searchMessages(QStringLiteral("me@example.org"),
                                                   QStringLiteral("bob@example.org"),
                                                   QStringLiteral("Needle target"), 20, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(matches.size(), 1);
        QCOMPARE(matches.constFirst().id, QStringLiteral("target"));
        QVERIFY(matches.constFirst().historyRowId > 0);

        const auto context = store.loadContextMessages(QStringLiteral("me@example.org"),
                                                       QStringLiteral("bob@example.org"),
                                                       matches.constFirst().historyRowId,
                                                       1, 1, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(context.size(), 3);
        QCOMPARE(context.at(0).body, QStringLiteral("Before two"));
        QCOMPARE(context.at(1).body, QStringLiteral("Needle target"));
        QCOMPARE(context.at(1).historyRowId, matches.constFirst().historyRowId);
        QCOMPARE(context.at(2).body, QStringLiteral("After one"));

        const auto missing = store.loadContextMessages(QStringLiteral("me@example.org"),
                                                       QStringLiteral("bob@example.org"),
                                                       999999, 1, 1, &error);
        QVERIFY(missing.isEmpty());
        QVERIFY(!error.isEmpty());
    }

    void ignoresDuplicateStableMessageIdentifiers()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));

        const auto timestamp = QDateTime::currentDateTimeUtc();
        QVERIFY(store.saveMessage(QStringLiteral("me@example.org"),
                                  sampleMessage(QStringLiteral("duplicate"),
                                                QStringLiteral("First copy"), timestamp), &error));
        QVERIFY(store.saveMessage(QStringLiteral("me@example.org"),
                                  sampleMessage(QStringLiteral("duplicate"),
                                                QStringLiteral("Second copy"), timestamp), &error));

        const auto messages = store.loadMessages(QStringLiteral("me@example.org"),
                                                 QStringLiteral("bob@example.org"));
        QCOMPARE(messages.size(), 1);
        QCOMPARE(messages.constFirst().body, QStringLiteral("First copy"));
    }

    void deliveryStateSurvivesRestart()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        const auto timestamp = QDateTime::currentDateTimeUtc();
        {
            ChatHistoryStore store;
            QString error;
            QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));
            QVERIFY(store.saveMessage(QStringLiteral("me@example.org"),
                                      sampleMessage(QStringLiteral("receipt-1"),
                                                    QStringLiteral("Hello"), timestamp), &error));
            QVERIFY2(store.markDelivered(QStringLiteral("me@example.org"),
                                         QStringLiteral("bob@example.org"),
                                         QStringLiteral("receipt-1"), &error), qPrintable(error));
            // An out-of-order send callback must never downgrade a receipt.
            QVERIFY2(store.updateMessageStatus(QStringLiteral("me@example.org"),
                                                QStringLiteral("bob@example.org"),
                                                QStringLiteral("receipt-1"),
                                                ChatMessageStatus::Failed, &error), qPrintable(error));
        }

        ChatHistoryStore reopened;
        QString error;
        QVERIFY2(reopened.open(databasePath(directory), &error), qPrintable(error));
        const auto messages = reopened.loadMessages(QStringLiteral("me@example.org"),
                                                    QStringLiteral("bob@example.org"));
        QCOMPARE(messages.size(), 1);
        QVERIFY(messages.constFirst().delivered);
    }

    void persistsDisplayedMarkersAndTheWireStanzaIdentifier()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QDateTime incomingBeforeTime(QDate(2026, 11, 30), QTime(8, 0), Qt::UTC);
        const QDateTime incomingTargetTime(QDate(2026, 11, 30), QTime(9, 0), Qt::UTC);
        const QDateTime incomingAfterTime(QDate(2026, 11, 30), QTime(10, 0), Qt::UTC);
        ChatMessage incomingBefore {QStringLiteral("alice@example.org/phone"),
                                    QStringLiteral("me@example.org"), QStringLiteral("Before"),
                                    QStringLiteral("origin-before"), incomingBeforeTime,
                                    false, false, false, QStringLiteral("alice@example.org")};
        incomingBefore.markable = true;
        incomingBefore.markerId = QStringLiteral("wire-before");
        ChatMessage incoming {QStringLiteral("alice@example.org/phone"),
                              QStringLiteral("me@example.org"),
                              QStringLiteral("Displayed later"),
                              QStringLiteral("origin-id"),
                              incomingTargetTime,
                              false, false, false,
                              QStringLiteral("alice@example.org")};
        incoming.markable = true;
        incoming.markerId = QStringLiteral("wire-id");
        ChatMessage incomingAfter {QStringLiteral("alice@example.org/phone"),
                                   QStringLiteral("me@example.org"), QStringLiteral("After"),
                                   QStringLiteral("origin-after"), incomingAfterTime,
                                   false, false, false, QStringLiteral("alice@example.org")};
        incomingAfter.markable = true;
        incomingAfter.markerId = QStringLiteral("wire-after");
        const QDateTime beforeTime(QDate(2026, 11, 30), QTime(9, 0), Qt::UTC);
        const QDateTime targetTime(QDate(2026, 11, 30), QTime(10, 0), Qt::UTC);
        const QDateTime afterTime(QDate(2026, 11, 30), QTime(11, 0), Qt::UTC);
        ChatMessage before = sampleMessage(QStringLiteral("before-id"), QStringLiteral("Before"), beforeTime);
        ChatMessage outgoing = sampleMessage(QStringLiteral("outgoing-id"), QStringLiteral("Target"), targetTime);
        ChatMessage after = sampleMessage(QStringLiteral("after-id"), QStringLiteral("After"), afterTime);
        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), incomingBefore, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), incoming, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), incomingAfter, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), before, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), outgoing, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), after, &error), qPrintable(error));
        QVERIFY2(store.markIncomingMarkerSent(QStringLiteral("me@example.org"),
                                              QStringLiteral("alice@example.org"),
                                              QStringLiteral("origin-id"), &error), qPrintable(error));
        QVERIFY2(store.markDisplayed(QStringLiteral("me@example.org"),
                                     QStringLiteral("bob@example.org"),
                                     QStringLiteral("outgoing-id"), &error), qPrintable(error));
        const auto incomingRows = store.loadMessages(QStringLiteral("me@example.org"),
                                                     QStringLiteral("alice@example.org"));
        QCOMPARE(incomingRows.size(), 3);
        QCOMPARE(incomingRows.at(0).id, QStringLiteral("origin-before"));
        QVERIFY(incomingRows.at(0).markable);
        QVERIFY(incomingRows.at(0).markerSent);
        QCOMPARE(incomingRows.at(1).id, QStringLiteral("origin-id"));
        QVERIFY(incomingRows.at(1).markable);
        QVERIFY(incomingRows.at(1).markerSent);
        QVERIFY(!incomingRows.at(1).displayed);
        QCOMPARE(incomingRows.at(1).markerId, QStringLiteral("wire-id"));
        QCOMPARE(incomingRows.at(2).id, QStringLiteral("origin-after"));
        QVERIFY(!incomingRows.at(2).markerSent);
        const auto outgoingRows = store.loadMessages(QStringLiteral("me@example.org"),
                                                     QStringLiteral("bob@example.org"));
        QCOMPARE(outgoingRows.size(), 3);
        QCOMPARE(outgoingRows.at(0).id, QStringLiteral("before-id"));
        QVERIFY(outgoingRows.at(0).displayed);
        QCOMPARE(outgoingRows.at(1).id, QStringLiteral("outgoing-id"));
        QVERIFY(outgoingRows.at(1).displayed);
        QCOMPARE(outgoingRows.at(2).id, QStringLiteral("after-id"));
        QVERIFY(!outgoingRows.at(2).displayed);
        QVERIFY(!outgoingRows.at(1).markable);
    }

    void migratesVersionOneDatabaseAndPreservesDeliveryState()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        const QString path = databasePath(directory);
        const QString connectionName = QStringLiteral("version-one-history-test");
        {
            QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                              connectionName);
            database.setDatabaseName(path);
            QVERIFY(database.open());
            {
                QSqlQuery query(database);
                QVERIFY(query.exec(QStringLiteral(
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
                    "out_of_band_url TEXT NOT NULL DEFAULT '')")));
                QVERIFY(query.exec(QStringLiteral(
                    "INSERT INTO messages "
                    "(account_jid, conversation_jid, sender_jid, recipient_jid, body, "
                    "message_id, sent_at_utc, outgoing, delivered, archived, out_of_band_url) "
                    "VALUES ('me@example.org', 'bob@example.org', 'me@example.org', "
                    "'bob@example.org', 'Already delivered', 'old-1', "
                    "'2026-11-29T10:00:00.000Z', 1, 1, 0, '')")));
                QVERIFY(query.exec(QStringLiteral("PRAGMA user_version = 1")));
            }
            database.close();
            database = QSqlDatabase();
        }
        QSqlDatabase::removeDatabase(connectionName);

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(path, &error), qPrintable(error));
        QCOMPARE(store.schemaVersion(&error), 3);
        const auto messages = store.loadMessages(QStringLiteral("me@example.org"),
                                                 QStringLiteral("bob@example.org"),
                                                 50, &error);
        QCOMPARE(messages.size(), 1);
        QCOMPARE(messages.constFirst().status, ChatMessageStatus::Delivered);
        QVERIFY(messages.constFirst().delivered);
    }

    void persistsAndRecoversQueuedMessagesAcrossRestart()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        const QString path = databasePath(directory);
        const auto timestamp = QDateTime::currentDateTimeUtc();
        ChatMessage queued = sampleMessage(QStringLiteral("offline-1"),
                                           QStringLiteral("Sent after reconnect"), timestamp);
        queued.status = ChatMessageStatus::Queued;

        {
            ChatHistoryStore store;
            QString error;
            QVERIFY2(store.open(path, &error), qPrintable(error));
            QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), queued, &error),
                     qPrintable(error));
            QCOMPARE(store.loadQueuedMessages(QStringLiteral("me@example.org")).size(), 1);
            QVERIFY2(store.updateMessageStatus(QStringLiteral("me@example.org"),
                                                QStringLiteral("bob@example.org"),
                                                QStringLiteral("offline-1"),
                                                ChatMessageStatus::Sending, &error),
                     qPrintable(error));
            QCOMPARE(store.loadQueuedMessages(QStringLiteral("me@example.org")).size(), 0);

            QVERIFY(!store.updateMessageStatus(QStringLiteral("me@example.org"),
                                               QStringLiteral("bob@example.org"),
                                               QStringLiteral("missing-id"),
                                               ChatMessageStatus::Sending, &error));
            QVERIFY(error.contains(QStringLiteral("No matching outgoing message")));
        }

        // Startup recovery treats an in-flight send as uncertain and queues it
        // again. The stable stanza/origin ID is retained for peer-side dedupe.
        ChatHistoryStore reopened;
        QString error;
        QVERIFY2(reopened.open(path, &error), qPrintable(error));
        const auto pending = reopened.loadQueuedMessages(QStringLiteral("me@example.org"),
                                                          50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(pending.size(), 1);
        QCOMPARE(pending.constFirst().id, QStringLiteral("offline-1"));
        QCOMPARE(pending.constFirst().status, ChatMessageStatus::Queued);

        QVERIFY2(reopened.updateMessageStatus(QStringLiteral("me@example.org"),
                                              QStringLiteral("bob@example.org"),
                                              QStringLiteral("offline-1"),
                                              ChatMessageStatus::Sent, &error),
                 qPrintable(error));
        QCOMPARE(reopened.loadQueuedMessages(QStringLiteral("me@example.org")).size(), 0);
    }


    void requeuesOnlyFailedUndeliveredMessagesForManualRetry()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));

        const QDateTime timestamp(QDate(2026, 12, 1), QTime(9, 30), Qt::UTC);
        ChatMessage failed = sampleMessage(QStringLiteral("failed-retry-1"),
                                           QStringLiteral("Keep this exact message"), timestamp);
        failed.status = ChatMessageStatus::Failed;
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), failed, &error),
                 qPrintable(error));

        ChatMessage queued;
        QVERIFY2(store.requeueFailedMessage(QStringLiteral("me@example.org"),
                                            QStringLiteral("bob@example.org"),
                                            QStringLiteral("failed-retry-1"),
                                            &queued, &error), qPrintable(error));
        QCOMPARE(queued.id, failed.id);
        QCOMPARE(queued.body, failed.body);
        QCOMPARE(queued.timestamp, failed.timestamp);
        QCOMPARE(queued.to, failed.to);
        QCOMPARE(queued.outOfBandUrl, failed.outOfBandUrl);
        QCOMPARE(queued.status, ChatMessageStatus::Queued);
        QVERIFY(!queued.delivered);

        const auto queue = store.loadQueuedMessages(QStringLiteral("me@example.org"), 50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(queue.size(), 1);
        QCOMPARE(queue.constFirst().id, failed.id);
        QCOMPARE(queue.constFirst().body, failed.body);

        ChatMessage secondAttempt;
        QVERIFY(!store.requeueFailedMessage(QStringLiteral("me@example.org"),
                                            QStringLiteral("bob@example.org"),
                                            QStringLiteral("failed-retry-1"),
                                            &secondAttempt, &error));
        QVERIFY(error.contains(QStringLiteral("not eligible")));

        ChatMessage delivered = sampleMessage(QStringLiteral("already-delivered"),
                                              QStringLiteral("Do not resend"), timestamp.addSecs(60));
        delivered.status = ChatMessageStatus::Failed;
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), delivered, &error),
                 qPrintable(error));
        QVERIFY2(store.markDelivered(QStringLiteral("me@example.org"),
                                     QStringLiteral("bob@example.org"),
                                     QStringLiteral("already-delivered"), &error),
                 qPrintable(error));
        QVERIFY(!store.requeueFailedMessage(QStringLiteral("me@example.org"),
                                            QStringLiteral("bob@example.org"),
                                            QStringLiteral("already-delivered"),
                                            &secondAttempt, &error));
        QVERIFY(error.contains(QStringLiteral("not eligible")));
    }

    void requeuesInFlightMessagesAfterDisconnect()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));
        ChatMessage sending = sampleMessage(QStringLiteral("retry-1"),
                                            QStringLiteral("Retry me"), QDateTime::currentDateTimeUtc());
        sending.status = ChatMessageStatus::Sending;
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), sending, &error),
                 qPrintable(error));
        QVERIFY2(store.requeueSendingMessages(QStringLiteral("me@example.org"), &error),
                 qPrintable(error));
        const auto queued = store.loadQueuedMessages(QStringLiteral("me@example.org"), 50, &error);
        QCOMPARE(queued.size(), 1);
        QCOMPARE(queued.constFirst().status, ChatMessageStatus::Queued);
    }

    void migratesVersionTwoDatabaseWithDisplayedMarkerColumns()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = databasePath(directory);
        const QString connectionName = QStringLiteral("version-two-history-test");
        {
            QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
            database.setDatabaseName(path);
            QVERIFY(database.open());
            {
                QSqlQuery query(database);
                QVERIFY(query.exec(QStringLiteral(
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
                    "status INTEGER NOT NULL DEFAULT 3)")));
                QVERIFY(query.exec(QStringLiteral(
                    "INSERT INTO messages "
                    "(account_jid, conversation_jid, sender_jid, recipient_jid, body, "
                    "message_id, sent_at_utc, outgoing, delivered, archived, out_of_band_url, status) "
                    "VALUES ('me@example.org', 'bob@example.org', 'me@example.org', "
                    "'bob@example.org', 'Old message', 'v2-id', "
                    "'2026-11-29T10:00:00.000Z', 1, 0, 0, '', 3)")));
                QVERIFY(query.exec(QStringLiteral("PRAGMA user_version = 2")));
            }
            database.close();
            database = QSqlDatabase();
        }
        QSqlDatabase::removeDatabase(connectionName);
        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(path, &error), qPrintable(error));
        QCOMPARE(store.schemaVersion(&error), 3);
        const auto messages = store.loadMessages(QStringLiteral("me@example.org"),
                                                 QStringLiteral("bob@example.org"), 50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(messages.size(), 1);
        QVERIFY(!messages.constFirst().displayed);
        QVERIFY(!messages.constFirst().markable);
        QVERIFY(!messages.constFirst().markerSent);
        QVERIFY(messages.constFirst().markerId.isEmpty());
    }

    void rejectsDatabaseFromANewerSchemaVersion()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        const QString path = databasePath(directory);
        const QString connectionName = QStringLiteral("future-schema-test");
        {
            QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"),
                                                              connectionName);
            database.setDatabaseName(path);
            QVERIFY(database.open());
            {
                QSqlQuery query(database);
                QVERIFY(query.exec(QStringLiteral("PRAGMA user_version = 99")));
            }
            database.close();
            database = QSqlDatabase();
        }
        QSqlDatabase::removeDatabase(connectionName);

        ChatHistoryStore store;
        QString error;
        QVERIFY(!store.open(path, &error));
        QVERIFY(error.contains(QStringLiteral("newer Asteria version")));
        QVERIFY(!store.isOpen());
    }
};

QTEST_GUILESS_MAIN(ChatHistoryStoreTest)
#include "tst_chathistorystore.moc"
