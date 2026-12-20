#include "MessageModel.h"

#include <algorithm>
#include <iterator>
#include <utility>

namespace {
QString statusName(ChatMessageStatus status)
{
    switch (status) {
    case ChatMessageStatus::Received: return QStringLiteral("received");
    case ChatMessageStatus::Queued: return QStringLiteral("queued");
    case ChatMessageStatus::Sending: return QStringLiteral("sending");
    case ChatMessageStatus::Sent: return QStringLiteral("sent");
    case ChatMessageStatus::Delivered: return QStringLiteral("delivered");
    case ChatMessageStatus::Failed: return QStringLiteral("failed");
    }
    return QStringLiteral("failed");
}

QString messageIdentityKey(const ChatMessage &message)
{
    if (message.id.isEmpty())
        return {};

    // XMPP stanza IDs are not globally unique. Scope de-duplication to the
    // conversation and sender so MUC echoes can match optimistic local sends.
    constexpr QChar separator(0x1f);
    const QString conversation = message.conversationJid.isEmpty()
        ? message.to.section(u'/', 0, 0)
        : message.conversationJid.section(u'/', 0, 0);
    const QString bareSender = message.from.section(u'/', 0, 0);
    // Inside a MUC, the occupant nickname (resource) identifies the sender.
    // For direct chats, use the bare JID so another resource of the same
    // account does not create a second copy of an already seen stanza.
    const QString sender = !message.conversationJid.isEmpty()
            && bareSender == conversation && message.from.contains(u'/')
        ? message.from
        : bareSender;
    return conversation + separator + sender + separator + message.id;
}
} // namespace

QString messageEncryptionStateName(ChatMessageEncryptionState state)
{
    switch (state) {
    case ChatMessageEncryptionState::Unknown: return QStringLiteral("unknown");
    case ChatMessageEncryptionState::NotEncrypted: return QStringLiteral("not-encrypted");
    case ChatMessageEncryptionState::Pending: return QStringLiteral("pending");
    case ChatMessageEncryptionState::Omemo: return QStringLiteral("omemo");
    case ChatMessageEncryptionState::DecryptionFailed: return QStringLiteral("decryption-failed");
    case ChatMessageEncryptionState::EncryptionFailed: return QStringLiteral("encryption-failed");
    case ChatMessageEncryptionState::OtherEncryption: return QStringLiteral("other-encryption");
    }
    return QStringLiteral("unknown");
}

MessageModel::MessageModel(QObject *parent)
    : QAbstractListModel(parent)
{
}

QVector<int> MessageModel::visibleMessageIndices() const
{
    QVector<int> indices;
    indices.reserve(m_messages.size());
    for (qsizetype i = 0; i < m_messages.size(); ++i) {
        const auto &message = m_messages.at(i);
        if (m_conversation.isEmpty()
            || (!message.conversationJid.isEmpty()
                ? message.conversationJid.section(u'/', 0, 0) == m_conversation
                : (message.from.section(u'/', 0, 0) == m_conversation
                   || message.to.section(u'/', 0, 0) == m_conversation))) {
            indices.append(static_cast<int>(i));
        }
    }
    return indices;
}

int MessageModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : visibleMessageIndices().size();
}

QVariant MessageModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0)
        return {};

    const auto indices = visibleMessageIndices();
    if (index.row() >= indices.size())
        return {};

    const auto &message = m_messages.at(indices.at(index.row()));
    switch (role) {
    case FromRole: return message.from;
    case ToRole: return message.to;
    case BodyRole: return message.body;
    case IdRole: return message.id;
    case TimeRole: return message.timestamp.toLocalTime().toString(QStringLiteral("HH:mm"));
    case OutgoingRole: return message.outgoing;
    case DeliveredRole: return message.delivered;
    case ArchivedRole: return message.archived;
    case OutOfBandUrlRole: return message.outOfBandUrl;
    case StatusRole: return statusName(message.status);
    case DisplayedRole: return message.displayed;
    case MarkableRole: return message.markable;
    case MarkerSentRole: return message.markerSent;
    case MarkerIdRole: return message.markerId;
    case FailureReasonRole: return message.failureReason;
    case HistoryRowIdRole: return QVariant::fromValue<qlonglong>(message.historyRowId);
    case ConversationJidRole: return message.conversationJid;
    case EncryptionStateRole: return messageEncryptionStateName(message.encryptionState);
    case EditedRole: return message.edited;
    case ReplyToIdRole: return message.replyToId;
    case ReplyToJidRole: return message.replyToJid;
    case ReplyPreviewRole: return message.replyPreview;
    case CanCorrectRole: {
        if (!message.outgoing || message.id.isEmpty() || !message.outOfBandUrl.isEmpty()
            || (message.status != ChatMessageStatus::Sent
                && message.status != ChatMessageStatus::Delivered)) {
            return false;
        }
        const QString conversation = message.conversationJid.section(u'/', 0, 0);
        const int backingIndex = indices.at(index.row());
        for (qsizetype i = backingIndex + 1; i < m_messages.size(); ++i) {
            const auto &later = m_messages.at(i);
            if (later.outgoing
                && (later.status == ChatMessageStatus::Sent
                    || later.status == ChatMessageStatus::Delivered)
                && later.conversationJid.section(u'/', 0, 0) == conversation) {
                return false;
            }
        }
        return true;
    }
    default: return {};
    }
}

QHash<int, QByteArray> MessageModel::roleNames() const
{
    return {
        {FromRole, "from"},
        {ToRole, "to"},
        {BodyRole, "body"},
        {IdRole, "messageId"},
        {TimeRole, "time"},
        {OutgoingRole, "outgoing"},
        {DeliveredRole, "delivered"},
        {ArchivedRole, "archived"},
        {OutOfBandUrlRole, "outOfBandUrl"},
        {StatusRole, "messageStatus"},
        {DisplayedRole, "displayed"},
        {MarkableRole, "markable"},
        {MarkerSentRole, "markerSent"},
        {MarkerIdRole, "markerId"},
        {FailureReasonRole, "failureReason"},
        {HistoryRowIdRole, "historyRowId"},
        {ConversationJidRole, "conversationJid"},
        {EncryptionStateRole, "encryptionState"},
        {EditedRole, "edited"},
        {CanCorrectRole, "canCorrect"},
        {ReplyToIdRole, "replyToId"},
        {ReplyToJidRole, "replyToJid"},
        {ReplyPreviewRole, "replyPreview"}
    };
}


bool MessageModel::findMessage(const QString &peerJid, const QString &messageId,
                               ChatMessage *message) const
{
    const QString peer = peerJid.section(u'/', 0, 0);
    if (peer.isEmpty() || messageId.isEmpty() || !message)
        return false;
    for (const auto &candidate : m_messages) {
        if (candidate.conversationJid.section(u'/', 0, 0) != peer)
            continue;
        if (candidate.id != messageId && candidate.markerId != messageId)
            continue;
        *message = candidate;
        return true;
    }
    return false;
}

QString MessageModel::conversationForHistoryRowId(qint64 historyRowId) const
{
    if (historyRowId <= 0)
        return {};

    for (const ChatMessage &message : m_messages) {
        if (message.historyRowId == historyRowId)
            return message.conversationJid.section(u'/', 0, 0);
    }
    return {};
}

void MessageModel::setConversation(const QString &bareJid)
{
    if (m_conversation == bareJid)
        return;
    beginResetModel();
    m_conversation = bareJid;
    endResetModel();
}

bool MessageModel::append(ChatMessage message)
{
    const QString identity = messageIdentityKey(message);
    if (!identity.isEmpty() && m_knownMessageKeys.contains(identity))
        return false;

    if (!message.timestamp.isValid())
        message.timestamp = QDateTime::currentDateTimeUtc();

    if (message.delivered)
        message.status = ChatMessageStatus::Delivered;
    else if (!message.outgoing)
        message.status = ChatMessageStatus::Received;

    // MAM results can arrive after newer live messages. Keep the backing
    // collection ordered so archive entries appear in the correct position.
    const auto insertionPoint = std::upper_bound(
        m_messages.begin(), m_messages.end(), message.timestamp,
        [](const QDateTime &timestamp, const ChatMessage &existing) {
            return timestamp < existing.timestamp;
        });
    const int backingRow = static_cast<int>(
        std::distance(m_messages.begin(), insertionPoint));

    const auto belongsToConversation = [this](const ChatMessage &candidate) {
        return m_conversation.isEmpty()
            || (!candidate.conversationJid.isEmpty()
                ? candidate.conversationJid.section(u'/', 0, 0) == m_conversation
                : (candidate.from.section(u'/', 0, 0) == m_conversation
                   || candidate.to.section(u'/', 0, 0) == m_conversation));
    };
    const bool visible = belongsToConversation(message);
    int previousOutgoingRow = -1;
    if (message.outgoing) {
        const QString conversation = message.conversationJid.section(u'/', 0, 0);
        const QString sender = message.from.section(u'/', 0, 0);
        for (int i = backingRow - 1; i >= 0; --i) {
            const auto &candidate = m_messages.at(i);
            if (candidate.outgoing
                && (candidate.status == ChatMessageStatus::Sent
                    || candidate.status == ChatMessageStatus::Delivered)
                && candidate.conversationJid.section(u'/', 0, 0) == conversation
                && candidate.from.section(u'/', 0, 0) == sender) {
                previousOutgoingRow = i;
                break;
            }
        }
    }

    int visibleRow = 0;
    if (visible) {
        for (int i = 0; i < backingRow; ++i) {
            if (belongsToConversation(m_messages.at(i)))
                ++visibleRow;
        }
        beginInsertRows({}, visibleRow, visibleRow);
    }

    if (!identity.isEmpty())
        m_knownMessageKeys.insert(identity);
    m_messages.insert(insertionPoint, std::move(message));

    if (visible)
        endInsertRows();

    if (previousOutgoingRow >= 0) {
        const auto visible = visibleMessageIndices();
        const auto it = std::find(visible.cbegin(), visible.cend(), previousOutgoingRow);
        if (it != visible.cend()) {
            const int row = static_cast<int>(std::distance(visible.cbegin(), it));
            const auto modelIndex = index(row, 0);
            emit dataChanged(modelIndex, modelIndex, {CanCorrectRole});
        }
    }
    return true;
}

bool MessageModel::markDelivered(const QString &peerJid, const QString &messageId)
{
    return setMessageStatus(peerJid, messageId, ChatMessageStatus::Delivered);
}

bool MessageModel::markDisplayed(const QString &peerJid, const QString &messageId)
{
    const QString peer = peerJid.section(u'/', 0, 0);
    if (peer.isEmpty() || messageId.isEmpty())
        return false;

    qsizetype markerPosition = -1;
    for (qsizetype i = 0; i < m_messages.size(); ++i) {
        const auto &message = m_messages.at(i);
        if (message.outgoing && message.id == messageId
            && message.to.section(u'/', 0, 0) == peer) {
            markerPosition = i;
            break;
        }
    }
    if (markerPosition < 0)
        return false;

    // A displayed marker covers all messages up to and including its target.
    // Earlier/reordered markers cannot clear a newer displayed state.
    bool changed = false;
    const auto visible = visibleMessageIndices();
    for (qsizetype i = 0; i <= markerPosition; ++i) {
        auto &message = m_messages[i];
        if (!message.outgoing || message.displayed
            || message.to.section(u'/', 0, 0) != peer)
            continue;
        message.displayed = true;
        changed = true;

        const auto it = std::find(visible.cbegin(), visible.cend(), static_cast<int>(i));
        if (it != visible.cend()) {
            const int row = static_cast<int>(std::distance(visible.cbegin(), it));
            const auto modelIndex = index(row, 0);
            emit dataChanged(modelIndex, modelIndex, {DisplayedRole});
        }
    }
    return changed;
}

bool MessageModel::isIncomingMarkable(const QString &peerJid, const QString &messageId,
                                      const QString &markerId) const
{
    const QString peer = peerJid.section(u'/', 0, 0);
    if (peer.isEmpty() || messageId.isEmpty() || markerId.isEmpty())
        return false;
    for (const auto &message : m_messages) {
        if (!message.outgoing && !message.archived && message.markable
            && !message.markerSent && message.id == messageId
            && message.markerId == markerId
            && message.from.section(u'/', 0, 0) == peer
            && message.conversationJid.section(u'/', 0, 0) == peer)
            return true;
    }
    return false;
}

bool MessageModel::markIncomingMarkerSent(const QString &peerJid, const QString &messageId)
{
    const QString peer = peerJid.section(u'/', 0, 0);
    if (peer.isEmpty() || messageId.isEmpty())
        return false;

    qsizetype markerPosition = -1;
    for (qsizetype i = 0; i < m_messages.size(); ++i) {
        const auto &message = m_messages.at(i);
        if (!message.outgoing && !message.archived && message.markable
            && message.id == messageId
            && message.from.section(u'/', 0, 0) == peer
            && message.conversationJid.section(u'/', 0, 0) == peer) {
            markerPosition = i;
            break;
        }
    }
    if (markerPosition < 0)
        return false;

    QVector<int> changedRows;
    const auto visible = visibleMessageIndices();
    for (qsizetype i = 0; i <= markerPosition; ++i) {
        auto &message = m_messages[i];
        if (message.outgoing || message.archived || !message.markable
            || message.markerSent
            || message.from.section(u'/', 0, 0) != peer
            || message.conversationJid.section(u'/', 0, 0) != peer)
            continue;
        message.markerSent = true;
        const auto it = std::find(visible.cbegin(), visible.cend(), static_cast<int>(i));
        if (it != visible.cend())
            changedRows.append(static_cast<int>(std::distance(visible.cbegin(), it)));
    }

    // Set all values before notifying QML so it cannot react to a partially
    // advanced frontier by sending another marker for an older message.
    for (const int row : changedRows) {
        const auto modelIndex = index(row, 0);
        emit dataChanged(modelIndex, modelIndex, {MarkerSentRole});
    }
    return !changedRows.isEmpty();
}

bool MessageModel::setMessageStatus(const QString &peerJid, const QString &messageId,
                                    ChatMessageStatus status, const QString &failureReason)
{
    const QString barePeer = peerJid.section(u'/', 0, 0);
    if (barePeer.isEmpty() || messageId.isEmpty())
        return false;

    for (qsizetype i = 0; i < m_messages.size(); ++i) {
        auto &message = m_messages[i];
        if (message.id != messageId || !message.outgoing
            || message.to.section(u'/', 0, 0) != barePeer)
            continue;
        if (message.status == ChatMessageStatus::Delivered
            && status != ChatMessageStatus::Delivered)
            return false;
        const QString previousConversation = message.conversationJid.section(u'/', 0, 0);
        const QString previousSender = message.from.section(u'/', 0, 0);
        int priorEligibleOutgoingRow = -1;
        for (qsizetype previous = 0; previous < i; ++previous) {
            const auto &candidate = m_messages.at(previous);
            if (candidate.outgoing
                && candidate.conversationJid.section(u'/', 0, 0) == previousConversation
                && candidate.from.section(u'/', 0, 0) == previousSender
                && (candidate.status == ChatMessageStatus::Sent
                    || candidate.status == ChatMessageStatus::Delivered)) {
                priorEligibleOutgoingRow = static_cast<int>(previous);
            }
        }
        const QString nextFailureReason = status == ChatMessageStatus::Failed
            ? failureReason.left(512) : QString();
        if (message.status == status && message.failureReason == nextFailureReason)
            return false;

        message.status = status;
        message.delivered = status == ChatMessageStatus::Delivered;
        message.failureReason = nextFailureReason;
        const auto visible = visibleMessageIndices();
        const auto it = std::find(visible.cbegin(), visible.cend(), static_cast<int>(i));
        if (it != visible.cend()) {
            const int row = static_cast<int>(std::distance(visible.cbegin(), it));
            const auto modelIndex = index(row, 0);
            emit dataChanged(modelIndex, modelIndex,
                             {DeliveredRole, StatusRole, FailureReasonRole, CanCorrectRole});
        }
        if (priorEligibleOutgoingRow >= 0
            && (status == ChatMessageStatus::Sent || status == ChatMessageStatus::Delivered)) {
            const auto priorVisible = visibleMessageIndices();
            const auto priorIt = std::find(priorVisible.cbegin(), priorVisible.cend(),
                                           priorEligibleOutgoingRow);
            if (priorIt != priorVisible.cend()) {
                const int priorRow = static_cast<int>(
                    std::distance(priorVisible.cbegin(), priorIt));
                const auto priorIndex = index(priorRow, 0);
                emit dataChanged(priorIndex, priorIndex, {CanCorrectRole});
            }
        }
        return true;
    }
    return false;
}

bool MessageModel::setMessageEncryptionState(const QString &peerJid,
                                                  const QString &messageId,
                                                  ChatMessageEncryptionState state)
{
    const QString barePeer = peerJid.section(u'/', 0, 0);
    if (barePeer.isEmpty() || messageId.isEmpty())
        return false;

    for (qsizetype i = 0; i < m_messages.size(); ++i) {
        auto &message = m_messages[i];
        if (!message.outgoing || message.id != messageId
            || message.to.section(u'/', 0, 0) != barePeer
            || message.encryptionState == state) {
            continue;
        }

        message.encryptionState = state;
        const auto visible = visibleMessageIndices();
        const auto it = std::find(visible.cbegin(), visible.cend(), static_cast<int>(i));
        if (it != visible.cend()) {
            const int row = static_cast<int>(std::distance(visible.cbegin(), it));
            const auto modelIndex = index(row, 0);
            emit dataChanged(modelIndex, modelIndex, {EncryptionStateRole});
        }
        return true;
    }
    return false;
}


bool MessageModel::applyMessageCorrection(const QString &peerJid, const QString &messageId,
                                          const QString &senderBareJid, bool outgoing,
                                          const QString &body,
                                          ChatMessageEncryptionState encryptionState)
{
    const QString peer = peerJid.section(u'/', 0, 0);
    const QString sender = senderBareJid.section(u'/', 0, 0);
    if (peer.isEmpty() || sender.isEmpty() || messageId.isEmpty() || body.trimmed().isEmpty())
        return false;

    for (qsizetype i = 0; i < m_messages.size(); ++i) {
        auto &message = m_messages[i];
        if ((message.id != messageId && message.markerId != messageId)
            || message.conversationJid.section(u'/', 0, 0) != peer
            || message.from.section(u'/', 0, 0) != sender
            || message.outgoing != outgoing
            || !message.outOfBandUrl.isEmpty()) {
            continue;
        }

        // Restrict correction to the sender's latest message in this direct
        // conversation. The database applies the same check transactionally.
        for (qsizetype later = i + 1; later < m_messages.size(); ++later) {
            const auto &candidate = m_messages.at(later);
            if (candidate.conversationJid.section(u'/', 0, 0) == peer
                && candidate.from.section(u'/', 0, 0) == sender) {
                return false;
            }
        }

        message.body = body;
        message.edited = true;
        message.encryptionState = encryptionState;
        message.failureReason.clear();
        if (outgoing) {
            message.status = ChatMessageStatus::Sent;
            message.delivered = false;
        }
        const auto visible = visibleMessageIndices();
        const auto it = std::find(visible.cbegin(), visible.cend(), static_cast<int>(i));
        if (it != visible.cend()) {
            const int row = static_cast<int>(std::distance(visible.cbegin(), it));
            const auto modelIndex = index(row, 0);
            emit dataChanged(modelIndex, modelIndex,
                             {BodyRole, StatusRole, DeliveredRole, FailureReasonRole,
                              EncryptionStateRole, EditedRole, CanCorrectRole});
        }
        return true;
    }
    return false;
}

void MessageModel::clearAll()
{
    beginResetModel();
    m_messages.clear();
    m_knownMessageKeys.clear();
    endResetModel();
}
