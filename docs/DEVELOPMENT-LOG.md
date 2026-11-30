# Development log

This file records verified repository work so a later development session can resume from the actual implementation state.

## 2026-11-30

### P1: SQLite-backed local conversation history

- Re-checked \`main\`: base commit \`1b3d6e7401962828eb5c667f734e3eabdb330f99\`; no open pull requests were present before this work.
- Added a Qt SQL / SQLite history store with schema versioning (\`PRAGMA user_version\`), transactional first migration, per-account/per-conversation scoping, chronological reads, duplicate stable-ID suppression and durable delivery-receipt updates.
- Integrated persistence for successfully queued outgoing messages, incoming direct and room messages, and messages returned by MAM. The latest 500 local messages are restored when a conversation is selected.
- Added unit tests for schema creation, field round-tripping, chronological ordering, account/conversation isolation, duplicate IDs, delivery-state persistence and rejection of a database with a newer schema version.
- Local chat bodies are currently stored as ordinary SQLite data. This is not an encrypted database and is not an OMEMO key/session/trust store. Configurable retention, backup/export, date-filtered retrieval and local search remain open P1 work.
- Validation: source and build configuration updated; this execution environment could not reach \`github.com\` to clone the repository and has no Qt 6 development packages, so local compilation was unavailable. The pull-request CI result must be checked before merge.
- Pull request and merge commit: pending.
