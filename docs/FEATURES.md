# Feature status

This file describes the Asteria application workflows in this branch. A QXmpp class being available or registered does not by itself mean that the corresponding feature is complete.

Legend:
- **Implemented (basic)**: an application path is wired and has a minimal user workflow.
- **Library plumbing**: a QXmpp extension is registered or the library has an API, but Asteria does not yet expose or verify the full workflow.
- **Not implemented**: no usable application workflow is shipped.

| Area | Status | Notes |
|---|---|---|
| XMPP stream, SASL and TLS | QXmpp-provided | Connection uses QXmpp. Certificate validation is not intentionally disabled. |
| Account sign-in | Implemented (basic) | One account at a time; credentials are passed to QXmpp and are not written to settings by this prototype. |
| Roster retrieval | Implemented (basic) | Initial roster and add/change/remove updates. |
| Direct text chat | Implemented (basic) | Send/receive. Chat history remains in memory except when fetched from server MAM. |
| Stable message identifiers | Implemented (basic) | Outgoing messages receive IDs and Origin IDs; IDs are used for de-duplication where available. |
| Delivery receipts (XEP-0184) | Implemented (basic) | Direct messages request receipts; received receipts update the local delivery indicator. This means delivered to a client, not read by a person. |
| Message Carbons (XEP-0280) | Library plumbing | QXmpp Carbon manager is registered. Multi-resource behaviour still needs interoperability tests. |
| Message Archive Management (XEP-0313) | Implemented (basic) | User-triggered archive query for the selected JID; no pagination controls, date filters or persistent local cache yet. QXmpp's legacy signal API is used and does not decrypt E2EE messages. |
| Multi-User Chat (XEP-0045) | Basic room management implemented | Join by room JID and nickname, send group-chat text, display incoming room messages, leave, view live participant nickname/JID/role/affiliation, change the room subject (if permitted), change own nickname and remove participants by changing their role to none (if permitted). Public MUC service discovery and room listing, mediated invitations (send/receive/accept/decline), ban/affiliation management, room configuration UI and full moderation remain outstanding. |
| Service discovery (XEP-0030) | Basic MUC service and room discovery | The client lists advertised MUC services and queries a selected service's public room items. General entity discovery, info forms and arbitrary feature inspection remain outstanding. |
| OMEMO (XEP-0384) | Not implemented | No Asteria device key management, durable cryptographic store, trust decisions, verification UX or encryption enforcement. Do not treat chats as end-to-end encrypted. |
| HTTP File Upload (XEP-0363) | Implemented (basic upload) | Select a local file, upload it through the server-advertised HTTP upload service, show progress/cancellation and send the resulting HTTPS URL to the conversation as XEP-0066 out-of-band data. Incoming OOB URLs are shown in the message body and have a manual download action. Downloads require HTTPS, are limited to 256 MiB, show progress/cancellation and are saved atomically to a user-selected path without opening. The user must confirm before upload; the server and anyone with the share link may access the uploaded file. No previews or thumbnail handling yet. |
| Jingle voice/video | Not implemented | Requires media backend, codec negotiation, permissions and platform-specific testing. |
| Local persistent history | Not implemented | Message model is memory-only. MAM can be queried on demand when the server supports it. |
| Multiple accounts | Not implemented | One active account. |
| Push notifications / background mobile sessions | Not implemented | Requires platform-specific integration and testing. |
| Accessibility, full RTL review and keyboard navigation | Early stage | QML includes basic layout mirroring; formal audits and platform accessibility testing remain. |
| Translations | Partial | British English is the source language; Simplified Chinese is a partial sample catalogue. Other locale IDs fall back to English until reviewed translations are contributed. |

## Security notes

- The code does not call setIgnoreSslErrors(true).
- The prototype does not persist account passwords.
- TLS secures the client-to-server transport but is not end-to-end encryption.
- OMEMO is not implemented and no encrypted status is shown.
- The MAM retrieveArchivedMessages() API used here does not decrypt end-to-end encrypted messages. Do not treat its results as OMEMO-aware.
- Delivery receipts indicate that a client acknowledged delivery. They are not read receipts.
- HTTP uploads send a copy to the server's upload service. The upload is not end-to-end encrypted; anyone with the resulting link may be able to access it.
- File downloads are manual, HTTPS-only and size-limited. Files are saved but never automatically opened.
- Do not use this preview for sensitive conversations until OMEMO, local storage, credential handling and platform-specific security behaviour have been implemented and independently reviewed.
