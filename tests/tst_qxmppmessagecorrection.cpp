#include <QXmppMessage.h>
#include <QtTest>

class QXmppMessageCorrectionTest final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void preservesOriginalMessageIdentifier();
    void roundTripsMessageReplyMetadata();
};

void QXmppMessageCorrectionTest::preservesOriginalMessageIdentifier()
{
    QXmppMessage correction;
    correction.setId(QStringLiteral("new-correction-id"));
    correction.setReplaceId(QStringLiteral("original-message-id"));
    correction.setBody(QStringLiteral("Corrected body"));

    QCOMPARE(correction.id(), QStringLiteral("new-correction-id"));
    QCOMPARE(correction.replaceId(), QStringLiteral("original-message-id"));
    QCOMPARE(correction.body(), QStringLiteral("Corrected body"));
}

void QXmppMessageCorrectionTest::roundTripsMessageReplyMetadata()
{
    QXmppMessage message;
    QXmpp::Reply reply;
    reply.id = QStringLiteral("referenced-origin-id");
    reply.to = QStringLiteral("bob@example.org/mobile");
    message.setReply(reply);

    const auto parsed = message.reply();
    QVERIFY(parsed.has_value());
    QCOMPARE(parsed->id, QStringLiteral("referenced-origin-id"));
    QCOMPARE(parsed->to, QStringLiteral("bob@example.org/mobile"));
}

QTEST_GUILESS_MAIN(QXmppMessageCorrectionTest)
#include "tst_qxmppmessagecorrection.moc"
