#include "MessageSendFailure.h"

#include <QtTest>

class MessageSendFailureTest final : public QObject
{
    Q_OBJECT

private slots:
    void socketWriteFailureIsTemporary()
    {
        QVERIFY(Asteria::classifyMessageSendFailure(
                    Asteria::MessageSendErrorKind::SocketWrite)
                == Asteria::MessageSendFailureCategory::TemporaryConnection);
    }

    void disconnectedFailureIsTemporary()
    {
        QVERIFY(Asteria::classifyMessageSendFailure(
                    Asteria::MessageSendErrorKind::Disconnected)
                == Asteria::MessageSendFailureCategory::TemporaryConnection);
    }

    void encryptionFailureRequiresAttention()
    {
        QVERIFY(Asteria::classifyMessageSendFailure(
                    Asteria::MessageSendErrorKind::Encryption)
                == Asteria::MessageSendFailureCategory::EncryptionRequiresAttention);
    }

    void unknownFailureIsConservative()
    {
        QVERIFY(Asteria::classifyMessageSendFailure(
                    Asteria::MessageSendErrorKind::Unknown)
                == Asteria::MessageSendFailureCategory::Unclassified);
    }
};

QTEST_GUILESS_MAIN(MessageSendFailureTest)
#include "tst_messagesendfailure.moc"
