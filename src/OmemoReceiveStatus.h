#pragma once

#include <QXmppMessage.h>
#include <QXmppTrustMessageElement.h>

namespace Asteria {

// QXmpp keeps its OMEMO payload accessor private. Use the public XEP-0380
// encryption marker and fallback body to recognise an encrypted text stanza
// whose sensitive body could not be recovered.
inline bool isUndecryptableOmemoTextMessage(const QXmppMessage &message)
{
    return message.encryptionMethodNs() == QStringLiteral("urn:xmpp:omemo:2")
        && message.body().isEmpty()
        && !message.e2eeFallbackBody().isEmpty()
        && !message.trustMessageElement().has_value();
}

} // namespace Asteria
