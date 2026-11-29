# XEP implementation roadmap

This is deliberately a scope ledger, not a claim that every XEP listed is implemented. Gajim and Conversations have different platform targets, plugin sets, release histories and XEP support matrices. “Everything they support” is not a single static protocol profile; it needs a release-by-release comparison and conformance tests.

## Registered in this prototype

| XEP | Title | Project status |
|---|---|---|
| XEP-0280 | Message Carbons | QXmpp `QXmppCarbonManagerV2` registered. |
| XEP-0313 | Message Archive Management | QXmpp `QXmppMamManager` registered; no archive UI yet. |
| XEP-0045 | Multi-User Chat | QXmpp `QXmppMucManagerV2` registered; no room UI yet. |

## Basic application paths

| Standard / feature | Project status |
|---|---|
| RFC 6120 / RFC 6121 core stream and client behaviour | Delegated to QXmpp; basic account path wired. |
| XEP-0030 Service Discovery | QXmpp default extension; no dedicated discovery UI. |
| XEP-0198 Stream Management | QXmpp supports stream management; resume/session UX not exposed. |
| Roster management | QXmpp roster manager; list display and updates wired. |
| Presence | QXmpp client presence support; dedicated presence controls not yet added. |

## QXmpp capabilities to evaluate for later milestones

QXmpp's 1.15.1 documentation lists manager APIs for message receipts (XEP-0184), attention (XEP-0224), roster/vCards, user location (XEP-0080), user tune (XEP-0118), software version (XEP-0092), entity time (XEP-0202), MUC (XEP-0045), MIX (XEP-0369), HTTP upload (XEP-0363), file sharing (XEP-0447), IBB/SOCKS5 transfers (XEP-0047/XEP-0065), OMEMO 2 (XEP-0384), trust management, Jingle (XEP-0166), bookmarks (XEP-0402), PubSub (XEP-0060), blocking (XEP-0191), external service discovery (XEP-0215), registration (XEP-0077) and account migration helpers. Each still needs integration, UI, persistence, security review and interoperability tests before Asteria can claim support.

## Definition of “supported” for future releases

A feature will only be marked complete after:

1. Its XEP revision and required dependencies are recorded.
2. The protocol manager is actually enabled and exercised against a compatible server.
3. User-visible workflows, error states, permissions and accessibility are implemented.
4. Interoperability tests cover at least two independent server implementations where practical.
5. Security and privacy implications are documented, particularly for encryption, file handling and archived content.

See the upstream reference documentation at <https://doc.qxmpp.org/qxmpp-dev/> and the XMPP Standards Foundation directory at <https://xmpp.org/extensions/>.
