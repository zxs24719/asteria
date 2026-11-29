#include "MessageModel.h"

#include <utility>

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
            || message.from.section(u'/', 0, 0) == m_conversation
            || message.to.section(u'/', 0, 0) == m_conversation) {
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
    case TimeRole: return message.timestamp.toLocalTime().toString(QStringLiteral("HH:mm"));
    case OutgoingRole: return message.outgoing;
    default: return {};
    }
}

QHash<int, QByteArray> MessageModel::roleNames() const
{
    return {
        {FromRole, "from"},
        {ToRole, "to"},
        {BodyRole, "body"},
        {TimeRole, "time"},
        {OutgoingRole, "outgoing"}
    };
}

void MessageModel::setConversation(const QString &bareJid)
{
    if (m_conversation == bareJid)
        return;
    beginResetModel();
    m_conversation = bareJid;
    endResetModel();
}

void MessageModel::append(ChatMessage message)
{
    const bool visible = m_conversation.isEmpty()
        || message.from.section(u'/', 0, 0) == m_conversation
        || message.to.section(u'/', 0, 0) == m_conversation;
    const int row = visible ? rowCount() : -1;
    if (visible)
        beginInsertRows({}, row, row);
    m_messages.append(std::move(message));
    if (visible)
        endInsertRows();
}

void MessageModel::clearAll()
{
    beginResetModel();
    m_messages.clear();
    endResetModel();
}
