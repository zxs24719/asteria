# XEP and protocol support matrix

This is an implementation ledger for Asteria, not a claim of feature parity with Gajim, Dino, Kaidan, Psi+, Conversations, monocles or Cheogram. These clients have different release histories, platform targets and optional/plugin capabilities. Any future parity statement must name exact versions and compare their published support matrices.

## Implemented or partially implemented application paths

| Standard | Feature | Asteria status |
|---|---|---|
| RFC 6120 | XMPP core stream, authentication and transport | Delegated to QXmpp; basic sign-in path exists. |
| RFC 6121 | Instant messaging and presence | Direct text messaging, roster retrieval, per-resource contact presence and priorities, own availability publication, outgoing subscription requests and manual approval/refusal of incoming requests are wired. Interoperability and moved-account verification remain incomplete. |
| XEP-0030 | Service Discovery | Lists advertised MUC services and queries public room items from a selected service. General entity discovery and info-form UI are not complete. |
| XEP-0045 | Multi-User Chat | Join/leave, group messages, participant list (nickname and disclosed JID, role, affiliation), subject/nickname changes, permission-aware role-none kick, mediated invitation send/receive/accept/decline and password-aware joining. Ban/affiliation management and room configuration remain incomplete. |
| XEP-0066 | Out of Band Data | Outbound URLs carry OOB metadata. Incoming HTTPS URLs can be saved manually with a 256 MiB cap, progress/cancellation and atomic save. No previews; downloaded files are never opened automatically. |
| XEP-0184 | Message Delivery Receipts | Direct messages request a receipt; received receipts update visible and persisted message delivery state, including messages not currently in the open conversation. This is not a read receipt. |
| XEP-0280 | Message Carbons | QXmpp's Carbon Manager handles capability negotiation and routes supported carbon messages into the client message stream; Asteria exposes the manager's enabled state. Independent multi-resource/client interoperability tests remain outstanding. |
| XEP-0308 | Last Message Correction | Basic direct-chat support: users can correct the latest successfully sent one-to-one plain-text message. Outgoing corrections use QXmpp `sendSensitive()` and retain the original wire stanza ID as the target; incoming corrections must match the original sender and pass a transactional latest-message/ownership check. MUC and OOB/file-message corrections are not supported. SQLite schema v6 and JSON Lines preserve the edited state. The complete QXmpp 1.17.2 build and CTest suite passed in workflow #50581239543; independent-client interoperability remains pending. |
| XEP-0313 | Message Archive Management | User-triggered pagination plus automatic initial retrieval when opening a direct conversation: a recent first page is requested once per peer per connection session, after OMEMO readiness when enabled. Uses 50-result XEP-0059 RSM pages, per-conversation cursors and optional inclusive UTC date filters. Results merge chronologically and are cached locally. Complete background synchronisation and independent-server interoperability remain outstanding. |
| XEP-0333 | Displayed Markers | Basic direct-message support: outgoing messages request markers; with the privacy preference enabled (off by default), the client sends one marker for the newest incoming markable message visible in the active conversation. Markers address the sender's bare JID and advance outgoing displayed state through the referenced message. MUC/thread support and independent-client interoperability tests remain outstanding. |
| XEP-0359 | Unique and Stable Stanza IDs | Outgoing messages set an Origin ID; de-duplication is scoped to the normalised sender/recipient pair. Full stanza-ID authority and forwarding semantics are not implemented. |
| XEP-0363 | HTTP File Upload | Basic server-mediated upload with progress/cancellation and an OOB share URL. The upload is not end-to-end encrypted; the server and anyone with the link may access the uploaded copy. |

## Planned or not yet implemented protocols

The maturity shown below is the status of the XEP document, not the status of Asteria's implementation.

| XEP | Feature | Current XEP status | Asteria status / roadmap note |
|---|---|---|---|
| XEP-0059 | Result Set Management | Stable | Implemented for MAM archive paging with a 50-result page size and per-conversation `before` cursors. Other result sets are not yet paginated. |
| XEP-0077 | In-Band Registration | Final | Account creation is a Priority 3 item. Server policy may disable public registration. |
| XEP-0080 | User Location | Stable | Not implemented. Requires explicit consent, precision controls and sharing expiry. |
| XEP-0107 | User Mood | Stable | Not implemented. PEP publishing/subscription UI is a later capability. |
| XEP-0108 | User Activity | Stable | Not implemented. PEP publishing/subscription UI is a later capability. |
| XEP-0118 | User Tune | Stable | Not implemented. Currently-playing music is a later capability. |
| XEP-0163 | Personal Eventing Protocol | Stable | No general PEP publishing/subscription interface yet; required by several social/presence features. |
| XEP-0166 | Jingle | Stable | No voice/video workflow. Needs a free-software media backend and platform-specific tests. |
| XEP-0191 | Blocking Command | Stable | Not implemented. |

| XEP-0357 | Push Notifications | Deferred | Not implemented. Version 0.4.1 (2020-02-11) warns against production deployment. Track as exploratory interoperability work, not a mature production foundation. |
| XEP-0364 | Current Off-the-Record Messaging Usage | Deferred (Informational) | No OTR implementation. This document is usage guidance and explicitly notes OTR's limitations; it does not define a current OTR wire protocol. |
| XEP-0369 | Mediated Information eXchange (MIX) | Experimental | Not implemented. |
| XEP-0373 | OpenPGP for XMPP | Experimental | Not implemented. Optional future encryption interoperability after OMEMO. |
| XEP-0374 | OpenPGP for XMPP Instant Messaging | Deferred | Not implemented. The documented IM profile does not provide forward secrecy. |
| XEP-0384 | OMEMO Encryption | Experimental | GNU/Linux runtime uses QXmpp 1.17.2 PubSub, ATM and OMEMO managers with encrypted account-bound record/trust storage. Existing identities load before connection; new devices are set up after authentication. Direct one-to-one messages pass per-recipient device-list/session readiness checks before sendSensitive(); failures never trigger plaintext fallback. The device inspector supports manual authenticate/distrust and displays the exact 32-byte Curve25519 public IdentityKey in eight groups of eight lowercase hex characters. Incoming decryption failures are detected through the public EME fallback API. Per-message encryption state is persisted in SQLite schema v7 and JSON Lines and shown separately from delivery status. XEP-0461 reply metadata is also retained in schema v7; the migration and persistence changes passed the full build/CTest workflow #50590817502. MUC E2EE, QR/Trust Message URI verification, independent-client interoperability and security review remain incomplete. Profile revision 0.9.1 (2026-04-06) remains Experimental. |
| XEP-0402 | PEP Native Bookmarks | Stable | Not implemented. |
| XEP-0444 | Message Reactions | Experimental | Not implemented. |
| XEP-0461 | Message Replies | Experimental | Basic one-to-one replies: QXmpp's reply element references the original stable message ID and author JID; outgoing reply stanzas use the existing OMEMO `sendSensitive()` path. Offline queued messages, manual retries, restart recovery, SQLite schema v7 and JSON Lines preserve reply metadata and a local preview. Message-list, search and context-window queries retain reply metadata. Incoming live/MAM replies render a preview when the referenced message is in local history. MUC replies and thread creation are not supported; QXmpp 1.17.2 build, Asteria build and the complete CTest suite passed in workflow #50590817502. Independent-client interoperability remains pending. |

## Push-notification boundary

XEP-0357 is the relevant generic XMPP push-notification specification, but it is Deferred. The XEP does not standardise a binding to a particular mobile push provider or operating-system SDK. No XEP specifically defining UnifiedPush or Huawei HarmonyOS Push Kit integration was identified in the XMPP Standards Foundation registry during the 2026-11-29 review.

See [NOTIFICATION-STANDARDS.md](NOTIFICATION-STANDARDS.md). These platform-specific integrations are not listed as XEP roadmap milestones.

## Support policy

A feature is not considered supported merely because QXmpp provides a class for it. Before marking a feature complete:

1. Record the exact XEP revision, status and dependencies.
2. Enable the protocol manager and verify capability discovery/negotiation.
3. Implement the complete user workflow, including permissions, errors, cancellation and accessibility.
4. Cover parsing and state transitions with automated tests.
5. Test interoperability with at least two independent server/client implementations where practical.
6. Review security and privacy implications, especially for encryption, local storage, location and notifications.
7. Build and test on all relevant target platforms.
8. Update README, feature status and this matrix to describe only behaviour that is actually shipped.

## References

- [XMPP Standards Foundation extension registry](https://xmpp.org/extensions/)
- [QXmpp reference documentation](https://doc.qxmpp.org/qxmpp-dev/)
- [Asteria roadmap](ROADMAP.md)
