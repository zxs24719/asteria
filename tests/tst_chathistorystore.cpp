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
        }

        ChatHistoryStore reopened;
        QString error;
        QVERIFY2(reopened.open(databasePath(directory), &error), qPrintable(error));
        const auto messages = reopened.loadMessages(QStringLiteral("me@example.org"),
                                                    QStringLiteral("bob@example.org"));
        QCOMPARE(messages.size(), 1);
        QVERIFY(messages.constFirst().delivered);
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
