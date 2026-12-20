#include "OmemoReceiveStatus.h"

#include <QtTest>

class OmemoReceiveStatusTest final : public QObject
{
    Q_OBJECT

private Q_SLOTS:
    void recognisesUndecryptableOmemoText();
    void ignoresSuccessfullyDecryptedOmemoText();
    void ignoresOrdinaryMessages();
    void ignoresMessagesWithoutFallbackBody();
    void ignoresSessionInitiationWithoutEmE();
    void classifiesSuccessfulOmemoDecryption();
    void classifiesOtherEncryptionMethods();
    void classifiesOrdinaryMessagesAsNotEncrypted();
};

void OmemoReceiveStatusTest::recognisesUndecryptableOmemoText()
{
    QXmppMessage message;
    message.setEncryptionMethodNs(QStringLiteral("urn:xmpp:omemo:2"));
    message.setE2eeFallbackBody(QStringLiteral("Encrypted message could not be decrypted"));
    QVERIFY(Asteria::isUndecryptableOmemoTextMessage(message));
}

void OmemoReceiveStatusTest::ignoresSuccessfullyDecryptedOmemoText()
{
    QXmppMessage message;
    message.setEncryptionMethodNs(QStringLiteral("urn:xmpp:omemo:2"));
    message.setBody(QStringLiteral("decrypted text"));
    message.setE2eeFallbackBody(QStringLiteral("Encrypted message could not be decrypted"));
    QVERIFY(!Asteria::isUndecryptableOmemoTextMessage(message));
}

void OmemoReceiveStatusTest::ignoresOrdinaryMessages()
{
    QXmppMessage message;
    message.setBody(QStringLiteral("ordinary text"));
    QVERIFY(!Asteria::isUndecryptableOmemoTextMessage(message));
}

void OmemoReceiveStatusTest::ignoresMessagesWithoutFallbackBody()
{
    QXmppMessage message;
    message.setEncryptionMethodNs(QStringLiteral("urn:xmpp:omemo:2"));
    QVERIFY(!Asteria::isUndecryptableOmemoTextMessage(message));
}

void OmemoReceiveStatusTest::ignoresSessionInitiationWithoutEmE()
{
    QXmppMessage message;
    QVERIFY(!Asteria::isUndecryptableOmemoTextMessage(message));
}

void OmemoReceiveStatusTest::classifiesSuccessfulOmemoDecryption()
{
    QXmppMessage message;
    message.setBody(QStringLiteral("decrypted text"));
    QXmppE2eeMetadata metadata;
    metadata.setEncryption(QXmpp::Omemo2);
    message.setE2eeMetadata(metadata);

    QCOMPARE(Asteria::messageEncryptionStateForXmppMessage(message),
             ChatMessageEncryptionState::Omemo);
}

void OmemoReceiveStatusTest::classifiesOtherEncryptionMethods()
{
    QXmppMessage message;
    message.setEncryptionMethodNs(QStringLiteral("urn:example:other-encryption"));
    QCOMPARE(Asteria::messageEncryptionStateForXmppMessage(message),
             ChatMessageEncryptionState::OtherEncryption);
}

void OmemoReceiveStatusTest::classifiesOrdinaryMessagesAsNotEncrypted()
{
    QXmppMessage message;
    message.setBody(QStringLiteral("plain text"));
    QCOMPARE(Asteria::messageEncryptionStateForXmppMessage(message),
             ChatMessageEncryptionState::NotEncrypted);
}

QTEST_GUILESS_MAIN(OmemoReceiveStatusTest)
#include "tst_omemoreceivestatus.moc"
