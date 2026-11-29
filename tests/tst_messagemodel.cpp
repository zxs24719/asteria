#include "MessageModel.h"

#include <QtTest>

class MessageModelTest final : public QObject
{
    Q_OBJECT

private slots:
    void filtersMessagesByConversation()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("alice@example.org"));

        QVERIFY(model.append({QStringLiteral("bob@example.org"),
                              QStringLiteral("alice@example.org"),
                              QStringLiteral("Hello"),
                              QStringLiteral("m-1"),
                              QDateTime::currentDateTimeUtc(),
                              false, false, false}));
        QCOMPARE(model.rowCount(), 1);

        QVERIFY(model.append({QStringLiteral("carol@example.org"),
                              QStringLiteral("dave@example.org"),
                              QStringLiteral("Hidden in this view"),
                              QStringLiteral("m-2"),
                              QDateTime::currentDateTimeUtc(),
                              false, false, false}));
        QCOMPARE(model.rowCount(), 1);

        model.setConversation(QStringLiteral("dave@example.org"));
        QCOMPARE(model.rowCount(), 1);
        QCOMPARE(model.data(model.index(0, 0), MessageModel::BodyRole).toString(),
                 QStringLiteral("Hidden in this view"));
    }

    void rejectsDuplicateMessageIdentifiers()
    {
        MessageModel model;
        const ChatMessage message{QStringLiteral("bob@example.org"),
                                  QStringLiteral("alice@example.org"),
                                  QStringLiteral("Hello"),
                                  QStringLiteral("stable-id"),
                                  QDateTime::currentDateTimeUtc(),
                                  false, false, false};
        QVERIFY(model.append(message));
        QVERIFY(!model.append(message));
        QCOMPARE(model.rowCount(), 1);
    }

    void deliveryReceiptUpdatesOnlyTheMatchingMessage()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("alice@example.org"));
        QVERIFY(model.append({QStringLiteral("alice@example.org"),
                              QStringLiteral("bob@example.org"),
                              QStringLiteral("Hello"),
                              QStringLiteral("receipt-1"),
                              QDateTime::currentDateTimeUtc(),
                              true, false, false}));

        QVERIFY(!model.markDelivered(QStringLiteral("unknown")));
        QVERIFY(model.markDelivered(QStringLiteral("receipt-1")));
        QVERIFY(model.data(model.index(0, 0), MessageModel::DeliveredRole).toBool());
        QVERIFY(!model.markDelivered(QStringLiteral("receipt-1")));
    }
};

QTEST_GUILESS_MAIN(MessageModelTest)
#include "tst_messagemodel.moc"
