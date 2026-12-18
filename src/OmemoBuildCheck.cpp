// Compile-time check for the optional QXmpp OMEMO integration surface.
// This deliberately does not instantiate any manager or enable encryption:
// Asteria must first provide protected, durable key and trust storage.
#include <QXmppAtmManager.h>
#include <QXmppAtmTrustStorage.h>
#include <QXmppClientExtension.h>
#include <QXmppOmemoManager.h>
#include <QXmppOmemoStorage.h>
#include <QXmppTrustStorage.h>

#include <type_traits>

static_assert(std::is_base_of_v<QXmppClientExtension, QXmppOmemoManager>,
              "QXmpp OMEMO manager must be a client extension");
static_assert(std::is_base_of_v<QXmppTrustStorage, QXmppAtmTrustStorage>,
              "QXmpp ATM trust storage must implement the trust storage interface");
