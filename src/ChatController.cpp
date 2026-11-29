#include "ChatController.h"
#include "LanguageCatalog.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>
#include <QQmlEngine>

#if ASTERIA_WITH_QXMPP
#include <QXmppClient.h>
#include <QXmppMessage.h>
#include <QXmppRosterManager.h>
#include <QXmppCarbonManagerV2.h>
#include <QXmppMamManager.h>
#include <QXmppMucManagerV2.h>
#endif

ChatController::ChatController(QObject *parent)
    : QObject(parent), m_messages(this)
{
#if ASTERIA_WITH_QXMPP
    m_client = new QXmppClient(this);
    m_rosterManager = m_client->findExtension<QXmppRosterManager>();

    // These managers provide protocol plumbing. Asteria's current UI exposes
    // direct chat and roster operations; MAM and MUC user workflows are still
    // being implemented and are not advertised as complete features.
    m_client->addNewExtension<QXmppCarbonManagerV2>();
    m_client->addNewExtension<QXmppMamManager>();
    m_client->addNewExtension<QXmppMucManagerV2>();

    connect(m_client, &QXmppClient::connected, this, [this] {
        setConnecting(false);
        setConnected(true);
        setStatus(QStringLiteral("Connected securely; waiting for roster"));
    });
    connect(m_client, &QXmppClient::disconnected, this, [this] {
        setConnecting(false);
        setConnected(false);
        setStatus(QStringLiteral("Disconnected"));
    });
    connect(m_client, &QXmppClient::error, this, [this](QXmppClient::Error error) {
        setConnecting(false);
        setConnected(false);
        setStatus(QStringLiteral("XMPP connection error (%1)").arg(static_cast<int>(error)));
    });
    connect(m_client, &QXmppClient::messageReceived,
            this, &ChatController::handleIncomingMessage);
    if (m_rosterManager) {
        connect(m_rosterManager, &QXmppRosterManager::rosterReceived,
                this, &ChatController::refreshRoster);
        connect(m_rosterManager, &QXmppRosterManager::itemAdded,
                this, [this](const QString &) { refreshRoster(); });
        connect(m_rosterManager, &QXmppRosterManager::itemRemoved,
                this, [this](const QString &) { refreshRoster(); });
        connect(m_rosterManager, &QXmppRosterManager::itemChanged,
                this, [this](const QString &) { refreshRoster(); });
    } else {
        setStatus(QStringLiteral("QXmpp did not provide a roster manager"));
    }
#else
    setStatus(QStringLiteral("Built without QXmpp support"));
#endif

    // Deliberately keep en_GB as the initial UI language, independent of the OS locale.
}

ChatController::~ChatController()
{
    if (QCoreApplication::instance())
        QCoreApplication::removeTranslator(&m_translator);
}

void ChatController::setQmlEngine(QQmlEngine *engine)
{
    m_engine = engine;
}

QVariantList ChatController::languages() const
{
    return asteriaLanguageCatalog();
}

void ChatController::setStatus(const QString &status)
{
    if (m_status == status)
        return;
    m_status = status;
    emit statusChanged();
}

void ChatController::setConnected(bool connected)
{
    if (m_connected == connected)
        return;
    m_connected = connected;
    emit connectedChanged();
}

void ChatController::setConnecting(bool connecting)
{
    if (m_connecting == connecting)
        return;
    m_connecting = connecting;
    emit connectingChanged();
}

void ChatController::connectAccount(const QString &jid, const QString &password)
{
    const QString cleanJid = jid.trimmed();
    if (cleanJid.isEmpty() || password.isEmpty()) {
        setStatus(QStringLiteral("Enter both a JID and a password"));
        return;
    }
#if ASTERIA_WITH_QXMPP
    if (m_client->state() != QXmppClient::DisconnectedState)
        m_client->disconnectFromServer();

    m_ownJid = cleanJid.section(u'/', 0, 0);
    emit ownJidChanged();
    m_contacts.clear();
    emit contactsChanged();
    setConnecting(true);
    setConnected(false);
    setStatus(QStringLiteral("Connecting to %1…").arg(m_ownJid));
    m_client->connectToServer(cleanJid, password);
#else
    Q_UNUSED(password)
    setStatus(QStringLiteral("QXmpp was not found at build time. Install QXmpp and rebuild."));
#endif
}

void ChatController::disconnectAccount()
{
#if ASTERIA_WITH_QXMPP
    if (m_client)
        m_client->disconnectFromServer();
#endif
}

void ChatController::refreshRoster()
{
#if ASTERIA_WITH_QXMPP
    if (!m_rosterManager || !m_rosterManager->isRosterReceived())
        return;
    const QStringList fresh = m_rosterManager->getRosterBareJids();
    if (m_contacts != fresh) {
        m_contacts = fresh;
        emit contactsChanged();
    }
    if (m_selectedPeer.isEmpty() && !m_contacts.isEmpty())
        selectContact(m_contacts.constFirst());
    setStatus(QStringLiteral("Connected · %1 contacts").arg(m_contacts.size()));
#endif
}

void ChatController::selectContact(const QString &jid)
{
    const QString bareJid = jid.trimmed().section(u'/', 0, 0);
    if (bareJid.isEmpty() || m_selectedPeer == bareJid)
        return;
    m_selectedPeer = bareJid;
    m_messages.setConversation(m_selectedPeer);
    emit selectedPeerChanged();
}

void ChatController::startChat(const QString &jid)
{
    const QString bareJid = jid.trimmed().section(u'/', 0, 0);
    if (bareJid.isEmpty() || !bareJid.contains(u'@')) {
        setStatus(QStringLiteral("Enter a valid JID, for example alice@example.org"));
        return;
    }
    if (!m_contacts.contains(bareJid)) {
        m_contacts.append(bareJid);
        m_contacts.sort(Qt::CaseInsensitive);
        emit contactsChanged();
    }
    selectContact(bareJid);
}

bool ChatController::sendMessage(const QString &body)
{
    const QString text = body.trimmed();
    if (text.isEmpty() || m_selectedPeer.isEmpty())
        return false;
#if ASTERIA_WITH_QXMPP
    if (!m_client || !m_client->isConnected()) {
        setStatus(QStringLiteral("Not connected"));
        return false;
    }
    QXmppMessage message;
    message.setTo(m_selectedPeer);
    message.setBody(text);
    message.setType(QXmppMessage::Chat);
    if (!m_client->sendPacket(message)) {
        setStatus(QStringLiteral("The message could not be queued for sending"));
        return false;
    }
    m_messages.append({m_ownJid, m_selectedPeer, text, QDateTime::currentDateTimeUtc(), true});
    return true;
#else
    setStatus(QStringLiteral("XMPP support is unavailable in this build"));
    return false;
#endif
}

#if ASTERIA_WITH_QXMPP
void ChatController::handleIncomingMessage(const QXmppMessage &message)
{
    if (message.body().isEmpty())
        return;

    const QString from = message.from();
    const QString to = message.to();
    const bool outgoing = from.section(u'/', 0, 0) == m_ownJid;
    if (!outgoing && !from.isEmpty()) {
        const QString bareFrom = from.section(u'/', 0, 0);
        if (!m_contacts.contains(bareFrom)) {
            m_contacts.append(bareFrom);
            m_contacts.sort(Qt::CaseInsensitive);
            emit contactsChanged();
        }
    }
    m_messages.append({from, to, message.body(), QDateTime::currentDateTimeUtc(), outgoing});
}
#endif

void ChatController::setLanguage(const QString &localeCode)
{
    bool known = false;
    for (const auto &item : asteriaLanguageCatalog()) {
        if (item.toMap().value(QStringLiteral("code")).toString() == localeCode) {
            known = true;
            break;
        }
    }
    if (!known || m_language == localeCode)
        return;

    QCoreApplication::removeTranslator(&m_translator);
    m_language = localeCode;
    QLocale::setDefault(QLocale(localeCode));

    if (localeCode != QStringLiteral("en_GB")) {
        const QString path = QStringLiteral(":/i18n/asteria_%1.qm").arg(localeCode);
        if (m_translator.load(path))
            QCoreApplication::installTranslator(&m_translator);
        else
            setStatus(QStringLiteral("No complete translation is bundled for %1; using English UI text").arg(localeCode));
    }

    if (m_engine)
        m_engine->retranslate();
    emit languageChanged();
}
