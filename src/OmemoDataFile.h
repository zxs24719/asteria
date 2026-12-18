#pragma once
#include <QByteArray>
#include <QByteArrayView>
#include <QString>
#include <QXmppOmemoStorage.h>

// Account-bound authenticated-encryption file format for QXmpp OMEMO data.
// A caller must supply a 32-byte master key from a protected provider.
class OmemoDataFile final
{
public:
    static constexpr int KeySize = 32;
    explicit OmemoDataFile(QString filePath, QString accountBareJid);
    bool save(const QXmppOmemoStorage::OmemoData &data,
              QByteArrayView masterKey, QString *error = nullptr) const;
    bool load(QXmppOmemoStorage::OmemoData *data,
              QByteArrayView masterKey, QString *error = nullptr) const;
    bool remove(QString *error = nullptr) const;
    QString filePath() const { return m_filePath; }
private:
    QString m_filePath;
    QString m_accountBareJid;
};
