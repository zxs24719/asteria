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

Records are exported for one account only, sorted by conversation JID and then message time. The export is a snapshot; messages received after the export begins are not guaranteed to appear in it.

## Privacy and limitations

The file contains message text, contact JIDs and any stored out-of-band URLs. It is plain text, not an encrypted backup. On Unix-like systems Asteria requests owner-only read/write permissions for the created file, but the user must still choose a protected destination and handle the file securely.

The export does not contain account passwords or OMEMO private keys, sessions or trust material. Asteria does not yet implement importing this format, scheduled backups or full database restore. The format version is explicit so future changes can be made without silently changing the meaning of existing exports.
