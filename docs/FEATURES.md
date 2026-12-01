# Feature status

This file describes application workflows present on `main`. A QXmpp class being available or registered does not by itself mean that the corresponding feature is complete.

Legend:
- **Implemented (basic)**: an application path is wired and has a minimal user workflow.
- **Library plumbing**: a QXmpp extension is registered or the library has an API, but Asteria does not yet expose or verify the full workflow.
- **Not implemented**: no usable application workflow is shipped.

| Area | Status | Notes |
|---|---|---|
| XMPP stream, SASL and TLS | QXmpp-provided | Connection uses QXmpp. Certificate validation is not intentionally disabled. |
| Account sign-in | Implemented (basic) | One account at a time; credentials are passed to QXmpp and are not persisted by this prototype. |
| Client metadata disclosure | Implemented (basic, QXmpp-managed) | XEP-0030 identity is explicitly named Asteria; XEP-0092 replies identify Asteria and the project version. The operating-system name/version is omitted by default and is disclosed only after the user enables the privacy switch. Wire-level interoperability tests remain outstanding. |
| Account registration (XEP-0077) | Not implemented | No account-creation workflow. Public registration remains controlled by each server. |
| Roster retrieval | Implemented (basic) | Initial roster and add/change/remove updates. |
| Direct text chat | Implemented (basic) | Incoming/outgoing text and MAM results are cached in per-account SQLite history. Direct messages composed offline are queued locally and flushed after reconnect, with queued/sending/sent/delivered/failed status. Crash recovery retries in-flight messages with the same Origin ID (at-least-once semantics). Failed direct messages can be manually re-queued from the conversation; the original body, OOB URL and stable ID are preserved, and the client sends immediately when connected or waits for reconnect. Manual and crash-recovery retries are at-least-once, not exactly-once; richer error categorisation and multi-resource interoperability remain incomplete. Group messages are not queued offline. |
| Presence and subscriptions | Implemented (basic) | Contact presence is tracked per resource, including each resource's availability, status text and priority; the highest-priority resource determines the aggregate indicator while all resources remain visible. Users can publish available/chat/away/extended-away/do-not-disturb status with a status message, request a contact's presence and manually accept or refuse incoming subscription requests. Multi-server interoperability, moved-account verification and richer subscription lifecycle handling remain incomplete. |
| Stable message identifiers | Implemented (basic) | Outgoing messages receive IDs and Origin IDs; IDs are used for de-duplication where available. |
| Delivery receipts (XEP-0184) | Implemented (basic) | Direct messages request receipts; received receipts update both the visible and persisted message state, including messages outside the currently selected conversation. This means delivered to a client, not read by a person. |
| Message Carbons (XEP-0280) | Implemented (basic, QXmpp-managed) | QXmpp's Carbon Manager handles capability negotiation and routes supported carbons into the client message stream. Asteria exposes the manager's enabled state in the conversation UI. Independent multi-resource/client interoperability tests remain outstanding. |
| Message Archive Management (XEP-0313) | Implemented (partial) | User-triggered asynchronous retrieval in 50-result XEP-0059 pages, with per-conversation cursors and optional inclusive UTC start/end dates. The same date boundaries are retained across RSM pages for each conversation; blank boundaries are open-ended. Results are merged chronologically, de-duplicated and cached locally. Uses QXmpp's task-based API, which attempts E2EE decryption when a suitable handler is configured; Asteria does not yet provide OMEMO key/session management. Complete archive synchronisation remains incomplete. |
| Multi-User Chat (XEP-0045) | Basic room management implemented | Join/leave, group messages, live participant nickname/JID/role/affiliation, subject and nickname changes when permitted, role-none participant removal when permitted, mediated invitation send/receive/accept/decline and password-aware invitation joining. Ban/affiliation management and room configuration UI remain incomplete. |
| Service discovery (XEP-0030) | Basic MUC discovery | Lists advertised MUC services and queries a selected service's public room items. General entity discovery, info forms and arbitrary feature inspection remain incomplete. |
| OMEMO (XEP-0384) | Not implemented | No Asteria device-key management, durable cryptographic store, trust decisions, verification UX or encryption enforcement. Do not treat chats as end-to-end encrypted. |
| OpenPGP for XMPP (XEP-0373 / XEP-0374) | Not implemented | No key management or encrypted messaging workflow. Both specifications have maturity limitations; see the XEP matrix. |
| OTR (XEP-0364 usage guidance) | Not implemented | No OTR session support. XEP-0364 is Deferred informational guidance, not a current OTR wire-protocol specification. |
| Push Notifications (XEP-0357) | Not implemented | The XEP is Deferred and currently warns against production deployment. No push service registration, background delivery or native OS notification workflow is shipped. See NOTIFICATION-STANDARDS.md. |
| Message Reactions (XEP-0444) | Not implemented | No reaction sending, aggregation or removal UI. The XEP is Experimental. |
| Displayed Markers (XEP-0333) | Implemented (basic) | Direct messages request markers. When the user opts in (off by default), the client sends one marker for the newest eligible incoming message actually visible in the active foreground conversation. Received markers advance the displayed state through the referenced outgoing message. Local marker-sent and remote displayed states are persisted separately. MUC/thread support and independent-client interoperability tests remain incomplete. |
| Last Message Correction (XEP-0308) | Not implemented | No edit/correction workflow. |
| User Location (XEP-0080) | Not implemented | No location publishing, sharing, expiry or precision controls. |
| User Mood / Activity / Tune (XEP-0107 / XEP-0108 / XEP-0118) | Not implemented | No PEP profile publishing or subscription UI for moods, activities or currently-playing music. |
| HTTP File Upload and OOB file sharing (XEP-0363 / XEP-0066) | Implemented (basic) | Select a local file, upload through the server-advertised upload service, show progress/cancellation and send the HTTPS URL as OOB data. Incoming OOB HTTPS URLs have a manual save action with a 256 MiB cap, progress/cancellation and atomic save. The server and anyone with the upload link may access the uploaded copy. No previews or thumbnail handling yet. |
| Jingle voice/video (XEP-0166 family) | Not implemented | Requires media backend, codec negotiation, permissions and platform-specific testing. |
| Local persistent history | Implemented (basic) | SQLite schema v3 stores messages per account and conversation, restores the most recent 500 messages on selection, and persists delivery plus displayed-marker state. Basic per-direct-conversation local search checks message bodies and shared links across the full local database, returning up to the newest 200 matches. Selecting a result loads up to 25 earlier and 25 later messages around the hit, in chronological order, and the UI can return to recent history. The navigation uses a stable local SQLite row ID and is covered by bounded-context, ordering and missing-row tests. The v1-to-v3 and v2-to-v3 migrations, marker-state round-tripping, search scoping/wildcard handling and queued-message restart recovery are also covered. Retention is configurable as disabled, 30, 90 or 365 days; pruning removes expired incoming and delivered outgoing messages but preserves all undelivered outgoing messages. The active account's entire locally stored history can be exported as versioned JSON Lines, written atomically and owner-only on Unix. Import/restore, scheduled backups and database encryption remain incomplete. |
| Multiple accounts | Not implemented | One active account. |
| Background operation and desktop notifications | Not implemented | No always-on desktop process, OS notification integration or reliable wake/reconnect strategy. |
| Accessibility, full RTL review and keyboard navigation | Early stage | QML includes basic layout mirroring; formal audits and platform accessibility testing remain. |
| Cross-platform CI | Incomplete | CI currently builds/tests GNU/Linux. Windows, macOS, Android and HarmonyOS NEXT need dedicated build and runtime validation. |
| Translations | Partial | British English is the source language; Simplified Chinese is a partial sample catalogue. The long-term target is at least 200 reviewed languages/locales, not 200 locale IDs. |

## Security notes

- The code does not call `setIgnoreSslErrors(true)`.
- The prototype does not persist account passwords. No account-credential or OMEMO secret-storage provider is implemented yet; see [Secret storage design](SECRET-STORAGE.md).
- XEP-0030 identifies the client as Asteria. XEP-0092 reports Asteria and the project version; the operating-system name/version is not returned unless the user explicitly enables it. This does not hide that Asteria is an XMPP client or conceal its advertised protocol features.
- TLS secures the client-to-server transport but is not end-to-end encryption.
- OMEMO is not implemented and no encrypted status is shown.
- MAM uses QXmpp's task-based retrieval API, which attempts end-to-end decryption when a suitable encryption handler is configured. Asteria does not yet implement OMEMO device/key/session management, so encrypted archive readability is not guaranteed.
- Local chat history is stored in a SQLite database under the platform application-data directory. Message bodies are not database-encrypted in this iteration; rely on operating-system account protection and full-disk encryption where appropriate. Manual JSON Lines exports are also plain text and contain message bodies and contact JIDs; on Unix Asteria requests owner-only file permissions, but users must still choose a secure destination and protect/share the export carefully. This database and export are not OMEMO secret stores and must never contain private identity keys, pre-keys, sessions or trust material.
- Delivery receipts indicate that a client acknowledged delivery. They are not read receipts.
- XEP-0333 displayed markers are a separate, heuristic indication that a client displayed messages up to a point; they do not prove that a human read or understood them. Sending them is disabled by default and requires an explicit privacy preference. This preference does not prevent the client from requesting markers for its own outgoing messages.
- HTTP uploads send a copy to the server's upload service. The upload is not end-to-end encrypted; anyone with the resulting link may be able to access it.
- File downloads are manual, HTTPS-only and size-limited. Files are saved but never automatically opened.
- Do not use this preview for sensitive conversations until OMEMO, local storage, credential handling and platform-specific security behaviour have been implemented and independently reviewed.

See [ROADMAP.md](ROADMAP.md) for implementation priorities and [XEP-MATRIX.md](XEP-MATRIX.md) for protocol status.
