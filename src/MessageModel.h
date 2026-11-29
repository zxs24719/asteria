#pragma once

#include <QAbstractListModel>
#include <QDateTime>
#include <QVector>

struct ChatMessage final {
    QString from;
    QString to;
    QString body;
    QDateTime timestamp;
    bool outgoing = false;
};

class MessageModel final : public QAbstractListModel
{
    Q_OBJECT
public:
    enum Roles {
        FromRole = Qt::UserRole + 1,
        ToRole,
        BodyRole,
        TimeRole,
        OutgoingRole
    };
    Q_ENUM(Roles)

    explicit MessageModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void setConversation(const QString &bareJid);
    void append(ChatMessage message);
    void clearAll();

private:
    QVector<int> visibleMessageIndices() const;

    QVector<ChatMessage> m_messages;
    QString m_conversation;
};
