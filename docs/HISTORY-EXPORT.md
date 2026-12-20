# Local history export format

Asteria can export the complete locally stored message history for the account currently selected in the application. The export is a UTF-8 JSON Lines file: each non-empty line is one independent JSON object. The first line is metadata; subsequent lines are message records.

## Version 1

The metadata record has this shape:

~~~json
{"record":"metadata","format":"asteria-chat-history","version":1,"accountJid":"alice@example.org","exportedAt":"2026-12-01T10:00:00.000Z"}
~~~

Each message record contains:

| Field | Type | Meaning |
|---|---|---|
| `record` | string | Always `message` |
| `conversationJid` | string | Bare JID used to scope the conversation |
| `from`, `to` | string | Sender and recipient JIDs as stored locally |
| `body` | string | Stored message body |
| `messageId` | string | Stable stanza/message ID, if available |
| `sentAt` | string | UTC timestamp in ISO 8601 format |
| `outgoing`, `delivered`, `archived` | boolean | Basic message direction and delivery/archive state |
| `outOfBandUrl` | string | Stored out-of-band file URL, if any |
| `status` | integer | 0 received, 1 queued, 2 sending, 3 sent, 4 delivered, 5 failed |
| `displayed`, `markable`, `markerSent` | boolean | Displayed-marker state |
| `markerId` | string | Wire stanza ID used by displayed markers, if present |
| `encryptionState` | string, optional | `unknown`, `not-encrypted`, `pending`, `omemo`, `decryption-failed`, `encryption-failed` or `other-encryption`. Missing on older exports and imports as `unknown`. |

Records are exported for one account only, sorted by conversation JID and then message time. The export is a snapshot; messages received after the export begins are not guaranteed to appear in it.

## Privacy and limitations

The file contains message text, contact JIDs, stored out-of-band URLs and, when present, send-failure summaries returned by the server. It is plain text, not an encrypted backup. On Unix-like systems Asteria requests owner-only read/write permissions for the created file, but the user must still choose a protected destination and handle the file securely.

The export does not contain account passwords or OMEMO private keys, sessions or trust material. The format version is explicit so future changes can be made without silently changing the meaning of existing exports.

## Import and merge behaviour

Asteria can import a version 1 JSON Lines export into the **currently signed-in account**, but only when the metadata account JID matches that account's bare JID. Import is a merge, never a replacement of the current database. Existing records with a message ID are de-duplicated by the local account/conversation/sender/message-ID identity; records without an ID are checked against their complete stored message fields before insertion.

The importer validates the metadata and every message record, including required field types, bare conversation JIDs, UTC timestamps, message-status values and (when present) the `encryptionState` string. Older version-1 exports without `encryptionState` remain valid and import the state as `unknown`; the field is status metadata, not cryptographic evidence that a recipient decrypted a message. An unsupported version, mismatched account, malformed line or database error aborts the complete operation; all inserted rows from that import are rolled back. Imports are streamed and limited to 256 MiB, 4 MiB per line and one million message records.

An outgoing message exported as queued or sending is restored as **failed**, not queued. A backup can capture an uncertain send, and automatically replaying it after import could send a duplicate message to a contact. The user must review such a message and explicitly retry it. Importing does not restore passwords, encryption keys, sessions, trust decisions, contacts or server-side archive state. The version 1 format treats failureReason as optional, so exports created before this field was introduced remain importable.

The import feature is an on-demand history merge, not a full database-file restore. An optional scheduled-backup workflow reuses this version 1 JSON Lines format: it is disabled by default, writes at most once every seven days while Asteria is running and the account is connected, and keeps the eight newest backup files per account in the user-selected directory. Scheduled files remain plaintext and must be protected like manual exports.
