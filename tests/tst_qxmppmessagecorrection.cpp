#include <QXmppMessage.h>
#include <QtTest>

class QXmppMessageCorrectionTest final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void preservesOriginalMessageIdentifier();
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

QTEST_GUILESS_MAIN(QXmppMessageCorrectionTest)
#include "tst_qxmppmessagecorrection.moc"
