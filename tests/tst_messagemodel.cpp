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


    void findsMessagesByStableOrWireIdentifierAndKeepsReplyMetadata()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("bob@example.org"));

        ChatMessage original {QStringLiteral("bob@example.org/mobile"),
                              QStringLiteral("me@example.org"),
                              QStringLiteral("The original"),
                              QStringLiteral("origin-id"),
                              QDateTime::currentDateTimeUtc(),
                              false, false, false,
                              QStringLiteral("bob@example.org")};
        original.markerId = QStringLiteral("wire-stanza-id");
        original.status = ChatMessageStatus::Received;
        QVERIFY(model.append(original));

        ChatMessage reply {QStringLiteral("me@example.org"),
                           QStringLiteral("bob@example.org"),
                           QStringLiteral("A reply"),
                           QStringLiteral("reply-id"),
                           QDateTime::currentDateTimeUtc().addSecs(1),
                           true, false, false,
                           QStringLiteral("bob@example.org")};
        reply.replyToId = QStringLiteral("origin-id");
        reply.replyToJid = QStringLiteral("bob@example.org/mobile");
        reply.replyPreview = QStringLiteral("The original");
        QVERIFY(model.append(reply));

        ChatMessage found;
        QVERIFY(model.findMessage(QStringLiteral("bob@example.org"),
                                  QStringLiteral("origin-id"), &found));
        QCOMPARE(found.id, QStringLiteral("origin-id"));
        QVERIFY(model.findMessage(QStringLiteral("bob@example.org"),
                                  QStringLiteral("wire-stanza-id"), &found));
        QCOMPARE(found.body, QStringLiteral("The original"));

        QCOMPARE(model.data(model.index(1, 0), MessageModel::ReplyToIdRole).toString(),
                 QStringLiteral("origin-id"));
        QCOMPARE(model.data(model.index(1, 0), MessageModel::ReplyToJidRole).toString(),
                 QStringLiteral("bob@example.org/mobile"));
        QCOMPARE(model.data(model.index(1, 0), MessageModel::ReplyPreviewRole).toString(),
                 QStringLiteral("The original"));
        QVERIFY(!model.findMessage(QStringLiteral("alice@example.org"),
                                   QStringLiteral("origin-id"), &found));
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


    void keepsLiveAndArchivedMessagesChronological()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("alice@example.org"));
        const QDateTime later(QDate(2026, 11, 29), QTime(12, 0), Qt::UTC);
        const QDateTime earlier(QDate(2026, 11, 29), QTime(10, 0), Qt::UTC);

        QVERIFY(model.append({QStringLiteral("alice@example.org"),
                              QStringLiteral("bob@example.org"),
                              QStringLiteral("Live message"),
                              QStringLiteral("live-1"),
                              later, true, false, false}));
        QVERIFY(model.append({QStringLiteral("bob@example.org"),
                              QStringLiteral("alice@example.org"),
                              QStringLiteral("Archived message"),
                              QStringLiteral("archive-1"),
                              earlier, false, false, true}));

        QCOMPARE(model.rowCount(), 2);
        QCOMPARE(model.data(model.index(0, 0), MessageModel::BodyRole).toString(),
                 QStringLiteral("Archived message"));
        QCOMPARE(model.data(model.index(1, 0), MessageModel::BodyRole).toString(),
                 QStringLiteral("Live message"));
    }


    void mergesArchivePagesChronologicallyAndDeduplicatesOverlap()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("alice@example.org"));
        const QDateTime older(QDate(2026, 11, 28), QTime(9, 0), Qt::UTC);
        const QDateTime middle(QDate(2026, 11, 28), QTime(10, 0), Qt::UTC);
        const QDateTime newer(QDate(2026, 11, 28), QTime(11, 0), Qt::UTC);

        // First page: the most recent messages.
        QVERIFY(model.append({QStringLiteral("bob@example.org"),
                              QStringLiteral("alice@example.org"),
                              QStringLiteral("Middle page item"),
                              QStringLiteral("archive-middle"),
                              middle, false, false, true,
                              QStringLiteral("alice@example.org")}));
        QVERIFY(model.append({QStringLiteral("bob@example.org"),
                              QStringLiteral("alice@example.org"),
                              QStringLiteral("Newest page item"),
                              QStringLiteral("archive-newest"),
                              newer, false, false, true,
                              QStringLiteral("alice@example.org")}));

        // The next (older) page may overlap a boundary item on some servers.
        QVERIFY(model.append({QStringLiteral("bob@example.org"),
                              QStringLiteral("alice@example.org"),
                              QStringLiteral("Oldest page item"),
                              QStringLiteral("archive-oldest"),
                              older, false, false, true,
                              QStringLiteral("alice@example.org")}));
        QVERIFY(!model.append({QStringLiteral("bob@example.org"),
                               QStringLiteral("alice@example.org"),
                               QStringLiteral("Duplicate boundary item"),
                               QStringLiteral("archive-middle"),
                               middle, false, false, true,
                               QStringLiteral("alice@example.org")}));

        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(model.data(model.index(0, 0), MessageModel::BodyRole).toString(),
                 QStringLiteral("Oldest page item"));
        QCOMPARE(model.data(model.index(1, 0), MessageModel::BodyRole).toString(),
                 QStringLiteral("Middle page item"));
        QCOMPARE(model.data(model.index(2, 0), MessageModel::BodyRole).toString(),
                 QStringLiteral("Newest page item"));
    }

    void scopesIdentifiersAndReceiptsToTheConversation()
    {
        MessageModel model;
        const QDateTime now = QDateTime::currentDateTimeUtc();
        QVERIFY(model.append({QStringLiteral("alice@example.org"),
                              QStringLiteral("bob@example.org"),
                              QStringLiteral("Message to Bob"),
                              QStringLiteral("same-stanza-id"),
                              now, true, false, false}));
        QVERIFY(model.append({QStringLiteral("alice@example.org"),
                              QStringLiteral("carol@example.org"),
                              QStringLiteral("Message to Carol"),
                              QStringLiteral("same-stanza-id"),
                              now, true, false, false}));
        QCOMPARE(model.rowCount(), 2);

        QVERIFY(model.markDelivered(QStringLiteral("carol@example.org"),
                                    QStringLiteral("same-stanza-id")));
        QCOMPARE(model.data(model.index(0, 0), MessageModel::DeliveredRole).toBool(), false);
        QCOMPARE(model.data(model.index(1, 0), MessageModel::DeliveredRole).toBool(), true);

        QVERIFY(!model.markDelivered(QStringLiteral("dave@example.org"),
                                     QStringLiteral("same-stanza-id")));
    }


    void deduplicatesRoomEchoAgainstOptimisticOutgoingMessage()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("room@conference.example.org"));
        const QDateTime now = QDateTime::currentDateTimeUtc();

        QVERIFY(model.append({QStringLiteral("room@conference.example.org/alice"),
                              QStringLiteral("room@conference.example.org"),
                              QStringLiteral("A group message"),
                              QStringLiteral("room-message-1"),
                              now, true, false, false,
                              QStringLiteral("room@conference.example.org")}));

        // The MUC server echoes the stanza from the occupant JID to the
        // user's bare JID. The conversation identity remains the room JID.
        QVERIFY(!model.append({QStringLiteral("room@conference.example.org/alice"),
                               QStringLiteral("alice@example.org"),
                               QStringLiteral("A group message"),
                               QStringLiteral("room-message-1"),
                               now, true, false, false,
                               QStringLiteral("room@conference.example.org")}));
        QCOMPARE(model.rowCount(), 1);

        // Another room occupant is a different sender even though the bare
        // room JID is the same and the stanza ID happens to collide.
        QVERIFY(model.append({QStringLiteral("room@conference.example.org/bob"),
                              QStringLiteral("alice@example.org"),
                              QStringLiteral("A different occupant message"),
                              QStringLiteral("room-message-1"),
                              now, false, false, false,
                              QStringLiteral("room@conference.example.org")}));
        QCOMPARE(model.rowCount(), 2);
    }


    void exposesOutOfBandFileUrl()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("alice@example.org"));
        const QString fileUrl = QStringLiteral("https://files.example.org/share/report.pdf");
        QVERIFY(model.append({QStringLiteral("bob@example.org"),
                              QStringLiteral("alice@example.org"),
                              QStringLiteral("report.pdf\n") + fileUrl,
                              QStringLiteral("file-message-1"),
                              QDateTime::currentDateTimeUtc(),
                              false, false, false,
                              QStringLiteral("alice@example.org"),
                              fileUrl}));
        QCOMPARE(model.data(model.index(0, 0), MessageModel::OutOfBandUrlRole).toString(),
                 fileUrl);
    }

    void displayedMarkersUpdateOnlyTheMatchingOutgoingMessage()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("bob@example.org"));
        QVERIFY(model.append({QStringLiteral("alice@example.org"),
                              QStringLiteral("bob@example.org"),
                              QStringLiteral("Hello"),
                              QStringLiteral("stanza-1"),
                              QDateTime::currentDateTimeUtc(),
                              true, false, false}));
        QVERIFY(!model.markDisplayed(QStringLiteral("carol@example.org"),
                                     QStringLiteral("stanza-1")));
        QVERIFY(model.markDisplayed(QStringLiteral("bob@example.org"),
                                    QStringLiteral("stanza-1")));
        QVERIFY(model.data(model.index(0, 0), MessageModel::DisplayedRole).toBool());
        QVERIFY(!model.markDisplayed(QStringLiteral("bob@example.org"),
                                     QStringLiteral("stanza-1")));
    }

    void incomingMarkableMessageCanBeAcknowledgedOnlyOnce()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("alice@example.org"));
        ChatMessage incoming {QStringLiteral("alice@example.org/phone"),
                              QStringLiteral("me@example.org"),
                              QStringLiteral("Please display me"),
                              QStringLiteral("origin-1"),
                              QDateTime::currentDateTimeUtc(),
                              false, false, false,
                              QStringLiteral("alice@example.org")};
        incoming.markable = true;
        incoming.markerId = QStringLiteral("wire-stanza-1");
        QVERIFY(model.append(incoming));
        QVERIFY(model.isIncomingMarkable(QStringLiteral("alice@example.org"),
                                         QStringLiteral("origin-1"),
                                         QStringLiteral("wire-stanza-1")));
        QVERIFY(!model.isIncomingMarkable(QStringLiteral("alice@example.org"),
                                          QStringLiteral("origin-1"),
                                          QStringLiteral("wrong-wire-id")));
        QVERIFY(model.markIncomingMarkerSent(QStringLiteral("alice@example.org"),
                                              QStringLiteral("origin-1")));
        QVERIFY(model.data(model.index(0, 0), MessageModel::MarkerSentRole).toBool());
        QVERIFY(!model.isIncomingMarkable(QStringLiteral("alice@example.org"),
                                          QStringLiteral("origin-1"),
                                          QStringLiteral("wire-stanza-1")));
    }

    void markerSentFrontierAdvancesThroughEarlierIncomingMessages()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("alice@example.org"));
        const QDateTime t1(QDate(2026, 11, 30), QTime(8, 0), Qt::UTC);
        const QDateTime t2(QDate(2026, 11, 30), QTime(9, 0), Qt::UTC);
        const QDateTime t3(QDate(2026, 11, 30), QTime(10, 0), Qt::UTC);
        auto incoming = [](const QString &id, const QDateTime &time) {
            ChatMessage message {QStringLiteral("alice@example.org/phone"),
                                 QStringLiteral("me@example.org"), id, id, time,
                                 false, false, false, QStringLiteral("alice@example.org")};
            message.markable = true;
            message.markerId = QStringLiteral("wire-") + id;
            return message;
        };
        QVERIFY(model.append(incoming(QStringLiteral("one"), t1)));
        QVERIFY(model.append(incoming(QStringLiteral("two"), t2)));
        QVERIFY(model.append(incoming(QStringLiteral("three"), t3)));

        QVERIFY(model.markIncomingMarkerSent(QStringLiteral("alice@example.org"),
                                              QStringLiteral("two")));
        QVERIFY(model.data(model.index(0, 0), MessageModel::MarkerSentRole).toBool());
        QVERIFY(model.data(model.index(1, 0), MessageModel::MarkerSentRole).toBool());
        QVERIFY(!model.data(model.index(2, 0), MessageModel::MarkerSentRole).toBool());
        QVERIFY(!model.isIncomingMarkable(QStringLiteral("alice@example.org"),
                                          QStringLiteral("one"), QStringLiteral("wire-one")));
        QVERIFY(model.isIncomingMarkable(QStringLiteral("alice@example.org"),
                                         QStringLiteral("three"), QStringLiteral("wire-three")));
    }

    void displayedMarkersAdvanceThroughEarlierOutgoingMessages()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("bob@example.org"));
        const QDateTime t1(QDate(2026, 11, 30), QTime(10, 0), Qt::UTC);
        const QDateTime t2(QDate(2026, 11, 30), QTime(10, 1), Qt::UTC);
        const QDateTime t3(QDate(2026, 11, 30), QTime(10, 2), Qt::UTC);
        QVERIFY(model.append({QStringLiteral("me@example.org"), QStringLiteral("bob@example.org"),
                              QStringLiteral("one"), QStringLiteral("one"), t1, true, false, false}));
        QVERIFY(model.append({QStringLiteral("me@example.org"), QStringLiteral("carol@example.org"),
                              QStringLiteral("unrelated"), QStringLiteral("other"), t2, true, false, false}));
        QVERIFY(model.append({QStringLiteral("me@example.org"), QStringLiteral("bob@example.org"),
                              QStringLiteral("two"), QStringLiteral("two"), t2, true, false, false}));
        QVERIFY(model.append({QStringLiteral("me@example.org"), QStringLiteral("bob@example.org"),
                              QStringLiteral("three"), QStringLiteral("three"), t3, true, false, false}));

        QVERIFY(model.markDisplayed(QStringLiteral("bob@example.org"), QStringLiteral("two")));
        QCOMPARE(model.rowCount(), 3);
        QVERIFY(model.data(model.index(0, 0), MessageModel::DisplayedRole).toBool());
        QVERIFY(model.data(model.index(1, 0), MessageModel::DisplayedRole).toBool());
        QVERIFY(!model.data(model.index(2, 0), MessageModel::DisplayedRole).toBool());
        QVERIFY(!model.markDisplayed(QStringLiteral("bob@example.org"), QStringLiteral("missing")));
        QVERIFY(!model.markDisplayed(QStringLiteral("bob@example.org"), QStringLiteral("one")));
        QVERIFY(model.data(model.index(0, 0), MessageModel::DisplayedRole).toBool());
        QVERIFY(model.data(model.index(1, 0), MessageModel::DisplayedRole).toBool());
    }

    void doesNotTreatOwnOtherResourceMessagesAsIncoming()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("alice@example.org"));
        ChatMessage carbonCopy {QStringLiteral("me@example.org/tablet"),
                                QStringLiteral("alice@example.org"),
                                QStringLiteral("Sent from another device"),
                                QStringLiteral("origin-carbon"),
                                QDateTime::currentDateTimeUtc(),
                                true, false, false,
                                QStringLiteral("alice@example.org")};
        carbonCopy.markable = true;
        carbonCopy.markerId = QStringLiteral("wire-carbon");
        QVERIFY(model.append(carbonCopy));
        QVERIFY(!model.isIncomingMarkable(QStringLiteral("me@example.org"),
                                          QStringLiteral("origin-carbon"),
                                          QStringLiteral("wire-carbon")));
    }

    void setMessageEncryptionStateUpdatesOutgoingOnly()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("bob@example.org"));

        ChatMessage outgoing {QStringLiteral("alice@example.org/mobile"),
                              QStringLiteral("bob@example.org"),
                              QStringLiteral("hello"),
                              QStringLiteral("outgoing-encryption"),
                              QDateTime::currentDateTimeUtc(),
                              true, false, false,
                              QStringLiteral("bob@example.org")};
        outgoing.encryptionState = ChatMessageEncryptionState::Pending;
        QVERIFY(model.append(outgoing));

        ChatMessage incoming = outgoing;
        incoming.from = QStringLiteral("bob@example.org/laptop");
        incoming.to = QStringLiteral("alice@example.org/mobile");
        incoming.id = QStringLiteral("incoming-encryption");
        incoming.outgoing = false;
        incoming.encryptionState = ChatMessageEncryptionState::NotEncrypted;
        QVERIFY(model.append(incoming));

        QVERIFY(model.setMessageEncryptionState(
            QStringLiteral("bob@example.org"), QStringLiteral("outgoing-encryption"),
            ChatMessageEncryptionState::Omemo));
        QCOMPARE(model.data(model.index(0, 0), MessageModel::EncryptionStateRole).toString(),
                 QStringLiteral("omemo"));
        QVERIFY(!model.setMessageEncryptionState(
            QStringLiteral("bob@example.org"), QStringLiteral("incoming-encryption"),
            ChatMessageEncryptionState::Omemo));
    }


    void correctsOnlyTheLatestOutgoingDirectMessage()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("bob@example.org"));
        const QDateTime firstTime(QDate(2026, 12, 19), QTime(10, 0), Qt::UTC);
        const QDateTime incomingTime(QDate(2026, 12, 19), QTime(10, 1), Qt::UTC);
        const QDateTime lastTime(QDate(2026, 12, 19), QTime(10, 2), Qt::UTC);

        ChatMessage first {QStringLiteral("me@example.org"),
                           QStringLiteral("bob@example.org"),
                           QStringLiteral("First"),
                           QStringLiteral("first-edit"),
                           firstTime, true, false, false,
                           QStringLiteral("bob@example.org")};
        first.status = ChatMessageStatus::Sent;
        QVERIFY(model.append(first));

        ChatMessage incoming {QStringLiteral("bob@example.org/mobile"),
                              QStringLiteral("me@example.org"),
                              QStringLiteral("A reply"),
                              QStringLiteral("reply-edit"),
                              incomingTime, false, false, false,
                              QStringLiteral("bob@example.org")};
        incoming.status = ChatMessageStatus::Received;
        incoming.id = QStringLiteral("reply-origin-id");
        incoming.markerId = QStringLiteral("reply-stanza-id");
        QVERIFY(model.append(incoming));

        QVERIFY(model.applyMessageCorrection(
            QStringLiteral("bob@example.org"), QStringLiteral("reply-stanza-id"),
            QStringLiteral("bob@example.org"), false, QStringLiteral("Corrected reply"),
            ChatMessageEncryptionState::NotEncrypted));
        QCOMPARE(model.data(model.index(1, 0), MessageModel::BodyRole).toString(),
                 QStringLiteral("Corrected reply"));
        QVERIFY(model.data(model.index(1, 0), MessageModel::EditedRole).toBool());

        QCOMPARE(model.data(model.index(0, 0), MessageModel::CanCorrectRole).toBool(), true);

        ChatMessage last {QStringLiteral("me@example.org"),
                          QStringLiteral("bob@example.org"),
                          QStringLiteral("Second"),
                          QStringLiteral("last-edit"),
                          lastTime, true, false, false,
                          QStringLiteral("bob@example.org")};
        last.status = ChatMessageStatus::Sending;
        QVERIFY(model.append(last));

        QCOMPARE(model.data(model.index(0, 0), MessageModel::CanCorrectRole).toBool(), true);
        QCOMPARE(model.data(model.index(2, 0), MessageModel::CanCorrectRole).toBool(), false);
        QVERIFY(model.setMessageStatus(QStringLiteral("bob@example.org"),
                                       QStringLiteral("last-edit"), ChatMessageStatus::Sent));
        QCOMPARE(model.data(model.index(0, 0), MessageModel::CanCorrectRole).toBool(), false);
        QCOMPARE(model.data(model.index(2, 0), MessageModel::CanCorrectRole).toBool(), true);
        QVERIFY(model.setMessageStatus(QStringLiteral("bob@example.org"),
                                       QStringLiteral("last-edit"), ChatMessageStatus::Delivered));
        QVERIFY(model.data(model.index(2, 0), MessageModel::DeliveredRole).toBool());

        QVERIFY(model.applyMessageCorrection(
            QStringLiteral("bob@example.org"), QStringLiteral("last-edit"),
            QStringLiteral("me@example.org"), true, QStringLiteral("Corrected second"),
            ChatMessageEncryptionState::Omemo));
        QCOMPARE(model.data(model.index(2, 0), MessageModel::BodyRole).toString(),
                 QStringLiteral("Corrected second"));
        QVERIFY(model.data(model.index(2, 0), MessageModel::EditedRole).toBool());
        QCOMPARE(model.data(model.index(2, 0), MessageModel::EncryptionStateRole).toString(),
                 QStringLiteral("omemo"));
        QCOMPARE(model.data(model.index(2, 0), MessageModel::StatusRole).toString(),
                 QStringLiteral("sent"));
        QVERIFY(!model.data(model.index(2, 0), MessageModel::DeliveredRole).toBool());

        QVERIFY(!model.applyMessageCorrection(
            QStringLiteral("bob@example.org"), QStringLiteral("last-edit"),
            QStringLiteral("mallory@example.org"), true, QStringLiteral("Spoofed"),
            ChatMessageEncryptionState::NotEncrypted));
    }

    void exposesAndUpdatesOutgoingMessageStatus()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("bob@example.org"));

        ChatMessage queued {QStringLiteral("alice@example.org"),
                            QStringLiteral("bob@example.org"),
                            QStringLiteral("Queued message"),
                            QStringLiteral("queued-1"),
                            QDateTime::currentDateTimeUtc(),
                            true, false, false,
                            QStringLiteral("bob@example.org")};
        queued.status = ChatMessageStatus::Queued;
        QVERIFY(model.append(queued));
        QCOMPARE(model.data(model.index(0, 0), MessageModel::StatusRole).toString(),
                 QStringLiteral("queued"));

        QVERIFY(model.setMessageStatus(QStringLiteral("bob@example.org"),
                                       QStringLiteral("queued-1"),
                                       ChatMessageStatus::Sending));
        QCOMPARE(model.data(model.index(0, 0), MessageModel::StatusRole).toString(),
                 QStringLiteral("sending"));

        QVERIFY(model.setMessageStatus(QStringLiteral("bob@example.org"),
                                       QStringLiteral("queued-1"),
                                       ChatMessageStatus::Sent));
        QCOMPARE(model.data(model.index(0, 0), MessageModel::StatusRole).toString(),
                 QStringLiteral("sent"));

        QVERIFY(model.markDelivered(QStringLiteral("bob@example.org"),
                                    QStringLiteral("queued-1")));
        QCOMPARE(model.data(model.index(0, 0), MessageModel::StatusRole).toString(),
                 QStringLiteral("delivered"));
        QVERIFY(!model.setMessageStatus(QStringLiteral("bob@example.org"),
                                        QStringLiteral("queued-1"),
                                        ChatMessageStatus::Failed));
        QCOMPARE(model.data(model.index(0, 0), MessageModel::StatusRole).toString(),
                 QStringLiteral("delivered"));
    }


    void failedOutgoingMessageCanBeQueuedAgain()
    {
        MessageModel model;
        model.setConversation(QStringLiteral("bob@example.org"));
        ChatMessage failed {QStringLiteral("alice@example.org"),
                            QStringLiteral("bob@example.org"),
                            QStringLiteral("Please retry"),
                            QStringLiteral("retry-stable-id"),
                            QDateTime::currentDateTimeUtc(),
                            true, false, false,
                            QStringLiteral("bob@example.org")};
        failed.status = ChatMessageStatus::Failed;
        failed.failureReason = QStringLiteral("remote-server-timeout");
        QVERIFY(model.append(failed));
        QCOMPARE(model.data(model.index(0, 0), MessageModel::FailureReasonRole).toString(),
                 QStringLiteral("remote-server-timeout"));
        QCOMPARE(model.data(model.index(0, 0), MessageModel::StatusRole).toString(),
                 QStringLiteral("failed"));

        QVERIFY(model.setMessageStatus(QStringLiteral("bob@example.org"),
                                       QStringLiteral("retry-stable-id"),
                                       ChatMessageStatus::Queued));
        QCOMPARE(model.data(model.index(0, 0), MessageModel::StatusRole).toString(),
                 QStringLiteral("queued"));
        QVERIFY(model.data(model.index(0, 0), MessageModel::FailureReasonRole).toString().isEmpty());
        QVERIFY(!model.data(model.index(0, 0), MessageModel::DeliveredRole).toBool());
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

        QVERIFY(!model.markDelivered(QStringLiteral("bob@example.org"), QStringLiteral("unknown")));
        QVERIFY(model.markDelivered(QStringLiteral("bob@example.org"), QStringLiteral("receipt-1")));
        QVERIFY(model.data(model.index(0, 0), MessageModel::DeliveredRole).toBool());
        QVERIFY(!model.markDelivered(QStringLiteral("bob@example.org"), QStringLiteral("receipt-1")));
    }
};

QTEST_GUILESS_MAIN(MessageModelTest)
#include "tst_messagemodel.moc"
