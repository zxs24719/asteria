#include "ChatController.h"
#include "LanguageCatalog.h"

#include <QCoreApplication>
#include <QDateTime>
#include <QLocale>
#include <QQmlEngine>
#include <QUuid>

#if ASTERIA_WITH_QXMPP
#include <QXmppCarbonManagerV2.h>
#include <QXmppClient.h>
#include <QXmppDiscoveryManager.h>
#include <QXmppError.h>
#include <QXmppMamManager.h>
#include <QXmppMessage.h>
#include <QXmppMessageReceiptManager.h>
#include <QXmppMucManagerV2.h>
#include <QXmppMucRoomV2.h>
#include <QXmppRosterManager.h>
#endif

#include <variant>

ChatController::ChatController(QObject *parent)
    : QObject(parent), m_messages(this)
{
#if ASTERIA_WITH_QXMPP
    m_client = new QXmppClient(this);
    m_rosterManager = m_client->findExtension<QXmppRosterManager>();

    // MUC v2 relies on service discovery, so register discovery first.
    m_client->addNewExtension<QXmppDiscoveryManager>();
    m_client->addNewExtension<QXmppCarbonManagerV2>();
    m_mamManager = m_client->addNewExtension<QXmppMamManager>();
    m_receiptManager = m_client->addNewExtension<QXmppMessageReceiptManager>();
    m_mucManager = m_client->addNewExtension<QXmppMucManagerV2>();

    connect(m_client, &QXmppClient::connected, this, [this] {
        setConnecting(false);
        setConnected(true);
        setStatus(QStringLiteral("Connected securely; waiting for roster"));
    });
    connect(m_client, &QXmppClient::disconnected, this, [this] {
        setConnecting(false);
        setConnected(false);
        setHistoryLoading(false);
        m_joinedRooms.clear();
        m_roomNicknames.clear();
        setSelectedIsRoom(false);
        setStatus(QStringLiteral("Disconnected"));
    });
    connect(m_client, &QXmppClient::error, this, [this](QXmppClient::Error error) {
        setConnecting(false);
        setConnected(false);
        setHistoryLoading(false);
        setStatus(QStringLiteral("XMPP connection error (%1)").arg(static_cast<int>(error)));
    });
    connect(m_client, &QXmppClient::messageReceived,
            this, &ChatController::handleIncomingMessage);

    if (m_receiptManager) {
        connect(m_receiptManager, &QXmppMessageReceiptManager::messageDelivered,
                this, [this](const QString &, const QString &id) {
                    if (m_messages.markDelivered(id))
                        setStatus(QStringLiteral("Message delivered"));
                });
    }

    if (m_mamManager) {
        connect(m_mamManager, &QXmppMamManager::archivedMessageReceived,
                this, [this](const QString &queryId, const QXmppMessage &message) {
                    if (queryId == m_historyQueryId)
                        appendArchivedMessage(message, m_selectedPeer);
                });
        connect(m_mamManager, &QXmppMamManager::resultsRecieved, this,
                [this](const QString &queryId, const auto &, bool complete) {
                    if (queryId == m_historyQueryId && complete) {
                        setHistoryLoading(false);
                        setStatus(QStringLiteral("Archive history loaded"));
                    }
                });
    }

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
    // en_GB is deliberately the initial language, independent of the OS locale.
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

void ChatController::setHistoryLoading(bool loading)
{
    if (m_historyLoading == loading)
        return;
    m_historyLoading = loading;
    emit historyLoadingChanged();
}

void ChatController::setSelectedIsRoom(bool isRoom)
{
    if (m_selectedIsRoom == isRoom)
        return;
    m_selectedIsRoom = isRoom;
    emit selectedIsRoomChanged();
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
    m_joinedRooms.clear();
    m_roomNicknames.clear();
    m_messages.clearAll();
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

    QStringList merged = m_rosterManager->getRosterBareJids();
    for (const QString &room : m_joinedRooms) {
        if (!merged.contains(room))
            merged.append(room);
    }
    merged.sort(Qt::CaseInsensitive);

    if (m_contacts != merged) {
        m_contacts = merged;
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
    if (bareJid.isEmpty())
        return;

    if (m_selectedPeer != bareJid) {
        m_selectedPeer = bareJid;
        m_messages.setConversation(m_selectedPeer);
        m_historyQueryId.clear();
        emit selectedPeerChanged();
    }
    setSelectedIsRoom(m_joinedRooms.contains(bareJid));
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

void ChatController::joinRoom(const QString &roomJid, const QString &nickname)
{
    const QString cleanRoom = roomJid.trimmed().section(u'/', 0, 0);
    const QString cleanNickname = nickname.trimmed();
    if (!cleanRoom.contains(u'@') || cleanNickname.isEmpty()) {
        setStatus(QStringLiteral("Enter a room JID and a nickname"));
        return;
    }
#if ASTERIA_WITH_QXMPP
    if (!m_client || !m_client->isConnected() || !m_mucManager) {
        setStatus(QStringLiteral("Connect an XMPP account before joining a room"));
        return;
    }

    setStatus(QStringLiteral("Joining %1…").arg(cleanRoom));
    m_mucManager->joinRoom(cleanRoom, cleanNickname).then(
        this, [this, cleanRoom, cleanNickname](auto result) {
            if (const auto *room = std::get_if<QXmppMucRoomV2>(&result)) {
                Q_UNUSED(room)
            } else if (const auto *error = std::get_if<QXmppError>(&result)) {
                setStatus(QStringLiteral("Could not join room: %1").arg(error->description));
                return;
            } else {
                setStatus(QStringLiteral("Could not join room: unexpected response"));
                return;
            }

            m_joinedRooms.insert(cleanRoom);
            m_roomNicknames.insert(cleanRoom, cleanNickname);
            if (!m_contacts.contains(cleanRoom)) {
                m_contacts.append(cleanRoom);
                m_contacts.sort(Qt::CaseInsensitive);
                emit contactsChanged();
            }
            selectContact(cleanRoom);
            setStatus(QStringLiteral("Joined group chat %1").arg(cleanRoom));
            fetchArchivedHistory();
        });
#else
    Q_UNUSED(cleanNickname)
    setStatus(QStringLiteral("QXmpp support is unavailable in this build"));
#endif
}

void ChatController::fetchArchivedHistory()
{
#if ASTERIA_WITH_QXMPP
    if (!m_connected || !m_mamManager || m_selectedPeer.isEmpty()) {
        setStatus(QStringLiteral("Select a conversation while connected to load archive history"));
        return;
    }
    setHistoryLoading(true);
    m_historyQueryId = m_mamManager->retrieveArchivedMessages(
        QString(), QString(), m_selectedPeer);
    if (m_historyQueryId.isEmpty()) {
        setHistoryLoading(false);
        setStatus(QStringLiteral("The server did not start an archive query"));
        return;
    }
    setStatus(QStringLiteral("Loading archive history…"));
#else
    setStatus(QStringLiteral("Archive support is unavailable in this build"));
#endif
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

    const QString id = QUuid::createUuid().toString(QUuid::WithoutBraces);
    QXmppMessage message;
    message.setTo(m_selectedPeer);
    message.setBody(text);
    message.setId(id);
    message.setOriginId(id);
    message.setType(m_selectedIsRoom ? QXmppMessage::GroupChat : QXmppMessage::Chat);
    if (!m_selectedIsRoom)
        message.setReceiptRequested(true);

    if (m_selectedIsRoom) {
        const auto room = m_mucManager ? m_mucManager->room(m_selectedPeer) : QXmppMucRoomV2{};
        if (!room.isValid()) {
            setStatus(QStringLiteral("The group chat is no longer joined"));
            return false;
        }
        room.sendMessage(std::move(message)).then(this, [this](auto result) {
            if (const auto *error = std::get_if<QXmppError>(&result))
                setStatus(QStringLiteral("Could not send group message: %1").arg(error->description));
        });
    } else if (!m_client->sendPacket(message)) {
        setStatus(QStringLiteral("The message could not be queued for sending"));
        return false;
    }

    m_messages.append({m_ownJid, m_selectedPeer, text, id,
                       QDateTime::currentDateTimeUtc(), true, false, false});
    setStatus(m_selectedIsRoom ? QStringLiteral("Message sent to room")
                               : QStringLiteral("Message sent; awaiting delivery receipt"));
    return true;
#else
    setStatus(QStringLiteral("XMPP support is unavailable in this build"));
    return false;
#endif
}

#if ASTERIA_WITH_QXMPP
void ChatController::appendArchivedMessage(const QXmppMessage &message, const QString &peer)
{
    if (message.body().isEmpty())
        return;

    const QString stableId = !message.originId().isEmpty()
        ? message.originId()
        : (!message.id().isEmpty() ? message.id() : message.stanzaId());
    const QDateTime timestamp = message.stamp().isValid()
        ? message.stamp() : QDateTime::currentDateTimeUtc();
    m_messages.append({message.from(), message.to(), message.body(), stableId,
                       timestamp, message.from().section(u'/', 0, 0) == m_ownJid,
                       false, true});
    Q_UNUSED(peer)
}

void ChatController::handleIncomingMessage(const QXmppMessage &message)
{
    // Receipt stanzas have no body; the receipt manager consumes them separately.
    if (!message.receiptId().isEmpty() || message.body().isEmpty())
        return;

    const QString from = message.from();
    const QString bareFrom = from.section(u'/', 0, 0);
    const bool isRoomMessage = message.type() == QXmppMessage::GroupChat;
    const QString nick = from.section(u'/', 1, 1);
    const bool outgoing = isRoomMessage
        ? (!nick.isEmpty() && m_roomNicknames.value(bareFrom) == nick)
        : (bareFrom == m_ownJid);

    if (!bareFrom.isEmpty() && !m_contacts.contains(bareFrom)) {
        m_contacts.append(bareFrom);
        m_contacts.sort(Qt::CaseInsensitive);
        emit contactsChanged();
    }

    const QString stableId = !message.originId().isEmpty()
        ? message.originId()
        : (!message.id().isEmpty() ? message.id() : message.stanzaId());
    const QDateTime timestamp = message.stamp().isValid()
        ? message.stamp() : QDateTime::currentDateTimeUtc();
    m_messages.append({from, message.to(), message.body(), stableId,
                       timestamp, outgoing, false, false});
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
