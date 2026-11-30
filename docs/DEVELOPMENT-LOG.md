# Development log

This file records verified repository work so a later development session can resume from the actual implementation state.

## 2026-11-30

### P1: SQLite-backed local conversation history

- Re-checked `main`: local history merged through PR #8 (`1f0f06d43ab7d0314546429a788d60980927f5d5`) and durable offline direct-message queuing merged through PR #9 (`699b762bbf58bd2c3015ad209a539ba26e0ab872`), both after Debian CI passed.
- Added a Qt SQL / SQLite history store with schema versioning (`PRAGMA user_version`), transactional first migration, per-account/per-conversation scoping, chronological reads, duplicate stable-ID suppression and durable delivery-receipt updates.
- Integrated persistence for successfully queued outgoing messages, incoming direct and room messages, and messages returned by MAM. The latest 500 local messages are restored when a conversation is selected.
- Added unit tests for schema creation, field round-tripping, chronological ordering, account/conversation isolation, duplicate IDs, delivery-state persistence and rejection of a database with a newer schema version.
- Local chat bodies are currently stored as ordinary SQLite data. This is not an encrypted database and is not an OMEMO key/session/trust store. Configurable retention, backup/export, date-filtered retrieval and local search remain open P1 work.
- CI validation for PR #8: Debian Unstable + QXmpp 1.17.2 build passed; `message-model` and `chat-history-store` passed (2/2). A first test-target linkage failure was corrected before merge.

### P1: Durable offline direct-message queue (in progress)

- Added message states (received, queued, sending, sent, delivered, failed) to the in-memory model and SQLite schema v2, with a v1-to-v2 migration preserving existing delivery state.
- Direct messages composed while disconnected are saved locally and sent after reconnect using their original stable ID/Origin ID. In-flight sends are recovered as queued after restart or stream disconnect, giving at-least-once rather than exactly-once semantics.
- Group messages are deliberately not queued offline because room membership/nickname state must be re-established first.
- Added model and persistence regression tests for state transitions, delivery-state monotonicity, v1 migration, process-restart recovery and disconnect recovery.
- PR #9 was merged to `main` as `699b762bbf58bd2c3015ad209a539ba26e0ab872`; the final Debian Unstable + QXmpp 1.17.2 build passed and both Qt Test executables passed (2/2).


### P1: Presence, resources and subscription workflows (in progress)

- Connected QXmpp Roster Manager presence-change and subscription-request signals.
- Track each contact's resources separately, preserving availability, status text and priority. Aggregate presence is chosen from the highest-priority resource, while the UI retains a per-resource summary.
- Added own availability controls (available, free-to-chat, away, extended away and do-not-disturb), outgoing presence-subscription requests, and manual accept/refuse actions for incoming requests.
- Incoming requests retain the requester's status text and any verified old-JID metadata supplied by QXmpp; acceptance is a conscious user action and does not silently subscribe the user back.
- Added a pure presence snapshot helper and regression tests for offline contacts, highest-priority aggregation and deterministic tie ordering.
- Multi-server interoperability, moved-account verification, full subscription lifecycle and multi-resource Carbon behaviour remain open.
- Earlier PR #10 implementation snapshot `b7a3ee21bd81837949df87e959dfd5e15b549d61` passed Debian Unstable + QXmpp 1.17.2 build/configure and all three Qt Test executables (3/3). Subsequent fixes for translated resource labels, self-subscription rejection, account-safe initial presence and clearing transient requests on disconnect are in the final PR head; final-head CI is pending.
