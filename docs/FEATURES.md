# Feature status

Legend: **Implemented** means wired into this prototype's UI and backend. **Library plumbing** means a QXmpp extension is registered or available, but Asteria does not yet expose the complete workflow. **Not implemented** means it is not currently part of the shipped app.

| Area | Status in 0.1.0 | Notes |
|---|---|---|
| XMPP connection, SASL/TLS stream, reconnect behaviour | Library-provided | QXmpp owns the connection/session stack; no custom security downgrade is introduced. |
| Account login | Implemented | JID + password; no account vault or password persistence. |
| Roster retrieval | Implemented | Initial roster and add/change/remove updates. |
| Direct text messages | Implemented | Send/receive; in-memory view only. No on-disk chat history yet. |
| Message carbons (XEP-0280) | Library plumbing | QXmpp Carbon manager is registered. |
| Message Archive Management (XEP-0313) | Library plumbing | QXmpp MAM manager is registered; archive search, paging and history UI are not yet exposed. |
| Multi-User Chat (XEP-0045) | Library plumbing | QXmpp MUC v2 manager is registered; room discovery, join/leave, moderation and room UI are not yet implemented. |
| OMEMO end-to-end encryption | Not implemented | No verified OMEMO storage, trust UI, device list or encryption enforcement. Do not treat conversations as end-to-end encrypted. |
| File upload / file transfer | Not implemented in UI | Needs transfer, upload, download, MIME validation, progress and storage handling. |
| Voice/video calling | Not implemented | Requires Jingle and media backends plus permissions and codecs. |
| Blocking, bookmarks, vCards, PEP, reactions, edits, replies, corrections, markers, receipts | Not implemented in UI | Some related APIs exist in QXmpp; protocol availability is not the same as a finished user workflow. |
| Local database, encrypted local history, multi-account | Not implemented | Current message model is memory-only and one account at a time. |
| Push notifications / background mobile sessions | Not implemented | Requires platform-specific integration and testing. |
| Accessibility, RTL, keyboard navigation | Early stage | Needs formal accessibility and right-to-left review. |

## Security notes

- The code does not call `setIgnoreSslErrors(true)`.
- Credentials are not written to settings or disk by this prototype.
- `sendPacket()` is used for direct messages rather than the convenience `sendMessage()` helper; see QXmpp's API notes on carbons/MAM.
- No OMEMO indicator is shown, because no end-to-end encryption is currently implemented. TLS to the server is not end-to-end encryption.
- Do not use this prototype for sensitive conversations until the security model, storage, encryption and device trust workflows have been implemented and audited.
