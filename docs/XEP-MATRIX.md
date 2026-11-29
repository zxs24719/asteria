# XEP and protocol support matrix

This is an implementation ledger for Asteria, not a claim of feature parity with Gajim or Conversations. Those applications have different release histories, platform targets and optional/plugin capabilities. Any future parity statement must name exact versions and compare their published support matrices.

## Application paths in this branch

| Standard | Feature | Asteria status |
|---|---|---|
| RFC 6120 | XMPP core stream, authentication and transport | Delegated to QXmpp; basic sign-in path exists. |
| RFC 6121 | Instant messaging and presence | Direct text messaging and roster retrieval are wired; presence controls and full state handling remain incomplete. |
| XEP-0030 | Service Discovery | QXmpp discovery manager registered; the client lists advertised MUC services and queries a selected service's public room items. General entity discovery, info forms and arbitrary feature inspection remain outstanding. |
| XEP-0045 | Multi-User Chat | Join by JID, group messages, leave, live participant list (nickname, disclosed JID, role and affiliation), subject and nickname changes, role-none kick when permitted, mediated invitations (send/receive/accept/decline) and password-aware joining. Ban/affiliation management and room configuration UI remain outstanding. |
| XEP-0184 | Message Delivery Receipts | Direct messages request a delivery receipt; the receipt manager updates sent-message delivery status. Not a read receipt. |
| XEP-0280 | Message Carbons | QXmpp Carbon manager registered; multi-resource behaviour still needs tests. |
| XEP-0313 | Message Archive Management | User-triggered archive retrieval for the selected JID. The current flow is not paginated and uses QXmpp's legacy signal API. |
| XEP-0359 | Unique and Stable Stanza IDs | Outgoing messages set an origin ID; de-duplication is scoped to the normalised sender/recipient pair and delivery receipts are matched to the peer JID. Full stanza-ID authority and forwarding semantics are not implemented. |
| XEP-0066 | Out of Band Data | Outbound links include OOB URL metadata; incoming URLs are displayed and can be manually downloaded over HTTPS, with a 256 MiB cap, progress/cancellation and atomic save. Files are not automatically opened; no preview UI. |
| XEP-0363 | HTTP File Upload | Basic upload from a local file picker through the server-advertised upload service; progress and cancellation are surfaced, and the resulting HTTPS URL is sent as a chat message. Downloads, inline file-share metadata, previews and end-to-end encrypted upload are not implemented. |

## Known library capabilities not yet exposed as complete Asteria workflows

QXmpp exposes APIs for additional features, including (depending on the exact QXmpp version) OMEMO 2 and trust management (XEP-0384 family), message reactions (XEP-0444), chat markers (XEP-0333), corrections (XEP-0308), replies (XEP-0461), blocking (XEP-0191), bookmarks (XEP-0402), PubSub (XEP-0060), Jingle (XEP-0166), SOCKS5/IBB file transfer (XEP-0065 / XEP-0047) and MIX (XEP-0369).

These are **not complete features in Asteria** merely because QXmpp has corresponding classes. Each requires actual registration, data handling, persistence where required, a user-facing workflow, error handling, security and privacy review, and interoperability tests.

## Definition of “supported”

A feature will only be marked complete after:

1. Its XEP revision and dependencies are recorded.
2. The protocol manager is enabled and exercised against a compatible server.
3. User-visible workflows, error states, permissions and accessibility are implemented.
4. Interoperability tests cover at least two independent server implementations where practical.
5. Security and privacy implications are documented, especially for encryption, local storage and file handling.
6. Automated tests cover the relevant parsing and state transitions.

## References

- [QXmpp reference documentation](https://doc.qxmpp.org/qxmpp-dev/)
- [XMPP Standards Foundation extension directory](https://xmpp.org/extensions/)
