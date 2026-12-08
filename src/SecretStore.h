#pragma once

#include <QByteArray>
#include <QByteArrayView>
#include <QString>
#include <QMap>
#include <QList>

// Produces a stable, account-scoped identifier without embedding the bare JID.
QString secretIdentifierForAccount(const QString &bareJid, const QString &purpose);

class SecretStore
{
public:
    virtual ~SecretStore() = default;

    virtual bool setSecret(const QString &identifier,
                           QByteArrayView secret,
                           QByteArrayView unlockCredential,
                           QString *error = nullptr) = 0;
    virtual bool secret(const QString &identifier,
                        QByteArrayView unlockCredential,
                        QByteArray *value,
                        QString *error = nullptr) const = 0;
    virtual bool removeSecret(const QString &identifier,
                              QByteArrayView unlockCredential,
                              QString *error = nullptr) = 0;
};

#if defined(Q_OS_LINUX) && !defined(Q_OS_ANDROID)
struct SecretServiceCollectionInfo
{
    QString objectPath;
    QString label;
    bool locked = true;
};

class SecretServiceStore final : public SecretStore
{
public:
    // An empty path selects the Secret Service default collection. A non-empty
    // path restricts all credential operations to that exact collection.
    explicit SecretServiceStore(QString collectionObjectPath = {});

    // This performs synchronous D-Bus I/O. Call it from a worker thread,
    // never directly from the Qt Quick UI thread.
    static QList<SecretServiceCollectionInfo> availableCollections(QString *error = nullptr);
    bool setSecret(const QString &identifier,
                   QByteArrayView secret,
                   QByteArrayView unlockCredential,
                   QString *error = nullptr) override;
    bool secret(const QString &identifier,
                QByteArrayView unlockCredential,
                QByteArray *value,
                QString *error = nullptr) const override;
    bool removeSecret(const QString &identifier,
                      QByteArrayView unlockCredential,
                      QString *error = nullptr) override;

private:
    QString m_collectionObjectPath;
};
#endif

class FileSecretStore final : public SecretStore
{
public:
    enum class ProtectionMode {
        Plaintext,
        Passphrase
    };

    explicit FileSecretStore(QString filePath);

    // Creation is deliberately explicit. There is no implicit plaintext fallback.
    bool create(ProtectionMode mode,
                QByteArrayView passphrase = {},
                QString *error = nullptr) const;

    bool protectionMode(ProtectionMode *mode, QString *error = nullptr) const;

    // Re-encrypts every entry using a new salt/nonce and the replacement passphrase.
    // The original vault remains intact if validation or the atomic write fails.
    bool changePassphrase(QByteArrayView currentPassphrase,
                          QByteArrayView newPassphrase,
                          QString *error = nullptr);

    bool setSecret(const QString &identifier,
                   QByteArrayView secret,
                   QByteArrayView unlockCredential,
                   QString *error = nullptr) override;
    bool secret(const QString &identifier,
                QByteArrayView unlockCredential,
                QByteArray *value,
                QString *error = nullptr) const override;
    bool removeSecret(const QString &identifier,
                      QByteArrayView unlockCredential,
                      QString *error = nullptr) override;

    QString filePath() const { return m_filePath; }

private:
    bool readEntries(ProtectionMode *mode,
                     QByteArrayView unlockCredential,
                     QByteArray *payload,
                     QString *error) const;
    bool writeEntries(ProtectionMode mode,
                      const QMap<QString, QByteArray> &entries,
                      QByteArrayView unlockCredential,
                      QString *error) const;

    QString m_filePath;
};
