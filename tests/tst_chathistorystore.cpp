#include "ChatHistoryStore.h"

#include <QtTest>

#include <QSqlDatabase>
#include <QSqlQuery>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QTemporaryDir>
#include <QStringList>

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
        ChatMessage olderMessage = sampleMessage(QStringLiteral("old-1"),
                                                  QStringLiteral("Older message"), older);
        olderMessage.encryptionState = ChatMessageEncryptionState::Omemo;
        ChatMessage newerMessage = sampleMessage(QStringLiteral("new-1"),
                                                  QStringLiteral("Newer message"), newer);
        newerMessage.encryptionState = ChatMessageEncryptionState::NotEncrypted;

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
        QCOMPARE(messages.at(0).encryptionState, ChatMessageEncryptionState::Omemo);
        QCOMPARE(messages.at(1).body, QStringLiteral("Newer message"));
        QCOMPARE(messages.at(1).timestamp, newer);
        QCOMPARE(messages.at(1).encryptionState, ChatMessageEncryptionState::NotEncrypted);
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

    void listsDistinctBareAccountJidsForCredentialMigration()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));

        const auto timestamp = QDateTime::currentDateTimeUtc();
        QVERIFY2(store.saveMessage(QStringLiteral("zeta@example.org"),
                                   sampleMessage(QStringLiteral("z1"), QStringLiteral("one"), timestamp),
                                   &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("alpha@example.org/mobile"),
                                   sampleMessage(QStringLiteral("a1"), QStringLiteral("two"), timestamp),
                                   &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("alpha@example.org/desktop"),
                                   sampleMessage(QStringLiteral("a2"), QStringLiteral("three"), timestamp),
                                   &error), qPrintable(error));

        QCOMPARE(store.accountJids(&error),
                 QStringList({QStringLiteral("alpha@example.org"),
                              QStringLiteral("zeta@example.org")}));
        QVERIFY2(error.isEmpty(), qPrintable(error));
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

    void searchesAcrossOnlyTheSuppliedDirectConversations()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));

        const auto timestamp = QDateTime::currentDateTimeUtc();
        ChatMessage first = sampleMessage(QStringLiteral("alice-hit"),
                                          QStringLiteral("Needle in Alice chat"), timestamp);
        first.conversationJid = QStringLiteral("alice@example.org");
        first.to = QStringLiteral("alice@example.org");
        ChatMessage second = sampleMessage(QStringLiteral("bob-hit"),
                                           QStringLiteral("Needle in Bob chat"), timestamp.addSecs(1));
        second.conversationJid = QStringLiteral("bob@example.org");
        second.to = QStringLiteral("bob@example.org");
        ChatMessage room = sampleMessage(QStringLiteral("room-hit"),
                                          QStringLiteral("Needle in room chat"), timestamp.addSecs(2));
        room.conversationJid = QStringLiteral("room@conference.example.org");
        room.to = QStringLiteral("room@conference.example.org");
        ChatMessage otherAccount = sampleMessage(QStringLiteral("other-hit"),
                                                  QStringLiteral("Needle in another account"), timestamp.addSecs(3));
        otherAccount.conversationJid = QStringLiteral("alice@example.org");
        otherAccount.to = QStringLiteral("alice@example.org");

        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), first, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), second, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), room, &error), qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("other@example.org"), otherAccount, &error), qPrintable(error));

        const auto results = store.searchMessagesForConversations(
            QStringLiteral("me@example.org"),
            {QStringLiteral("alice@example.org/mobile"),
             QStringLiteral("bob@example.org"),
             QStringLiteral("alice@example.org")},
            QStringLiteral("needle"), 20, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(results.size(), 2);
        QCOMPARE(results.at(0).id, QStringLiteral("alice-hit"));
        QCOMPARE(results.at(0).conversationJid, QStringLiteral("alice@example.org"));
        QCOMPARE(results.at(1).id, QStringLiteral("bob-hit"));
        QCOMPARE(results.at(1).conversationJid, QStringLiteral("bob@example.org"));

        const auto emptyScope = store.searchMessagesForConversations(
            QStringLiteral("me@example.org"), {}, QStringLiteral("needle"), 20, &error);
        QVERIFY(emptyScope.isEmpty());
        QVERIFY(!error.isEmpty());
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

    void persistsOutgoingEncryptionStateAcrossRestart()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = databasePath(directory);
        QString error;

        ChatMessage message = sampleMessage(QStringLiteral("omemo-state-1"),
                                            QStringLiteral("Encrypted text"),
                                            QDateTime::currentDateTimeUtc());
        message.encryptionState = ChatMessageEncryptionState::Pending;
        {
            ChatHistoryStore store;
            QVERIFY2(store.open(path, &error), qPrintable(error));
            QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), message, &error),
                     qPrintable(error));
            QVERIFY2(store.updateOutgoingMessageEncryptionState(
                         QStringLiteral("me@example.org"), QStringLiteral("bob@example.org"),
                         QStringLiteral("omemo-state-1"), ChatMessageEncryptionState::Omemo,
                         &error), qPrintable(error));
        }

        ChatHistoryStore reopened;
        QVERIFY2(reopened.open(path, &error), qPrintable(error));
        const auto messages = reopened.loadMessages(QStringLiteral("me@example.org"),
                                                     QStringLiteral("bob@example.org"), 20, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(messages.size(), 1);
        QCOMPARE(messages.constFirst().encryptionState, ChatMessageEncryptionState::Omemo);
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
        QCOMPARE(store.schemaVersion(&error), 7);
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



    void prunesExpiredHistoryButPreservesUndeliveredOutgoingMessages()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));

        const QDateTime cutoff(QDate(2026, 12, 1), QTime(0, 0), Qt::UTC);
        const QDateTime oldTime = cutoff.addSecs(-60);
        const QDateTime freshTime = cutoff.addSecs(60);

        ChatMessage incoming = sampleMessage(QStringLiteral("old-incoming"),
                                             QStringLiteral("Expired incoming"), oldTime);
        incoming.from = QStringLiteral("bob@example.org");
        incoming.to = QStringLiteral("me@example.org");
        incoming.outgoing = false;
        incoming.conversationJid = QStringLiteral("bob@example.org");
        incoming.status = ChatMessageStatus::Received;
        incoming.id = QStringLiteral("in-latest-origin");
        incoming.markerId = QStringLiteral("in-latest-wire");
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), incoming, &error),
                 qPrintable(error));

        ChatMessage delivered = sampleMessage(QStringLiteral("old-delivered"),
                                              QStringLiteral("Expired delivered"), oldTime);
        delivered.status = ChatMessageStatus::Sent;
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), delivered, &error),
                 qPrintable(error));
        QVERIFY2(store.markDelivered(QStringLiteral("me@example.org"),
                                     QStringLiteral("bob@example.org"),
                                     delivered.id, &error), qPrintable(error));

        const auto savePending = [&](const QString &id, ChatMessageStatus status) {
            ChatMessage message = sampleMessage(id, id, oldTime);
            message.status = status;
            return store.saveMessage(QStringLiteral("me@example.org"), message, &error);
        };
        QVERIFY2(savePending(QStringLiteral("old-failed"), ChatMessageStatus::Failed), qPrintable(error));
        QVERIFY2(savePending(QStringLiteral("old-queued"), ChatMessageStatus::Queued), qPrintable(error));
        QVERIFY2(savePending(QStringLiteral("old-sending"), ChatMessageStatus::Sending), qPrintable(error));
        QVERIFY2(savePending(QStringLiteral("old-sent-unconfirmed"), ChatMessageStatus::Sent), qPrintable(error));

        ChatMessage boundary = sampleMessage(QStringLiteral("at-cutoff"),
                                             QStringLiteral("At the cutoff"), cutoff);
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), boundary, &error),
                 qPrintable(error));
        ChatMessage recent = sampleMessage(QStringLiteral("recent"),
                                            QStringLiteral("Recent message"), freshTime);
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), recent, &error),
                 qPrintable(error));

        qint64 deleted = -1;
        QVERIFY2(store.pruneMessagesBefore(cutoff, &deleted, &error), qPrintable(error));
        QCOMPARE(deleted, qint64(2));

        const auto remaining = store.loadMessages(QStringLiteral("me@example.org"),
                                                  QStringLiteral("bob@example.org"), 50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QStringList ids;
        for (const auto &message : remaining)
            ids.append(message.id);
        QVERIFY(!ids.contains(QStringLiteral("old-incoming")));
        QVERIFY(!ids.contains(QStringLiteral("old-delivered")));
        QVERIFY(ids.contains(QStringLiteral("old-failed")));
        QVERIFY(ids.contains(QStringLiteral("old-queued")));
        QVERIFY(ids.contains(QStringLiteral("old-sending")));
        QVERIFY(ids.contains(QStringLiteral("old-sent-unconfirmed")));
        QVERIFY(ids.contains(QStringLiteral("at-cutoff")));
        QVERIFY(ids.contains(QStringLiteral("recent")));
    }

    void exportsAccountHistoryAsVersionedJsonLines()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));

        const QDateTime firstTime(QDate(2026, 12, 1), QTime(8, 0), Qt::UTC);
        const QDateTime secondTime(QDate(2026, 12, 1), QTime(9, 0), Qt::UTC);
        ChatMessage first = sampleMessage(QStringLiteral("export-1"),
                                          QStringLiteral("Hello, world 🐳"), firstTime);
        ChatMessage second = sampleMessage(QStringLiteral("export-2"),
                                           QStringLiteral("Second message"), secondTime);
        first.encryptionState = ChatMessageEncryptionState::Omemo;
        first.edited = true;
        first.replyToId = QStringLiteral("reply-origin-id");
        first.replyToJid = QStringLiteral("bob@example.org/mobile");
        first.replyPreview = QStringLiteral("A referenced message");
        second.encryptionState = ChatMessageEncryptionState::DecryptionFailed;
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), first, &error),
                 qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), second, &error),
                 qPrintable(error));

        ChatMessage otherAccount = sampleMessage(QStringLiteral("other-account"),
                                                  QStringLiteral("Must not be exported"), secondTime);
        QVERIFY2(store.saveMessage(QStringLiteral("other@example.org"), otherAccount, &error),
                 qPrintable(error));

        const QString exportPath = directory.filePath(QStringLiteral("history.jsonl"));
        QVERIFY2(store.exportMessages(QStringLiteral("me@example.org"), exportPath, &error),
                 qPrintable(error));
        QVERIFY2(error.isEmpty(), qPrintable(error));

        QFile file(exportPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QList<QByteArray> lines = file.readAll().split('\n');
        QCOMPARE(lines.size(), 4); // metadata + two records + final newline
        const QJsonObject header = QJsonDocument::fromJson(lines.at(0)).object();
        QCOMPARE(header.value(QStringLiteral("record")).toString(), QStringLiteral("metadata"));
        QCOMPARE(header.value(QStringLiteral("format")).toString(),
                 QStringLiteral("asteria-chat-history"));
        QCOMPARE(header.value(QStringLiteral("version")).toInt(), 1);
        QCOMPARE(header.value(QStringLiteral("accountJid")).toString(),
                 QStringLiteral("me@example.org"));
        QVERIFY(!header.contains(QStringLiteral("password")));

        const QJsonObject firstRecord = QJsonDocument::fromJson(lines.at(1)).object();
        const QJsonObject secondRecord = QJsonDocument::fromJson(lines.at(2)).object();
        QCOMPARE(firstRecord.value(QStringLiteral("record")).toString(), QStringLiteral("message"));
        QCOMPARE(firstRecord.value(QStringLiteral("messageId")).toString(), QStringLiteral("export-1"));
        QCOMPARE(firstRecord.value(QStringLiteral("body")).toString(), QStringLiteral("Hello, world 🐳"));
        QCOMPARE(firstRecord.value(QStringLiteral("encryptionState")).toString(), QStringLiteral("omemo"));
        QCOMPARE(firstRecord.value(QStringLiteral("replyToId")).toString(),
                 QStringLiteral("reply-origin-id"));
        QCOMPARE(firstRecord.value(QStringLiteral("replyToJid")).toString(),
                 QStringLiteral("bob@example.org/mobile"));
        QCOMPARE(firstRecord.value(QStringLiteral("replyPreview")).toString(),
                 QStringLiteral("A referenced message"));
        QCOMPARE(secondRecord.value(QStringLiteral("messageId")).toString(), QStringLiteral("export-2"));
        QCOMPARE(secondRecord.value(QStringLiteral("encryptionState")).toString(),
                 QStringLiteral("decryption-failed"));
        QVERIFY(!lines.at(1).contains("Must not be exported"));
        QVERIFY(!lines.at(2).contains("Must not be exported"));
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
        failed.encryptionState = ChatMessageEncryptionState::EncryptionFailed;
        failed.replyToId = QStringLiteral("failed-reply-origin");
        failed.replyToJid = QStringLiteral("bob@example.org/mobile");
        failed.replyPreview = QStringLiteral("Queued quote preview");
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
        QCOMPARE(queued.encryptionState, ChatMessageEncryptionState::Pending);
        QCOMPARE(queued.replyToId, QStringLiteral("failed-reply-origin"));
        QCOMPARE(queued.replyToJid, QStringLiteral("bob@example.org/mobile"));
        QCOMPARE(queued.replyPreview, QStringLiteral("Queued quote preview"));

        const auto queue = store.loadQueuedMessages(QStringLiteral("me@example.org"), 50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(queue.size(), 1);
        QCOMPARE(queue.constFirst().id, failed.id);
        QCOMPARE(queue.constFirst().body, failed.body);
        QCOMPARE(queue.constFirst().encryptionState, ChatMessageEncryptionState::Pending);
        QCOMPARE(queue.constFirst().replyToId, QStringLiteral("failed-reply-origin"));
        QCOMPARE(queue.constFirst().replyToJid, QStringLiteral("bob@example.org/mobile"));
        QCOMPARE(queue.constFirst().replyPreview, QStringLiteral("Queued quote preview"));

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

    void keepsUnencryptedModeWhenRequeuingFailedMessage()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));

        ChatMessage failed = sampleMessage(
            QStringLiteral("failed-plain-retry"),
            QStringLiteral("This message was explicitly sent without E2EE"),
            QDateTime::currentDateTimeUtc());
        failed.status = ChatMessageStatus::Failed;
        failed.encryptionState = ChatMessageEncryptionState::NotEncrypted;
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), failed, &error),
                 qPrintable(error));

        ChatMessage queued;
        QVERIFY2(store.requeueFailedMessage(QStringLiteral("me@example.org"),
                                            QStringLiteral("bob@example.org"),
                                            failed.id, &queued, &error),
                 qPrintable(error));
        QCOMPARE(queued.status, ChatMessageStatus::Queued);
        QCOMPARE(queued.encryptionState, ChatMessageEncryptionState::NotEncrypted);

        const auto pending = store.loadQueuedMessages(QStringLiteral("me@example.org"), 20, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(pending.size(), 1);
        QCOMPARE(pending.constFirst().id, failed.id);
        QCOMPARE(pending.constFirst().encryptionState, ChatMessageEncryptionState::NotEncrypted);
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
        sending.replyToId = QStringLiteral("restart-reply-origin");
        sending.replyToJid = QStringLiteral("bob@example.org/mobile");
        sending.replyPreview = QStringLiteral("Recovered reply preview");
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), sending, &error),
                 qPrintable(error));
        QVERIFY2(store.requeueSendingMessages(QStringLiteral("me@example.org"), &error),
                 qPrintable(error));
        const auto queued = store.loadQueuedMessages(QStringLiteral("me@example.org"), 50, &error);
        QCOMPARE(queued.size(), 1);
        QCOMPARE(queued.constFirst().status, ChatMessageStatus::Queued);
        QCOMPARE(queued.constFirst().replyToId, QStringLiteral("restart-reply-origin"));
        QCOMPARE(queued.constFirst().replyToJid, QStringLiteral("bob@example.org/mobile"));
        QCOMPARE(queued.constFirst().replyPreview, QStringLiteral("Recovered reply preview"));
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
        QCOMPARE(store.schemaVersion(&error), 7);
        const auto messages = store.loadMessages(QStringLiteral("me@example.org"),
                                                 QStringLiteral("bob@example.org"), 50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(messages.size(), 1);
        QVERIFY(!messages.constFirst().displayed);
        QVERIFY(!messages.constFirst().markable);
        QVERIFY(!messages.constFirst().markerSent);
        QVERIFY(messages.constFirst().markerId.isEmpty());
    }

    void migratesVersionThreeDatabaseWithFailureReasonColumn()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = databasePath(directory);
        const QString connectionName = QStringLiteral("version-three-history-test");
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
                    "status INTEGER NOT NULL DEFAULT 3,"
                    "displayed INTEGER NOT NULL DEFAULT 0,"
                    "markable INTEGER NOT NULL DEFAULT 0,"
                    "marker_sent INTEGER NOT NULL DEFAULT 0,"
                    "marker_id TEXT NOT NULL DEFAULT '')")));
                QVERIFY(query.exec(QStringLiteral(
                    "INSERT INTO messages "
                    "(account_jid, conversation_jid, sender_jid, recipient_jid, body, "
                    "message_id, sent_at_utc, outgoing, delivered, archived, out_of_band_url, "
                    "status, displayed, markable, marker_sent, marker_id) "
                    "VALUES ('me@example.org', 'bob@example.org', 'me@example.org', "
                    "'bob@example.org', 'Version three', 'v3-id', "
                    "'2026-12-01T10:00:00.000Z', 1, 0, 0, '', 3, 0, 0, 0, '')")));
                QVERIFY(query.exec(QStringLiteral("PRAGMA user_version = 3")));
            }
            database.close();
            database = QSqlDatabase();
        }
        QSqlDatabase::removeDatabase(connectionName);

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(path, &error), qPrintable(error));
        QCOMPARE(store.schemaVersion(&error), 7);
        const auto messages = store.loadMessages(QStringLiteral("me@example.org"),
                                                 QStringLiteral("bob@example.org"), 50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(messages.size(), 1);
        QVERIFY(messages.constFirst().failureReason.isEmpty());
        QCOMPARE(messages.constFirst().encryptionState, ChatMessageEncryptionState::Unknown);
    }

    void migratesVersionFourDatabaseWithUnknownEncryptionState()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = databasePath(directory);
        const QString connectionName = QStringLiteral("version-four-history-test");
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
                    "status INTEGER NOT NULL DEFAULT 3,"
                    "displayed INTEGER NOT NULL DEFAULT 0,"
                    "markable INTEGER NOT NULL DEFAULT 0,"
                    "marker_sent INTEGER NOT NULL DEFAULT 0,"
                    "marker_id TEXT NOT NULL DEFAULT '',"
                    "failure_reason TEXT NOT NULL DEFAULT '')")));
                QVERIFY(query.exec(QStringLiteral(
                    "INSERT INTO messages "
                    "(account_jid, conversation_jid, sender_jid, recipient_jid, body, "
                    "message_id, sent_at_utc, outgoing, delivered, archived, out_of_band_url, "
                    "status, displayed, markable, marker_sent, marker_id, failure_reason) "
                    "VALUES ('me@example.org', 'bob@example.org', 'me@example.org', "
                    "'bob@example.org', 'Version four', 'v4-id', "
                    "'2026-12-01T10:00:00.000Z', 1, 0, 0, '', 3, 0, 0, 0, '', '')")));
                QVERIFY(query.exec(QStringLiteral("PRAGMA user_version = 4")));
            }
            database.close();
            database = QSqlDatabase();
        }
        QSqlDatabase::removeDatabase(connectionName);

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(path, &error), qPrintable(error));
        QCOMPARE(store.schemaVersion(&error), 7);
        const auto messages = store.loadMessages(QStringLiteral("me@example.org"),
                                                 QStringLiteral("bob@example.org"), 50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(messages.size(), 1);
        QCOMPARE(messages.constFirst().body, QStringLiteral("Version four"));
        QCOMPARE(messages.constFirst().encryptionState, ChatMessageEncryptionState::Unknown);
    }


    void migratesVersionFiveDatabaseWithEditedColumn()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = databasePath(directory);
        const QString connectionName = QStringLiteral("version-five-history-test");
        {
            QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
            database.setDatabaseName(path);
            QVERIFY(database.open());
            QSqlQuery query(database);
            QVERIFY(query.exec(QStringLiteral(
                "CREATE TABLE messages ("
                "row_id INTEGER PRIMARY KEY AUTOINCREMENT,"
                "account_jid TEXT NOT NULL, conversation_jid TEXT NOT NULL,"
                "sender_jid TEXT NOT NULL, recipient_jid TEXT NOT NULL, body TEXT NOT NULL,"
                "message_id TEXT NOT NULL DEFAULT '', sent_at_utc TEXT NOT NULL,"
                "outgoing INTEGER NOT NULL, delivered INTEGER NOT NULL DEFAULT 0,"
                "archived INTEGER NOT NULL DEFAULT 0, out_of_band_url TEXT NOT NULL DEFAULT '',"
                "status INTEGER NOT NULL DEFAULT 3, displayed INTEGER NOT NULL DEFAULT 0,"
                "markable INTEGER NOT NULL DEFAULT 0, marker_sent INTEGER NOT NULL DEFAULT 0,"
                "marker_id TEXT NOT NULL DEFAULT '', failure_reason TEXT NOT NULL DEFAULT '',"
                "encryption_state INTEGER NOT NULL DEFAULT 0)")));
            QVERIFY(query.exec(QStringLiteral(
                "INSERT INTO messages "
                "(account_jid, conversation_jid, sender_jid, recipient_jid, body, message_id,"
                "sent_at_utc, outgoing, delivered, archived, out_of_band_url, status,"
                "displayed, markable, marker_sent, marker_id, failure_reason, encryption_state) "
                "VALUES ('me@example.org','bob@example.org','me@example.org','bob@example.org',"
                "'Version five','v5-id','2026-12-19T10:00:00.000Z',1,0,0,'',3,0,0,0,'','',3)")));
            QVERIFY(query.exec(QStringLiteral("PRAGMA user_version = 5")));
            database.close();
        }
        QSqlDatabase::removeDatabase(connectionName);

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(path, &error), qPrintable(error));
        QCOMPARE(store.schemaVersion(&error), 7);
        const auto messages = store.loadMessages(QStringLiteral("me@example.org"),
                                                 QStringLiteral("bob@example.org"), 50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(messages.size(), 1);
        QVERIFY(!messages.constFirst().edited);
    }


    void migratesVersionSixDatabaseWithReplyColumns()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = databasePath(directory);
        const QString connectionName = QStringLiteral("version-six-history-test");
        {
            QSqlDatabase database = QSqlDatabase::addDatabase(QStringLiteral("QSQLITE"), connectionName);
            database.setDatabaseName(path);
            QVERIFY(database.open());
            QSqlQuery query(database);
            QVERIFY(query.exec(QStringLiteral(
                "CREATE TABLE messages ("
                "row_id INTEGER PRIMARY KEY AUTOINCREMENT,"
                "account_jid TEXT NOT NULL, conversation_jid TEXT NOT NULL,"
                "sender_jid TEXT NOT NULL, recipient_jid TEXT NOT NULL, body TEXT NOT NULL,"
                "message_id TEXT NOT NULL DEFAULT '', sent_at_utc TEXT NOT NULL,"
                "outgoing INTEGER NOT NULL, delivered INTEGER NOT NULL DEFAULT 0,"
                "archived INTEGER NOT NULL DEFAULT 0, out_of_band_url TEXT NOT NULL DEFAULT '',"
                "status INTEGER NOT NULL DEFAULT 3, displayed INTEGER NOT NULL DEFAULT 0,"
                "markable INTEGER NOT NULL DEFAULT 0, marker_sent INTEGER NOT NULL DEFAULT 0,"
                "marker_id TEXT NOT NULL DEFAULT '', failure_reason TEXT NOT NULL DEFAULT '',"
                "encryption_state INTEGER NOT NULL DEFAULT 0, edited INTEGER NOT NULL DEFAULT 0)")));
            QVERIFY(query.exec(QStringLiteral(
                "INSERT INTO messages "
                "(account_jid, conversation_jid, sender_jid, recipient_jid, body, message_id,"
                "sent_at_utc, outgoing, delivered, archived, out_of_band_url, status,"
                "displayed, markable, marker_sent, marker_id, failure_reason, encryption_state, edited) "
                "VALUES ('me@example.org','bob@example.org','bob@example.org/mobile','me@example.org',"
                "'Version six','v6-id','2026-12-19T10:00:00.000Z',0,0,0,'',0,0,0,0,'','',3,0)")));
            QVERIFY(query.exec(QStringLiteral("PRAGMA user_version = 6")));
            database.close();
        }
        QSqlDatabase::removeDatabase(connectionName);

        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(path, &error), qPrintable(error));
        QCOMPARE(store.schemaVersion(&error), 7);
        const auto messages = store.loadMessages(QStringLiteral("me@example.org"),
                                                 QStringLiteral("bob@example.org"), 50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(messages.size(), 1);
        QVERIFY(messages.constFirst().replyToId.isEmpty());
        QVERIFY(messages.constFirst().replyToJid.isEmpty());
        QVERIFY(messages.constFirst().replyPreview.isEmpty());
    }

    void editsPersistOnlyTheLatestMessageFromItsSender()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        ChatHistoryStore store;
        QString error;
        QVERIFY2(store.open(databasePath(directory), &error), qPrintable(error));

        const QDateTime t1(QDate(2026, 12, 19), QTime(10, 0), Qt::UTC);
        const QDateTime t2(QDate(2026, 12, 19), QTime(10, 1), Qt::UTC);
        const QDateTime t3(QDate(2026, 12, 19), QTime(10, 2), Qt::UTC);
        ChatMessage oldOutgoing {QStringLiteral("me@example.org"),
                                 QStringLiteral("bob@example.org"),
                                 QStringLiteral("Old outgoing"),
                                 QStringLiteral("out-old"), t1, true, false, false,
                                 QStringLiteral("bob@example.org")};
        oldOutgoing.status = ChatMessageStatus::Sent;
        ChatMessage oldIncoming {QStringLiteral("bob@example.org/mobile"),
                                  QStringLiteral("me@example.org"),
                                  QStringLiteral("Old peer message"),
                                  QStringLiteral("in-old"), t1.addSecs(30), false, false, false,
                                  QStringLiteral("bob@example.org")};
        oldIncoming.status = ChatMessageStatus::Received;
        ChatMessage latestOutgoing = oldOutgoing;
        latestOutgoing.body = QStringLiteral("Latest outgoing");
        latestOutgoing.id = QStringLiteral("out-latest");
        latestOutgoing.timestamp = t2;
        latestOutgoing.markerId = QStringLiteral("out-latest-wire");
        latestOutgoing.status = ChatMessageStatus::Delivered;
        latestOutgoing.delivered = true;
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), oldOutgoing, &error),
                 qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), latestOutgoing, &error),
                 qPrintable(error));
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), oldIncoming, &error),
                 qPrintable(error));

        ChatMessage incoming {QStringLiteral("bob@example.org/mobile"),
                              QStringLiteral("me@example.org"),
                              QStringLiteral("Latest peer message"),
                              QStringLiteral("in-latest"), t3, false, false, false,
                              QStringLiteral("bob@example.org")};
        incoming.status = ChatMessageStatus::Received;
        incoming.id = QStringLiteral("in-latest-origin");
        incoming.markerId = QStringLiteral("in-latest-wire");
        QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), incoming, &error),
                 qPrintable(error));

        ChatMessage correctable;
        QVERIFY(!store.loadCorrectableOutgoingMessage(
            QStringLiteral("me@example.org"), QStringLiteral("bob@example.org"),
            QStringLiteral("out-old"), &correctable, &error));
        QVERIFY(!error.isEmpty());
        QVERIFY2(store.loadCorrectableOutgoingMessage(
            QStringLiteral("me@example.org"), QStringLiteral("bob@example.org"),
            QStringLiteral("out-latest"), &correctable, &error), qPrintable(error));
        QCOMPARE(correctable.body, QStringLiteral("Latest outgoing"));
        QCOMPARE(correctable.markerId, QStringLiteral("out-latest-wire"));
        QVERIFY(correctable.delivered);
        QVERIFY(!store.applyMessageCorrection(
            QStringLiteral("me@example.org"), QStringLiteral("bob@example.org"),
            QStringLiteral("in-latest"), QStringLiteral("mallory@example.org"), false,
            QStringLiteral("Spoofed correction"), ChatMessageEncryptionState::NotEncrypted,
            &error));
        QVERIFY(!store.applyMessageCorrection(
            QStringLiteral("me@example.org"), QStringLiteral("bob@example.org"),
            QStringLiteral("in-old"), QStringLiteral("bob@example.org"), false,
            QStringLiteral("Old incoming edit"), ChatMessageEncryptionState::NotEncrypted,
            &error));

        QVERIFY2(store.applyMessageCorrection(
            QStringLiteral("me@example.org"), QStringLiteral("bob@example.org"),
            QStringLiteral("out-latest-wire"), QStringLiteral("me@example.org"), true,
            QStringLiteral("Corrected outgoing"), ChatMessageEncryptionState::Omemo,
            &error), qPrintable(error));
        QVERIFY2(store.applyMessageCorrection(
            QStringLiteral("me@example.org"), QStringLiteral("bob@example.org"),
            QStringLiteral("in-latest-wire"), QStringLiteral("bob@example.org"), false,
            QStringLiteral("Corrected incoming"), ChatMessageEncryptionState::NotEncrypted,
            &error), qPrintable(error));

        const auto messages = store.loadMessages(QStringLiteral("me@example.org"),
                                                  QStringLiteral("bob@example.org"), 50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(messages.size(), 4);
        QCOMPARE(messages.at(1).body, QStringLiteral("Old peer message"));
        QCOMPARE(messages.at(2).body, QStringLiteral("Corrected outgoing"));
        QVERIFY(messages.at(2).edited);
        QCOMPARE(messages.at(2).status, ChatMessageStatus::Sent);
        QVERIFY(!messages.at(2).delivered);
        QCOMPARE(messages.at(2).encryptionState, ChatMessageEncryptionState::Omemo);
        QCOMPARE(messages.at(3).id, QStringLiteral("in-latest-origin"));
        QCOMPARE(messages.at(3).body, QStringLiteral("Corrected incoming"));
        QVERIFY(messages.at(3).edited);

        const QString exportPath = directory.filePath(QStringLiteral("corrections.jsonl"));
        QVERIFY2(store.exportMessages(QStringLiteral("me@example.org"), exportPath, &error),
                 qPrintable(error));
        QFile file(exportPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        const QList<QByteArray> lines = file.readAll().split('\n');
        const auto exportedOutgoing = QJsonDocument::fromJson(lines.at(3)).object();
        QVERIFY(exportedOutgoing.value(QStringLiteral("edited")).toBool());
    }

    void persistsFailureReasonAcrossRestartAndClearsOnRetry()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString path = databasePath(directory);
        QString error;

        const QString incomingFailure =
            QStringLiteral("This message arrived as OMEMO ciphertext, but this device could not decrypt it.");
        {
            ChatHistoryStore store;
            QVERIFY2(store.open(path, &error), qPrintable(error));
            ChatMessage failed = sampleMessage(QStringLiteral("failure-detail"),
                                                QStringLiteral("Please deliver"),
                                                QDateTime::currentDateTimeUtc());
            failed.status = ChatMessageStatus::Failed;
            failed.failureReason = QStringLiteral("remote-server-timeout");
            QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), failed, &error),
                     qPrintable(error));

            ChatMessage undecryptable = sampleMessage(
                QStringLiteral("incoming-undecryptable"),
                QStringLiteral("This message is encrypted with OMEMO but could not be decrypted"),
                QDateTime::currentDateTimeUtc().addSecs(1));
            undecryptable.from = QStringLiteral("bob@example.org/mobile");
            undecryptable.to = QStringLiteral("alice@example.org");
            undecryptable.outgoing = false;
            undecryptable.status = ChatMessageStatus::Received;
            undecryptable.outOfBandUrl.clear();
            undecryptable.failureReason = incomingFailure;
            QVERIFY2(store.saveMessage(QStringLiteral("me@example.org"), undecryptable, &error),
                     qPrintable(error));
        }

        ChatHistoryStore reopened;
        QVERIFY2(reopened.open(path, &error), qPrintable(error));
        auto messages = reopened.loadMessages(QStringLiteral("me@example.org"),
                                              QStringLiteral("bob@example.org"), 50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(messages.size(), 2);
        QCOMPARE(messages.at(0).failureReason, QStringLiteral("remote-server-timeout"));
        QCOMPARE(messages.at(1).failureReason, incomingFailure);
        QCOMPARE(messages.at(1).status, ChatMessageStatus::Received);
        QVERIFY(!messages.at(1).outgoing);

        ChatMessage retried;
        QVERIFY2(reopened.requeueFailedMessage(QStringLiteral("me@example.org"),
                                               QStringLiteral("bob@example.org"),
                                               QStringLiteral("failure-detail"),
                                               &retried, &error), qPrintable(error));
        QVERIFY(retried.failureReason.isEmpty());
        messages = reopened.loadMessages(QStringLiteral("me@example.org"),
                                         QStringLiteral("bob@example.org"), 50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(messages.size(), 2);
        QVERIFY(messages.at(0).failureReason.isEmpty());
        QCOMPARE(messages.at(0).status, ChatMessageStatus::Queued);
        QCOMPARE(messages.at(1).failureReason, incomingFailure);
    }

    void importsVersionOneHistoryWithoutFailureReason()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());
        const QString sourcePath = directory.filePath(QStringLiteral("source.sqlite3"));
        const QString destinationPath = directory.filePath(QStringLiteral("destination.sqlite3"));
        const QString exportPath = directory.filePath(QStringLiteral("legacy.jsonl"));
        QString error;

        ChatHistoryStore source;
        QVERIFY2(source.open(sourcePath, &error), qPrintable(error));
        QVERIFY2(source.saveMessage(QStringLiteral("me@example.org"),
                                    sampleMessage(QStringLiteral("legacy-1"),
                                                  QStringLiteral("Legacy backup"),
                                                  QDateTime(QDate(2026, 12, 1), QTime(8, 0), Qt::UTC)),
                                    &error), qPrintable(error));
        QVERIFY2(source.exportMessages(QStringLiteral("me@example.org"), exportPath, &error),
                 qPrintable(error));

        QFile file(exportPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QList<QByteArray> lines = file.readAll().split('\n');
        file.close();
        QVERIFY(lines.size() >= 3);
        QJsonObject record = QJsonDocument::fromJson(lines.at(1)).object();
        QVERIFY(record.contains(QStringLiteral("failureReason")));
        record.remove(QStringLiteral("failureReason"));
        QVERIFY(record.contains(QStringLiteral("encryptionState")));
        record.remove(QStringLiteral("encryptionState"));
        QVERIFY(record.contains(QStringLiteral("edited")));
        record.remove(QStringLiteral("edited"));

        QVERIFY(record.contains(QStringLiteral("replyToId")));
        record.remove(QStringLiteral("replyToId"));
        QVERIFY(record.contains(QStringLiteral("replyToJid")));
        record.remove(QStringLiteral("replyToJid"));
        QVERIFY(record.contains(QStringLiteral("replyPreview")));
        record.remove(QStringLiteral("replyPreview"));
        lines[1] = QJsonDocument(record).toJson(QJsonDocument::Compact);
        const QByteArray legacyExport = lines.join('\n');
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write(legacyExport), qint64(legacyExport.size()));
        file.close();

        ChatHistoryStore destination;
        QVERIFY2(destination.open(destinationPath, &error), qPrintable(error));
        int imported = 0;
        int duplicates = 0;
        QVERIFY2(destination.importMessages(QStringLiteral("me@example.org"), exportPath,
                                            &imported, &duplicates, &error), qPrintable(error));
        QCOMPARE(imported, 1);
        QCOMPARE(duplicates, 0);
        const auto messages = destination.loadMessages(QStringLiteral("me@example.org"),
                                                        QStringLiteral("bob@example.org"), 50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(messages.size(), 1);
        QCOMPARE(messages.constFirst().body, QStringLiteral("Legacy backup"));
        QVERIFY(messages.constFirst().failureReason.isEmpty());
        QCOMPARE(messages.constFirst().encryptionState, ChatMessageEncryptionState::Unknown);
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

    void importsAccountHistoryAndSkipsDuplicateRecords()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        const QString sourcePath = directory.filePath(QStringLiteral("source.sqlite3"));
        const QString destinationPath = directory.filePath(QStringLiteral("destination.sqlite3"));
        const QString exportPath = directory.filePath(QStringLiteral("history.jsonl"));
        QString error;

        ChatHistoryStore source;
        QVERIFY2(source.open(sourcePath, &error), qPrintable(error));
        ChatMessage first = sampleMessage(QStringLiteral("restore-1"),
                                          QStringLiteral("A restored message"),
                                          QDateTime(QDate(2026, 12, 1), QTime(8, 0), Qt::UTC));
        first.from = QStringLiteral("me@example.org/laptop");
        first.displayed = true;
        first.markable = true;
        first.markerSent = true;
        first.markerId = QStringLiteral("wire-marker-1");
        first.status = ChatMessageStatus::Failed;
        first.failureReason = QStringLiteral("remote-server-timeout");
        first.encryptionState = ChatMessageEncryptionState::Omemo;
        first.edited = true;
        first.replyToId = QStringLiteral("reply-origin-id");
        first.replyToJid = QStringLiteral("bob@example.org/mobile");
        first.replyPreview = QStringLiteral("A referenced message");
        QVERIFY2(source.saveMessage(QStringLiteral("me@example.org"), first, &error),
                 qPrintable(error));

        ChatMessage pending = sampleMessage(QStringLiteral("restore-pending"),
                                             QStringLiteral("Do not resend automatically"),
                                             QDateTime(QDate(2026, 12, 1), QTime(9, 0), Qt::UTC));
        pending.status = ChatMessageStatus::Queued;
        pending.encryptionState = ChatMessageEncryptionState::Pending;
        QVERIFY2(source.saveMessage(QStringLiteral("me@example.org"), pending, &error),
                 qPrintable(error));
        QVERIFY2(source.exportMessages(QStringLiteral("me@example.org"), exportPath, &error),
                 qPrintable(error));

        ChatHistoryStore destination;
        QVERIFY2(destination.open(destinationPath, &error), qPrintable(error));
        int imported = -1;
        int duplicates = -1;
        QVERIFY2(destination.importMessages(QStringLiteral("me@example.org"), exportPath,
                                            &imported, &duplicates, &error), qPrintable(error));
        QCOMPARE(imported, 2);
        QCOMPARE(duplicates, 0);

        const auto restored = destination.loadMessages(QStringLiteral("me@example.org"),
                                                        QStringLiteral("bob@example.org"),
                                                        50, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(restored.size(), 2);
        QCOMPARE(restored.at(0).id, QStringLiteral("restore-1"));
        QVERIFY(restored.at(0).displayed);
        QVERIFY(restored.at(0).markable);
        QVERIFY(restored.at(0).markerSent);
        QCOMPARE(restored.at(0).markerId, QStringLiteral("wire-marker-1"));
        QCOMPARE(restored.at(0).failureReason, QStringLiteral("remote-server-timeout"));
        QCOMPARE(restored.at(0).encryptionState, ChatMessageEncryptionState::Omemo);
        QVERIFY(restored.at(0).edited);

        QCOMPARE(restored.at(0).replyToId, QStringLiteral("reply-origin-id"));
        QCOMPARE(restored.at(0).replyToJid, QStringLiteral("bob@example.org/mobile"));
        QCOMPARE(restored.at(0).replyPreview, QStringLiteral("A referenced message"));

        const auto contextMessages = destination.loadContextMessages(
            QStringLiteral("me@example.org"), QStringLiteral("bob@example.org"),
            restored.at(0).historyRowId, 0, 0, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(contextMessages.size(), 1);
        QCOMPARE(contextMessages.constFirst().replyToId, QStringLiteral("reply-origin-id"));
        QCOMPARE(contextMessages.constFirst().replyToJid,
                 QStringLiteral("bob@example.org/mobile"));
        QCOMPARE(contextMessages.constFirst().replyPreview,
                 QStringLiteral("A referenced message"));

        const auto searchedMessages = destination.searchMessages(
            QStringLiteral("me@example.org"), QStringLiteral("bob@example.org"),
            QStringLiteral("A restored message"), 10, &error);
        QVERIFY2(error.isEmpty(), qPrintable(error));
        QCOMPARE(searchedMessages.size(), 1);
        QCOMPARE(searchedMessages.constFirst().replyToId, QStringLiteral("reply-origin-id"));
        QCOMPARE(searchedMessages.constFirst().replyPreview,
                 QStringLiteral("A referenced message"));
        QCOMPARE(restored.at(1).id, QStringLiteral("restore-pending"));
        QCOMPARE(restored.at(1).status, ChatMessageStatus::Failed);
        QCOMPARE(restored.at(1).encryptionState, ChatMessageEncryptionState::Pending);
        QCOMPARE(restored.at(1).failureReason,
                 QStringLiteral("Restored from backup; review before retrying"));

        QVERIFY2(destination.importMessages(QStringLiteral("me@example.org"), exportPath,
                                            &imported, &duplicates, &error), qPrintable(error));
        QCOMPARE(imported, 0);
        QCOMPARE(duplicates, 2);
        QCOMPARE(destination.loadMessages(QStringLiteral("me@example.org"),
                                          QStringLiteral("bob@example.org"), 50, &error).size(), 2);
    }

    void rejectsWrongAccountAndRollsBackMalformedImport()
    {
        QTemporaryDir directory;
        QVERIFY(directory.isValid());

        const QString sourcePath = directory.filePath(QStringLiteral("source.sqlite3"));
        const QString destinationPath = directory.filePath(QStringLiteral("destination.sqlite3"));
        const QString exportPath = directory.filePath(QStringLiteral("history.jsonl"));
        QString error;

        ChatHistoryStore source;
        QVERIFY2(source.open(sourcePath, &error), qPrintable(error));
        QVERIFY2(source.saveMessage(QStringLiteral("me@example.org"),
                                    sampleMessage(QStringLiteral("valid-1"), QStringLiteral("First"),
                                                  QDateTime(QDate(2026, 12, 1), QTime(8, 0), Qt::UTC)),
                                    &error), qPrintable(error));
        QVERIFY2(source.saveMessage(QStringLiteral("me@example.org"),
                                    sampleMessage(QStringLiteral("valid-2"), QStringLiteral("Second"),
                                                  QDateTime(QDate(2026, 12, 1), QTime(9, 0), Qt::UTC)),
                                    &error), qPrintable(error));
        QVERIFY2(source.exportMessages(QStringLiteral("me@example.org"), exportPath, &error),
                 qPrintable(error));

        ChatHistoryStore destination;
        QVERIFY2(destination.open(destinationPath, &error), qPrintable(error));
        int imported = 0;
        int duplicates = 0;
        QVERIFY(!destination.importMessages(QStringLiteral("other@example.org"), exportPath,
                                             &imported, &duplicates, &error));
        QVERIFY(error.contains(QStringLiteral("not the selected account")));

        QFile file(exportPath);
        QVERIFY(file.open(QIODevice::ReadOnly));
        QList<QByteArray> lines = file.readAll().split('\n');
        file.close();
        QVERIFY(lines.size() >= 3);
        lines[2] = QByteArray("{malformed JSON");
        const QByteArray malformed = lines.join('\n') + '\n';
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        QCOMPARE(file.write(malformed), qint64(malformed.size()));
        file.close();

        QVERIFY(!destination.importMessages(QStringLiteral("me@example.org"), exportPath,
                                             &imported, &duplicates, &error));
        QVERIFY(error.contains(QStringLiteral("line 3")));
        QCOMPARE(imported, 0);
        QCOMPARE(duplicates, 0);
        QCOMPARE(destination.loadMessages(QStringLiteral("me@example.org"),
                                          QStringLiteral("bob@example.org"), 50, &error).size(), 0);
    }

};

QTEST_GUILESS_MAIN(ChatHistoryStoreTest)
#include "tst_chathistorystore.moc"
