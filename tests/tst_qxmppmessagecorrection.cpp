#include <QDomDocument>
#include <QXmppMessage.h>
#include <QXmlStreamWriter>
#include <QtTest>

class QXmppMessageCorrectionTest final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void preservesOriginalMessageIdentifier();
    void roundTripsMessageReplyMetadata();
    void serialisesAndParsesReplyStanza();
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

void QXmppMessageCorrectionTest::serialisesAndParsesReplyStanza()
{
    QXmppMessage sent;
    sent.setFrom(QStringLiteral("alice@example.org/laptop"));
    sent.setTo(QStringLiteral("bob@example.org"));
    sent.setType(QXmppMessage::Chat);
    sent.setId(QStringLiteral("reply-stanza-id"));

    QXmpp::Reply reply;
    reply.id = QStringLiteral("referenced-origin-id");
    reply.to = QStringLiteral("bob@example.org/mobile");
    sent.setReply(reply);

    QByteArray xml;
    QXmlStreamWriter writer(&xml);
    sent.toXml(&writer);

    QVERIFY(xml.contains("urn:xmpp:reply:0"));

    QDomDocument document;
    const auto parseResult = document.setContent(
        xml, QDomDocument::ParseOption::UseNamespaceProcessing);
    QVERIFY2(parseResult,
             qPrintable(QStringLiteral("%1 at %2:%3")
                            .arg(parseResult.errorMessage)
                            .arg(parseResult.errorLine)
                            .arg(parseResult.errorColumn)));

    QXmppMessage received;
    received.parse(document.documentElement());

    QCOMPARE(received.from(), QStringLiteral("alice@example.org/laptop"));
    QCOMPARE(received.to(), QStringLiteral("bob@example.org"));
    QCOMPARE(received.id(), QStringLiteral("reply-stanza-id"));

    const auto parsedReply = received.reply();
    QVERIFY(parsedReply.has_value());
    QCOMPARE(parsedReply->id, QStringLiteral("referenced-origin-id"));
    QCOMPARE(parsedReply->to, QStringLiteral("bob@example.org/mobile"));
}

QTEST_GUILESS_MAIN(QXmppMessageCorrectionTest)
#include "tst_qxmppmessagecorrection.moc"
