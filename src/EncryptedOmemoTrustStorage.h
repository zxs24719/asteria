#pragma once

#include <QByteArray>
#include <QHash>
#include <QList>
#include <QMutex>
#include <QString>
#include <QXmppAtmTrustStorage.h>
#include <QXmppTrustMessageKeyOwner.h>

#include <functional>

class EncryptedOmemoTrustStorage final : public QXmppAtmTrustStorage
{
public:
    using ErrorHandler = std::function<void(const QString &)>;

    EncryptedOmemoTrustStorage(QString filePath, QString accountBareJid,
                               QByteArray masterKey, ErrorHandler errorHandler = {});
    ~EncryptedOmemoTrustStorage() override;

    EncryptedOmemoTrustStorage(const EncryptedOmemoTrustStorage &) = delete;
    EncryptedOmemoTrustStorage &operator=(const EncryptedOmemoTrustStorage &) = delete;

    bool open(QString *error = nullptr);
    bool isOpen() const;
    QString lastError() const;

    QXmppTask<void> addKeys(const QString &encryption, const QString &keyOwnerJid,
                            const QList<QByteArray> &keyIds,
                            QXmpp::TrustLevel trustLevel =
                                QXmpp::TrustLevel::AutomaticallyDistrusted) override;
    QXmppTask<bool> hasKey(const QString &encryption, const QString &keyOwnerJid,
                           QXmpp::TrustLevels trustLevels) override;
    QXmppTask<QHash<QXmpp::TrustLevel, QMultiHash<QString, QByteArray>>>
    keys(const QString &encryption, QXmpp::TrustLevels trustLevels = {}) override;
    QXmppTask<QHash<QString, QHash<QByteArray, QXmpp::TrustLevel>>>
    keys(const QString &encryption, const QList<QString> &keyOwnerJids,
         QXmpp::TrustLevels trustLevels = {}) override;
    QXmppTask<QByteArray> ownKey(const QString &encryption) override;
    QXmppTask<void> removeKeys(const QString &encryption) override;
    QXmppTask<void> removeKeys(const QString &encryption,
                               const QList<QByteArray> &keyIds) override;
    QXmppTask<void> removeKeys(const QString &encryption,
                               const QString &keyOwnerJid) override;
    QXmppTask<void> resetAll(const QString &encryption) override;
    QXmppTask<void> resetOwnKey(const QString &encryption) override;
    QXmppTask<void> resetSecurityPolicy(const QString &encryption) override;
    QXmppTask<QXmpp::TrustSecurityPolicy> securityPolicy(const QString &encryption) override;
    QXmppTask<void> setOwnKey(const QString &encryption, const QByteArray &keyId) override;
    QXmppTask<void> setSecurityPolicy(
        const QString &encryption, QXmpp::TrustSecurityPolicy securityPolicy) override;
    QXmppTask<QHash<QString, QMultiHash<QString, QByteArray>>> setTrustLevel(
        const QString &encryption, const QMultiHash<QString, QByteArray> &keyIds,
        QXmpp::TrustLevel trustLevel) override;
    QXmppTask<QHash<QString, QMultiHash<QString, QByteArray>>> setTrustLevel(
        const QString &encryption, const QList<QString> &keyOwnerJids,
        QXmpp::TrustLevel oldTrustLevel, QXmpp::TrustLevel newTrustLevel) override;
    QXmppTask<QXmpp::TrustLevel> trustLevel(
        const QString &encryption, const QString &keyOwnerJid,
        const QByteArray &keyId) override;

    QXmppTask<void> addKeysForPostponedTrustDecisions(
        const QString &encryption, const QByteArray &senderKeyId,
        const QList<QXmppTrustMessageKeyOwner> &keyOwners) override;
    QXmppTask<QHash<bool, QMultiHash<QString, QByteArray>>> keysForPostponedTrustDecisions(
        const QString &encryption, const QList<QByteArray> &senderKeyIds = {}) override;
    QXmppTask<void> removeKeysForPostponedTrustDecisions(
        const QString &encryption) override;
    QXmppTask<void> removeKeysForPostponedTrustDecisions(
        const QString &encryption, const QList<QByteArray> &senderKeyIds) override;
    QXmppTask<void> removeKeysForPostponedTrustDecisions(
        const QString &encryption, const QList<QByteArray> &keyIdsForAuthentication,
        const QList<QByteArray> &keyIdsForDistrusting) override;

private:
    struct PendingOwner {
        QList<QByteArray> trustedKeys;
        QList<QByteArray> distrustedKeys;
    };
    struct Data {
        QHash<QString, QHash<QString, QHash<QByteArray, QXmpp::TrustLevel>>> keys;
        QHash<QString, QByteArray> ownKeys;
        QHash<QString, QXmpp::TrustSecurityPolicy> policies;
        QHash<QString, QHash<QByteArray, QHash<QString, PendingOwner>>> postponed;
    };

    bool save(const Data &data, QString *error) const;
    bool load(Data *data, QString *error) const;
    void reportError(const QString &message);
    QXmppTask<void> mutate(const std::function<void(Data &)> &mutation);

    mutable QMutex m_mutex;
    QString m_filePath;
    QString m_accountBareJid;
    QByteArray m_masterKey;
    Data m_data;
    ErrorHandler m_errorHandler;
    QString m_lastError;
    bool m_open = false;
};
