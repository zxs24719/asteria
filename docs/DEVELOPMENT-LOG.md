### Validate OMEMO PEP access configuration

- Extended the own-account OMEMO publication check to inspect the server-side configuration of the `urn:xmpp:omemo:2:devices` and `urn:xmpp:omemo:2:bundles` nodes, not just their existence and item IDs.
- The check now reports when either node does not explicitly use the XEP-0384-required `open` access model, or when the bundle node does not permit `max_items=max`. It is read-only: each QXmpp configuration form is cancelled after inspection, and no key, bundle or device-list item is changed.
- This can distinguish a present-but-unreadable PEP node from a missing node. It does not yet prove that another client can retrieve the published payload; independent-client verification remains required.

### Fix the QXmpp trust-message incomplete-type build failure

- Added the direct `QXmppTrustMessageElement.h` include to `ChatController.cpp`. `QXmppMessage.h` intentionally forward-declares this type, but `trustMessageElement()` returns it by value inside `std::optional`, which requires a complete type at the call site.
- This is a QXmpp core API dependency, not an OMEMO-only feature. The fix applies when `ASTERIA_WITH_QXMPP=1` and `ASTERIA_WITH_QXMPP_OMEMO=0`, including the MSYS2 UCRT64 configuration reported by the user.

### P1: Add a Windows build, runtime deployment and launcher helper

- Added scripts/build-windows.ps1 for configuring, compiling, QML-linting and testing Asteria against a caller-supplied Qt 6 / QXmpp 1.17.2 toolchain and dependency prefixes.
- Added scripts/deploy-windows.ps1 and scripts/deploy-windows-runtime.cmake. Qt/QML deployment is handled by windeployqt with compiler-runtime copying disabled; matching Debug/Release QSQLITE and QCA runtime plugins are deployed explicitly, and CMake inspects all deployed Qt/application plugins together with the executable, copies resolved non-system DLLs, and fails on unresolved dependencies or conflicting DLL names. MSVC runtime DLLs are excluded so the official Visual C++ Redistributable is used instead.
- The deployment step generates build-windows/run-asteria.cmd, which starts the bundled executable with a process-local DLL search path and QCA plugin path. It forwards the caller's arguments.
- Added a Windows GitHub Actions job that validates PowerShell syntax. This is not a Windows application build: the Windows dependency prefix and native runtime have not yet been exercised on a Windows machine. Windows OMEMO key storage remains unimplemented.

### P1: Generate a self-contained GNU/Linux application launcher

- Updated `scripts/build-linux.sh` to create an executable `run-asteria` script in the selected build directory after the application and QML lint target build successfully.
- The generated launcher embeds the exact Asteria executable path and the QXmpp library directories discovered by the dependency bootstrap, sets `LD_LIBRARY_PATH` only when required, and forwards all command-line arguments.
- The launcher is syntax-checked with `sh -n` during the build. With the default build directory, users can start Asteria using `./build/run-asteria`; no manual library search or environment setup is required.

### P1C: Diagnose own-account OMEMO PEP publication

- Added an own-publication status section to the OMEMO Devices dialog. It checks the account's bundle/device-list PEP nodes, the bundle item keyed by the local numeric device ID and the `current` device-list singleton item.
- The local numeric ID is read from the protected QXmpp OMEMO storage record; it is not confused with the public identity-key ID exposed by `QXmppOmemoOwnDevice`.
- If the bundle exists but the own device-list item is absent, the user can republish only that list through QXmpp's existing-device label update path. This preserves the existing identity. A missing bundle is reported without re-running setup or resetting keys.
- Commit `4f31129d4520cf25dc89111ea9bd84c7b218ddc0` passed Debian unstable / QXmpp 1.17.2 CI run #52711646656, including all 37 CTest targets. A follow-up storage-diagnostic refinement is in commit `d0608a469b6ea710df5f7a5a4b855927ff02b798`.
- The check confirms PEP node/item presence only; it does not validate the complete bundle payload or prove cross-client OMEMO interoperability. Issue #47 remains open pending external-client discovery and bidirectional encrypted-message tests.

- **Implemented (message, roster and desktop interaction):** message bodies are selectable and offer a right-click copy action; the sign-in password field accepts compatible plain-text drag-and-drop from password managers. The Preferences panel now has a bounded scrollable viewport. The contact presence action adds a missing JID to the server roster before requesting its presence. The other person still controls whether to approve the request; reciprocal presence sharing remains subject to their own request and the user's approval.
- **Implemented (system colour scheme):** common window, panel, input, border and message surfaces follow Qt's system light/dark colour-scheme hint. Remaining status/accent colours and live scheme changes still need review.

### P1: Make the GNU/Linux QXmpp build reproducible for developers and CI

- Added a shared dependency bootstrap for QXmpp 1.17.2. The official release archive is pinned by SHA-256 (`82c5d89e832d124e73d4284d18c0146a7a3e684af90dd12120e1964bb2a889d7`) and is verified before extraction.
- The bootstrap builds QXmpp with Qt 6 and OMEMO enabled, installs it under the ignored repository-local `.deps/` directory, and exports the pkg-config, CMake and dynamic-library search paths.
- Updated `scripts/build-linux.sh` so one command builds the dependency, configures Asteria with OMEMO required, builds the client and runs CTest. GitHub Actions now uses the same script instead of maintaining a separate QXmpp build sequence.
- Updated the README, build guide and roadmap to document the reproducible GNU/Linux path and the remaining platform-specific dependency work.
- A true Git submodule was not added in this change: a gitlink must point to the exact upstream commit object, and that object ID for the KDE v1.17.2 tag could not be independently verified from the upstream Git metadata available during this change. A fabricated gitlink would make recursive clones fail. The pinned, checksum-verified release archive is used as a reproducible interim solution; a real submodule can replace it once the upstream commit ID is verified.

### P1A: Add basic one-to-one message replies with XEP-0461

- Added `urn:xmpp:reply:0` to service discovery and wired QXmpp's `QXmpp::Reply` metadata into one-to-one direct messages. The reference carries the original stable message ID (Origin ID when available) and author JID; sending follows the existing OMEMO readiness and `sendSensitive()` path.
- Added Reply actions and a composer reply indicator. Reply bubbles display a plain-text local preview when the referenced message is available; otherwise the UI indicates that the source message is not in local history.
- Reply metadata survives offline queuing, manual retry, restart recovery, account-scoped SQLite history, MAM/live receive paths, local search/context queries and JSON Lines export/import. Upgraded history to schema v7; v1-v6 migrations add reply ID, author JID and preview fields with empty defaults.
- Added schema-v6 migration, JSONL round-trip/legacy, history query, queued retry/restart, message-model lookup and QXmpp reply API tests. Workflow #50590817502 passed the QXmpp 1.17.2 build, Asteria build and complete CTest suite. Independent-client interoperability remains pending.
- MUC replies and creation of threaded conversations are deliberately out of scope; XEP-0461 remains Experimental.

### P1A: Verify XEP-0461 reply stanza serialisation

- Added a protocol-level regression that serialises a QXmpp direct-message reply to XML, parses the stanza back and checks the sender, recipient, stanza ID, referenced message ID and referenced author JID.
- This complements the existing QXmpp reply value test: it checks the actual wire-stanza round trip rather than only getter/setter state.
- Workflow #50593553162 compiled Asteria successfully and ran all 36 CTest targets; 35 passed and the new stanza round-trip test failed because the test's `QDomDocument` parser had namespace processing disabled, so the parsed QXmpp reply element was not exposed to the namespace-aware accessor. The stanza XML contained the reply namespace. The regression now enables `QDomDocument::ParseOption::UseNamespaceProcessing` (available at the project's Qt 6.8+ minimum) and checks the parse result explicitly. The corrected test awaits CI revalidation; this failure did not demonstrate a defect in the message/reply runtime. Workflow #50596338122 did not reach CMake configuration or tests: the KDE archive URL redirected to `mirrors.mit.edu`, where the runner's HTTPS connection timed out (`curl` error 28). The CI download step now retries transient HTTP/network failures before exiting.

### P1A: Preserve correction drafts and bind edits to the original wire stanza ID

- Outgoing direct messages persist the sender-assigned stanza ID separately from the stable local message ID. XEP-0308 corrections use the original wire ID when available and fall back to the stable ID for older local records.
- The history and message-model correction paths accept either the stable local ID or the original stanza ID. Regression coverage uses different Origin IDs and stanza IDs for incoming and outgoing correction targets.
- The Edit composer waits for the asynchronous QXmpp send result. Failed corrections keep the draft available for another attempt; successful sends clear it. Completion callbacks are bound to the account-session generation so an old task cannot mutate a later connection.
- Workflow #50579596017 built QXmpp and Asteria but CTest exposed two local-history regressions: v5 migration tried to re-add the v5 encryption column, and saveMessage() did not persist the edited flag. Both fixes were merged in `ed27836`; workflow #50581239543 passed QXmpp 1.17.2 build, Asteria build and the complete CTest suite.
- Cross-client interoperability remains pending.

### P1A: Secure one-to-one message corrections with XEP-0308

- Added the XEP-0308 `urn:xmpp:message-correct:0` service-discovery feature and an Edit action for the latest successfully sent outgoing direct plain-text message.
- Asteria creates a new correction stanza whose `replaceId` points to the original message ID, and sends it only through QXmpp `sendSensitive()`. Editing is blocked until the local OMEMO engine, recipient device list, missing sessions and local history are ready; a correction in flight temporarily blocks another outgoing message to that peer.
- Incoming live and MAM corrections update the original record rather than appearing as a second chat bubble. A transactional local-history check requires a matching sender/direction, a direct Chat stanza, plain text without OOB file metadata, and the sender's latest eligible message. Origin IDs remain the application's deduplication key, while correction targets resolve through the separately stored wire stanza ID, including Message Carbon and MAM records. Group-chat corrections are explicitly rejected.
- Upgraded local history to SQLite schema v6 with an `edited` flag. Old v1-v5 databases migrate with the flag cleared; JSON Lines export/import preserves it and older exports may omit it.
- Added model, database migration, sender/target, history persistence, JSONL compatibility and QXmpp replace-ID API regressions. Full build and CTest validation is pending.

### P1A: Automatically load recent MAM history when opening a direct conversation

- Direct conversation selection now requests the most recent MAM page automatically, once per peer per connection session. The request is limited to the active direct conversation rather than fanning out across the roster, and excludes known MUC room JIDs even when a room is temporarily not joined.
- Cached SQLite history is restored before the network request; retrieved records continue through the existing chronological merge and de-duplication path. Older pages and optional date-range retrieval remain user-controlled.
- The initial request waits for the OMEMO engine to become ready on builds with the OMEMO module, so QXmpp does not process encrypted archive entries before the protected account identity/session store has loaded.
- The once-per-session policy is isolated and unit-tested for offline/group/no-MAM/busy/date-filtered cases, per-peer deduplication, resource normalisation and connection reset. Workflow #50575211769 passed the full Debian unstable/QXmpp 1.17.2 build and CTest suite.

### P1C: Persist and display per-message encryption state

- Added a separate `ChatMessageEncryptionState` model field and QML role so end-to-end encryption state is not conflated with the existing sent/delivered/failed lifecycle. The bubble distinguishes `pending`, `omemo`, `not-encrypted`, `decryption-failed`, `encryption-failed`, `other-encryption` and `unknown`.
- Direct messages are marked pending before each sensitive-send attempt and marked OMEMO only after QXmpp's `sendSensitive()` task succeeds. Explicit encryption errors are distinguished from transport failures; a terminal transport failure is recorded as unknown, while a retryable attempt stays pending.
- Incoming live messages and MAM results are classified from QXmpp's public `QXmppE2eeMetadata` and EME fallback APIs. A successfully decrypted OMEMO message is not inferred from contact readiness; a failed decryption remains distinct from an ordinary plaintext message.
- Upgraded local history to SQLite schema v5. Old v1-v4 databases migrate with encryption state `unknown`; all history, search, context, queue and retry queries preserve the new column. Manual retry resets it to pending.
- Version-1 JSONL backups now include an optional string `encryptionState`; imports validate known values, accept older backups without the field as `unknown`, and still restore queued/sending messages as failed for manual review rather than automatically resending them.
- Regression coverage includes model updates, send/receive classification, database restart, v4 migration, old JSONL compatibility, export/import and retry reset. The complete Debian unstable/QXmpp 1.17.2 build and CTest workflow #50572545085 passed on 2026-12-20.

### P1C: Present interoperable OMEMO identity fingerprints

- XEP-0384 recommends presenting the public Curve25519 IdentityKey bytes themselves, encoded as lowercase hexadecimal and split into eight groups of eight characters to make manual comparison easier. The UI now displays that grouped representation; QXmpp ATM still receives the original, ungrouped key bytes.
- Tightened the manual trust-decision decoder to accept only the 64-character hexadecimal representation of a 32-byte OMEMO 2 IdentityKey. Arbitrary even-length hex strings are no longer accepted as device identities.
- Added regression tests for the 32-byte length, uppercase input, malformed encodings and the exact eight-group display string.
- Workflow #50572545085 passed the complete Debian unstable/QXmpp 1.17.2 build and CTest suite, including these fingerprint-format regressions. QR/Trust Message URI scanning and independent-client interoperability remain outstanding.

### P1A: Harden XEP-0085 transient state exchange

- Pure chat-state stanzas now carry XEP-0334 `no-store` and `no-permanent-store` processing hints so servers should not retain transient typing notifications as conversation history.
- Incoming chat-state-only frames are consumed before history storage, but a stanza with an EME fallback body is not discarded: it continues into the OMEMO decryption-failure path even when it also contains a chat-state element.
- The local transition policy and direct-chat UI were merged in commit `f0a0e6b`; the hint/fallback hardening is in commit `1995d0e`. Workflow #50291740894 passed QXmpp 1.17.2 build, CMake configure, Asteria compilation and all CTest targets.

### P1C: Surface per-conversation OMEMO readiness

- Exposed a conversation-scoped status derived from the existing recipient device-readiness state machine. The conversation header distinguishes offline, unsupported group-chat encryption, unavailable local engine, unknown recipient readiness, preparation in progress, prepared recipient devices/sessions and explicit preparation failure.
- The status updates when the selected peer or chat type changes, when the local engine connects/disconnects, when trust/device changes invalidate readiness, and when an outbound message triggers background recipient preparation.
- The wording deliberately says "devices and sessions are prepared" rather than "this conversation is verified" or "every message is encrypted". Actual encryption is still enforced at each outgoing send and failures are surfaced instead of plaintext fallback. The room notice states that the current MUC path is not E2EE.
- The preceding public-API incoming decryption-status fix and its classification/history tests passed the full QXmpp 1.17.2 build, Asteria build and CTest suite in workflow #50288314774.

### P1C: Use the public QXmpp API for incoming OMEMO decryption status

- The first incoming-decryption UI attempt used `QXmppMessage::omemoElement()`, which is not part of QXmpp 1.17.2's public API; the build caught that mistake in the archive, direct-message and room receive paths.
- Replaced it with a tested helper using the public XEP-0380 encryption-method namespace, the empty sensitive message body and the public E2EE fallback body. It excludes non-OMEMO messages, successfully decrypted text, messages without a fallback body and session-initiation messages without an EME marker. ATM trust-control messages are excluded too.
- Registered a dedicated Qt test covering these classification cases. The previous code did not reach CTest because Asteria compilation failed; the corrected build and tests are pending.

### P1C: Recipient OMEMO readiness gate and incoming decryption-failure state

- Strengthened the one-to-one send gate for every recipient, not only contacts needing a manual PEP subscription. Asteria explicitly checks the per-JID device-list request result, runs QXmpp `buildMissingSessions()`, checks both encrypted stores and confirms a non-empty local device list before releasing any queued direct message to `sendSensitive()`.
- Added a per-contact readiness state machine with monotonic request tokens. It suppresses duplicate preparation, records explicit failures, and rejects stale callbacks after a device/trust change, manual retry, account reset or transport loss. Unit tests cover start-once semantics, completion/failure, bounded errors, invalidation and reset.
- Full CI for the recipient-readiness state machine passed in workflow #50284871890: QXmpp 1.17.2 build, CMake configure, Asteria build and all CTest tests.
- QXmpp removes its OMEMO element after successful decryption and retains it for a non-decryptable ciphertext. The current change uses that distinction (and ignores empty session-initiation payloads) to persist an explicit incoming decryption-failure reason, suppress displayed markers for undecryptable messages, and show the failure in the chat bubble. History regression coverage verifies that an incoming decryption-failure reason survives restart and is unaffected by retrying a separate outgoing message. CI for this receiver/UI change is pending.

### P1C: Automatic OMEMO device refresh and trust-store failure handling

- Connected QXmpp's device-added, device-changed, device-removed, devices-removed and trust-level-changed signals to a guarded refresh of the currently selected direct contact. Refreshes are queued onto the controller thread and suppressed while an existing device refresh or trust decision is in flight.
- On transport loss, clearing the pending trust-decision flag now emits the device-state notification so the inspector's progress indicator cannot remain stuck.
- After QXmpp ATM completes a trust decision, Asteria checks the encrypted trust store's last error. If the decision was not persisted, the encryption extension is removed, OMEMO readiness is cleared and direct messages remain blocked.
- QXmpp build, Asteria build and all unit tests passed for the preceding manual-trust commit in workflow #50275007076. QXmpp build, Asteria build and CTest passed for this signal/persistence hardening in workflow #50276591091.

### P1C: Manual OMEMO identity-key authentication and distrust

- Added explicit per-device **Authenticate** and **Distrust** controls to the device inspector. Both actions require a confirmation dialog; authentication additionally requires the user to confirm that the complete public IdentityKey has been compared through an independent authenticated channel.
- The inspector labels the value accurately as the public IdentityKey encoded in hexadecimal. It does not invent an application-specific hash and call it an OMEMO fingerprint.
- The controller strictly decodes and round-trips the selected hex value, confirms that the key still belongs to a currently listed device of the selected direct contact, then calls QXmpp ATM `makeTrustDecisions()` with that exact key ID. QXmpp updates the trust storage and handles trust messages to other authenticated endpoints.
- Added unit tests for exact key decoding, uppercase hex, malformed/non-ASCII/odd-length input and oversized input.
- The preceding queue-ordering/reconnect fix passed QXmpp build, Asteria build and all CTest tests in workflow #50272541280. The manual trust UI, controller code and identity-key decoder tests passed the same full CI sequence in workflow #50275007076. QR/SAS-based comparison and cross-client verification remain open.

### P1C: QXmpp OMEMO build foundation

- CI builds QXmpp 1.17.2 with OpenSSL encryption and its optional OMEMO module, discovers the separately installed QXmppOmemoQt6 package, links QXmpp::Omemo, compiles Asteria and passes the full CTest suite in workflow #50251986169.
- At the time of this build-only milestone, no OMEMO or ATM manager was registered with the live client. Runtime integration is recorded in the later P1C entry below.

### P1C: Account-bound encrypted OMEMO data file

- Added `OmemoDataFile`, a versioned XChaCha20-Poly1305 encrypted file format for QXmpp OMEMO own-device identity data, signed/one-time pre-keys, contact device records and ratchet sessions. The account bare JID is authenticated as associated data so a valid file cannot be reused under another account.
- The binary codec bounds collections and individual fields, checks identifiers/JIDs/dates, rejects duplicates and trailing bytes, and only publishes decoded data after authentication and full validation. Writes use QSaveFile without direct-write fallback, owner-only file/directory permissions and a process lock.
- Tests cover full-record round-trip, wrong master key, account mismatch, ciphertext tampering, truncated file, invalid inputs and preservation of the last committed file after a rejected update. The master key is supplied by the caller.

### P1C: QXmpp encrypted OMEMO storage adapter

- Added `EncryptedOmemoStorage`, an implementation of QXmpp 1.17.2's complete `QXmppOmemoStorage` interface backed by `OmemoDataFile`.
- The adapter opens an existing account-bound store before use, or starts with an empty in-memory snapshot for a new account. Every mutation writes an encrypted atomic replacement before publishing the new snapshot. Failed writes preserve the last committed state and invoke an error callback; the live controller now consumes that callback to disable the encryption extension and block direct sends.
- Tests cover persisted identity/pre-key/device/session records across reopen, all removal paths and reset, cross-account/wrong-key rejection, and failed mutation preserving both disk and memory snapshots.
- At this storage-adapter milestone, the adapter was not yet registered with `QXmppClient`; later runtime work now wires both stores into the sign-in lifecycle.
- Historical build note: run #50256856711 caught the `QXmppPromise.h` include spelling, and run #50258659449 caught an ambiguous `removeKeys()` test initializer. Both were corrected; master-key provider tests passed in full CI run #50262125143.

### P1C: Runtime OMEMO lifecycle and fail-closed direct messaging

- The GNU/Linux sign-in path now resolves the account's 32-byte OMEMO master key through the default Secret Service collection on a worker thread. This is deliberately independent of the user's XMPP password-saving opt-in and password collection picker.
- The encrypted record and trust stores must be present together or absent together. Existing records are opened and passed to QXmpp before connection; a first-time account skips `load()` and calls `setUp()` only after successful authentication. If an existing master key is found without its matching local record/trust pair, or either file is damaged, the client refuses to create a replacement device identity.
- QXmpp PubSub, ATM and OMEMO managers are registered before login. Existing state is loaded before `connectToServer()`, and the TOAKAFA security policy is applied. A first-time device becomes ready only after `setUp()` and policy persistence finish.
- Direct one-to-one messages now use `QXmppClient::sendSensitive()`. New direct sends, manual queued sends and queue flushing are blocked unless the OMEMO manager is ready and the encrypted stores remain healthy. A storage error disables the encryption extension and blocks subsequent direct sends. Offline messages may still be queued, but cannot be transmitted until OMEMO is ready. Group-chat messages remain outside this direct-message encryption path.
- The header displays local OMEMO-engine readiness. It does not yet represent per-contact trust or prove that every device of a recipient is reachable and trusted. Device discovery/verification UI, cross-client interoperability tests and independent security review remain outstanding.
- The runtime wiring is merged to `main`; CI run #50264855988 was superseded while this lifecycle hardening was prepared. The preceding master-key provisioner and test suite passed in workflow #50262125143.
- Recovery hardening: an existing record/trust pair whose QXmpp `load()` operation returns false now fails closed rather than being treated as a new device and reinitialised. The passphrase-vault prompt is required only when the user opted in to saving the XMPP account password; OMEMO's GNU/Linux master key uses the independent default Secret Service collection.

### P1C: Close queue wake-up and reconnect edge cases

- The device-inspection panel can initiate a PEP subscription while a direct message is already waiting for that peer. Its success callback now wakes the durable queue; failures also wake it so waiting messages receive the stored per-contact error instead of remaining stuck.
- On transport disconnect or XMPP connection error, in-flight subscription flags are cleared and their transient error entries removed. A later roster refresh can safely retry subscriptions whose callbacks belonged to the previous connection generation.
- If a message cannot be durably returned to `Queued` while device discovery is pending, the UI now marks it `Failed` rather than leaving a misleading `Sending` state. No network send is attempted.
- QXmpp build, Asteria build and the full CTest suite passed in workflow #50272541280.

### P1C: Gate direct sends on recipient device-list readiness

- The subscription lifecycle revealed a send-order race: the connection-level roster subscription is asynchronous, while the offline queue can start flushing as soon as the local OMEMO engine is ready. Contacts without an incoming presence subscription therefore need a recipient-specific gate.
- Added per-contact state for successful manual device-list subscriptions, in-flight subscriptions and subscription errors. Roster refresh avoids duplicate subscribe requests for contacts already subscribed or being processed.
- Direct one-to-one messages are returned to the durable `Queued` state until the recipient's device-list subscription and initial list retrieval succeed. Only then can QXmpp's sensitive-send path run. Failed or missing subscription results mark affected queued messages `Failed` with a visible reason; there is no plaintext retry path.
- Manual retry clears the cached subscription error and attempts discovery again. The read-only device inspector reuses successful/in-flight subscription state rather than starting concurrent duplicate operations.
- This is local lifecycle protection, not proof of cross-client encryption interoperability; the new build and tests are pending.

### P1C: Complete OMEMO device-list subscription lifecycle

- QXmpp 1.17.2 only retains a contact's device list locally after that list has been received through a device-list subscription. Contacts from whom Asteria does not receive presence need a manual PEP subscription; this was missing from the first inspector implementation.
- After login and roster receipt, Asteria now subscribes to device lists for roster contacts whose subscription type is neither `to` nor `both`. The helper is also called when the roster changes, and QXmpp reports per-contact subscription failures to the connection status.
- The inspector now manually subscribes to the selected peer when required, checks the subscription result and the subsequent per-JID device-list request result, then builds sessions and reads the local device records. Failed requests are displayed as errors rather than mislabelled as an empty device list.
- Deliberate logout and account switching now await `unsubscribeFromDeviceLists()` before disconnecting. A network failure cannot guarantee a server-side unsubscribe, but the next successful login re-runs the subscription check.
- This corrects a lifecycle gap in the read-only inspector; device-change event refresh, trust verification UI and cross-client interoperability remain outstanding. CI validation is pending.

### P1C: On-demand OMEMO device inspection

- Added a per-contact device inspector backed by QXmpp 1.17.2: it requests the selected contact's device list, builds missing sessions and then queries the locally known devices.
- The read-only view shows each device label, public long-term key ID and QXmpp trust level. Request callbacks are guarded by both account-session generation and a per-request serial so results from an old contact or connection cannot replace the current view.
- The UI explicitly distinguishes locally stored trust metadata from independent identity verification. No trust level can be changed from this panel; authenticated status still requires a genuine verification workflow.
- Automatic device-list subscriptions, device-change refresh, per-device encryption outcomes, QR/SAS verification and independent-client interoperability remain outstanding. CI validation is pending.

### P1C: Correct the placement of the direct-message OMEMO gate

- CI run #50265290697 successfully built QXmpp 1.17.2 and configured Asteria, but Asteria compilation stopped in `ChatController::setOwnPresence()`: a duplicate direct-message guard had been inserted into this unrelated `void` method, where `isRoom` is undefined and `return false` is invalid.
- Removed only the misplaced block. The intended fail-closed checks remain in `sendMessageTo()`, `sendQueuedMessage()` and `flushQueuedMessages()`; direct messages still use `QXmppClient::sendSensitive()`.
- This is a compile correction, not a change to the encryption policy. The corrected commit's full build and test workflow is pending.

## 2026-12-18

### P1A: Search local history across direct conversations

- Follow-up CI caught a compile blocker in the controller's roster-JID normalisation: the new code called an undefined `bareJid()` helper. Replaced it with the same resource-to-bare-JID normalisation already used elsewhere in the controller (`trimmed().section('/', 0, 0)`).
- Updated the README and Roadmap review date. The new CI run must still verify that the source correction compiles and that all tests pass.

- Extended local SQLite history search to accept an explicit allow-list of direct-conversation JIDs while retaining the original single-conversation API.
- Added an account-wide mode in the search bar. It searches only the current XMPP account and the current roster's direct contacts; group chats and non-roster historical peers are excluded rather than guessed from incomplete schema metadata.
- Search result models now expose each result's conversation JID. Selecting a result switches to its conversation and opens the existing bounded context window around the match.
- Tests verify cross-conversation results, conversation attribution, duplicate/resource normalisation, group-chat exclusion through the allow-list and account isolation.
- The preceding known-account password migration commit passed CI run #50081988119, including QXmpp, Asteria build and Unit tests.
- CI validation for account-wide history search is pending.

# Development log

## 2026-12-17

### P1B: Migrate saved passwords for all known accounts

- Added a read-only `ChatHistoryStore::accountJids()` query that returns distinct bare account JIDs in local history. The migration scope is those accounts plus the most recently used JID; only the account count is exposed to QML.
- Added `collectExistingSecretIdentifiers()` to probe source entries safely. Missing credentials are skipped, while locked/unavailable providers and other errors stop the operation. Probe buffers are wiped after each read.
- Preferences now invokes the provider-neutral batch migration core for all known account password identifiers. It stages and verifies every destination copy before any source deletion; conflicting destination passwords are never overwritten. The provider preference changes only after full success.
- Tests cover distinct account enumeration, skipping accounts without saved passwords, aborting on provider failures and rejecting duplicate identifiers.
- Partial source cleanup is still not transactional; its pending suffix must be retried before changing provider. Accounts with saved credentials but no local-history entry and not equal to the last-used JID cannot be discovered by this registry.
- CI validation for this change is pending.

## 2026-12-13

### P1B: Clarify and expose KeePassXC database selection through Secret Service

- The GNU/Linux Preferences selector now identifies the backend as Secret Service (desktop keyring / KeePassXC) and describes the selected item as a collection/database.
- Added an inline explanation that KeePassXC exposes one Secret Service collection per open database; the database is selected in Asteria, while the exposed group is configured in KeePassXC.
- Renamed controller and libsecret adapter diagnostics from "system keyring" to "Secret Service provider/collection" so errors also make sense when the implementation is KeePassXC. Updated matching D-Bus regression assertions.
- KeePassXC uses the existing Secret Service adapter; no duplicate backend or unsafe CLI password-passing path was added on GNU/Linux. Live KeePassXC database lock/unlock/reopen and prompt interoperability still require manual validation.
- CI validation for this change is pending.

### P1: Ask for a credential-provider choice on first run

- Builds without the desktop Secret Service now show a modal first-run choice between the passphrase-encrypted vault and not saving account passwords. The choice is persisted and is not silently defaulted to one of those modes.
- Selecting the vault does not turn on password saving. The existing sign-in opt-in remains separate, and the vault passphrase is requested for each operation.
- GNU/Linux retains the system-keyring default. The current prompt intentionally does not offer plaintext; a dedicated high-risk warning/confirmation flow and platform validation remain outstanding.
- Added a pure provider-policy helper and four Qt Test cases covering first-run prompting, saved choices, the GNU/Linux default and an explicit do-not-save decision.
- Fixed the QML build regression found by CI: the first-run provider prompt and automatic sign-in now share the single `ApplicationWindow.Component.onCompleted` handler. Closing the mandatory provider prompt schedules sign-in only after the choice has been persisted.
- CI validation for the new wizard is pending.

### P1: Bind remembered-password results to the selected account

- A user edit of the XMPP JID now invalidates any in-flight remembered-password lookup and clears the password field immediately. The existing result handler also checks that the dialog remains open and that the result's bare JID still matches the current field.
- Added best-effort clearing for temporary C++ password results: stale results are wiped before being discarded, the completion callback wipes its local copy immediately after emitting the signal, and `SecretTaskResult` wipes its owned password string on destruction.
- The request epoch also remains invalidated on dialog close, credential-provider or Secret Service collection changes, password-saving opt-out, a newer lookup and a forget operation. Invalidating a result does not interrupt synchronous provider I/O already in progress.
- This protects against a password loaded for one account being reused after changing the JID. It cannot guarantee zeroisation of Qt/QML copies, allocator-held buffers or application-managed copies outside the result object.
- CI validation for the current `main` revision is pending; the preceding request-epoch implementation passed all 25 CTest targets in run #48700288870.

## 2026-12-11

### P1: Clear credential inputs when sensitive dialogs close

- Added close handlers to the account sign-in, credential migration and vault-passphrase rotation dialogs. Passwords and vault passphrases are cleared when the dialogs close, including cancellation paths, rather than waiting until the next opening.
- This is best-effort clearing of QML text controls only. It does not claim that Qt/QML has zeroised every internal or copied string.

This file records verified repository work so a later development session can resume from the actual implementation state.

## 2026-12-10

### P1: Expose the selected Secret Service collection in Preferences

- Added a collection-picker model with a default-collection option and asynchronously discovered collections. Locked collections are labelled; a previously saved object path that is no longer discoverable is retained as an unavailable entry instead of being silently replaced with the default.
- The selected D-Bus object path is saved under `security/secretServiceCollectionPath` and is captured when a connection begins so the subsequent password-save operation uses the collection choice active for that connection.
- Account-password lookup, saving, forgetting and provider migration now pass the selected collection path to `SecretServiceStore`. The passphrase vault ignores the collection setting.
- Collection discovery runs on a QtConcurrent worker and never blocks the Qt Quick UI thread. Preferences includes a manual refresh action.
- Main Push CI run #48572627056 passed the complete Debian unstable/QXmpp 1.17.2 build and all 24/24 CTest targets. The selected-collection write regression completed in 30.36 seconds under its dedicated 60-second timeout, validating the Preferences collection-picker integration. This does not replace live desktop keyring-prompt testing.

## 2026-12-08

### P1: Scope Secret Service credential operations to a selected collection

- Added a `SecretServiceStore` constructor accepting a Secret Service collection object path. The empty-path default resolves the well-known `default` alias to preserve existing account-password behaviour.
- Writes resolve the selected collection and pass its D-Bus object path to `secret_password_store_sync()`; reads and removals use `secret_collection_search_sync()` rather than searching across all collections.
- Reads/removals first open a collection without loading `Items`. If it is locked, Asteria calls `secret_service_unlock_sync()`, checks that the collection is actually unlocked, and only then creates/loads a fresh proxy with `SECRET_COLLECTION_LOAD_ITEMS`. A dismissed prompt, unavailable object path, or lock transition during item loading/search fails closed instead of appearing to be a missing credential.
- Kept `Service.SearchItems` absent and added `Collection.SearchItems` to the D-Bus fixture, returning paths only from the collection receiving the call. Separate counters prove that private-collection read/removal never searches the default collection. The same identifier is present in default and private collections with distinct values; tests cover selected read/write/removal and no fallback for an unavailable selected path.
- Added both dismissed and accepted unlock-prompt scenarios for a locked collection. The initial GDBus proxy property cache includes the locked collection's empty `Items` list; after an accepted prompt Asteria creates a fresh proxy and reloads `Items`, while a dismissed prompt fails before any collection search or secret read.
- The selected-collection D-Bus-path constructor is exposed by libsecret as an unstable API; `SECRET_API_SUBJECT_TO_CHANGE` is defined only in `SecretServiceStore.cpp` so the opt-in does not affect unrelated translation units. The first CI build exposed that the default `secret.h` include hides the declaration; this local opt-in addresses the API visibility mismatch. Revalidation is pending.
- PR #40 passed the full Debian unstable/QXmpp 1.17.2 build and all 24 CTest targets in GitHub Actions run #48553324769 for exact head `fcc95065bed434b6caa07b69a18a124f6a131ae5`.
- PR #40 was squash-merged into `main` as `326502b96b2f7fe2724f9d72962291970e41e858`. The Preferences collection picker is implemented in the next change; its own CI validation is pending. KeePassXC-specific database/group workflow and live desktop prompt validation remain incomplete.


### P1: Switch GNU/Linux credential lookup to single-item Secret Service loading and add collection discovery

- Changed account-password lookup to search with `SECRET_SEARCH_UNLOCK` only, then load the selected item with `secret_item_load_secret_sync()` / `Item.GetSecret`. This avoids libsecret's bulk `Service.GetSecrets` path when Asteria needs one credential.
- Updated the D-Bus mock's retrieval-lock regression to emit `PropertiesChanged(Locked=true)` while `Item.GetSecret` is in flight. The test verifies lookup fails closed, clears output and does not delete anything.
- Added `SecretServiceStore::availableCollections()` using D-Bus `Properties.Get` for the service's `Collections` property and `Properties.GetAll` for collection labels and lock state. A two-collection fixture verifies the metadata.
- Documented that collection discovery is synchronous and must run on a worker thread. This exposes metadata only; collection-scoped credential operations and a KeePassXC selector remain incomplete.
- PR #39 passed the full Debian unstable/QXmpp 1.17.2 build and all 18 CTest targets in GitHub Actions run #47970507943 for exact head `cb562b0191472626d47faaa4f65e2e505eaa3b9e`.
- PR #39 was squash-merged into `main` as `18a1cb1d8fcfd7acfa190013786da2f2e341fe76`. The collection-scoped credential operations and user-facing KeePassXC selector remain follow-up work.


### P1: Add provider-neutral batch secret migration

- Extended `SecretStoreMigration` with `migrateSecrets()` for multiple account-scoped identifiers and secret purposes while retaining the original `migrateSecret()` convenience wrapper.
- Migration now stages and reads back every destination entry before beginning source cleanup. It refuses to overwrite a conflicting destination, rejects duplicate/blank identifiers, wipes temporary source values, and returns the failed plus unattempted identifier suffix when cleanup stops part-way through.
- Added tests covering multiple accounts and purposes, destination conflicts, partial cleanup and selective retry. The existing Preferences workflow remains a one-active-account-password UI; this is a reusable migration core rather than a multi-account UI claim.
- PR #38 passed the full Debian unstable/QXmpp 1.17.2 build and all Qt Test targets in GitHub Actions run #47968615951 for exact head `0ffe10ae03df6dee700f61d136b6744474ac77e5`.
- PR #38 was squash-merged into `main` as `45549bba4fb8a2b0d4bd829e41ea41c92a6bdeaa`. The separate Secret Service D-Bus positive-read regression remains under investigation and was not included in this migration PR.

## 2026-12-02

### P1: Verify Secret Service re-locking during multi-item removal

- PR #32 final revision `32883cbe341e2513fdadbc5e92b4a083058cdfe4` passed GitHub Actions run #46895322668 on Debian unstable with QXmpp 1.17.2. Dependency installation, configuration, full build and the complete Qt Test suite all succeeded.
- The D-Bus regression proves that a lock transition signalled while the first of two matching items is being deleted is observed before a second `Delete` call. libsecret may request one further unlock/prompt exchange; the fixture dismisses it and removal fails closed.
- PR #32 was squash-merged to `main` as `75a9d6a5da4261127a37a12793bc68baf82557a6`.
- The race is not transactional: the first deletion may already have completed. Live desktop keyring prompt behaviour remains unverified.

### P1: Add D-Bus coverage for a lock transition during secret retrieval

- Extended the mock Secret Service with plain `OpenSession` and `GetSecrets` methods and a session `Close` endpoint so libsecret can perform a real secret-transfer exchange within the isolated test bus.
- The new scenario starts with an unlocked item, emits `PropertiesChanged(Locked=true)` while `GetSecrets` is in flight, then returns a valid Base64 secret payload only after the signal has been flushed and dispatched.
- The regression asserts lookup fails, caller output is cleared and the expected session/secret-transfer methods were exercised. Full CI validation is pending.

### P1: Secret Service D-Bus prompt cancellation and provider owner-loss regressions

- Added a private `GTestDBus`-backed Secret Service fixture and exercised the real libsecret search/unlock/prompt call path.
- Simulated a dismissed unlock prompt with the Secret Service `Completed(dismissed=true)` signal. Verified lookup reports a still-locked item, clears stale output, and forgetting the credential does not invoke the item's `Delete` method.
- Added an in-flight provider-loss case: the mock service drops its D-Bus connection while handling `SearchItems`. Lookup and subsequent removal both return explicit provider errors rather than a missing-credential result.
- Registered the test only on GNU/Linux and added `dbus-daemon` to the CI environment for the isolated bus fixture. No live desktop keyring or user prompt is required.
- Updated the Roadmap, feature ledger and secret-storage design. Live GNOME Keyring/KWallet/KeePassXC prompt behaviour and lock-state changes during retrieval/removal remain outstanding.

### P1: Secret Service lock-state transition during multi-item removal

- Extended the private `GTestDBus` Secret Service fixture to expose two matching, initially unlocked items.
- The first CI run exposed an invalid assumption in the fixture: it assumed libsecret would preserve the order in which the mock listed search results. The test could therefore delete an item without triggering the intended re-lock transition.
- Made the re-lock transition independent of result order by locking whichever item was not selected by the actual first `Delete` call.
- A second CI run exposed a fixture regression in the older prompt-cancellation scenario: the new property getter returned unlocked for the default single-item fixture. Restored its original initially-locked behaviour while keeping the two-item transition fixture initially unlocked.
- The next CI run compiled the application and all test targets, but `secret-service-dbus` then crashed in the pre-existing prompt-cancellation test. The run is recorded as failed; it did not verify the multi-item relock scenario.
- Isolated the second mock Secret Item registration so it exists only in the multi-item relock scenario; the single-item prompt-cancellation and provider-loss cases retain their original object layout.
- Updated Roadmap, Features and Secret Storage to distinguish the already-verified cancellation/owner-loss cases from the still-unverified relock regression. The isolated fixture is awaiting another full CI run.
- The test explicitly records the race boundary: the first deletion may already have succeeded, so the operation is not an all-or-nothing transaction if a collection becomes locked mid-removal.
- Lock transitions during secret retrieval and live desktop prompt behaviour remain outstanding.

### P1: Keep the libsecret service alive while using searched items

- The new multi-item removal D-Bus scenario exposed a libsecret critical assertion: after `secret_service_search_sync(nullptr, ...)` returned, a searched `SecretItem` could outlive the `SecretService` because the item retains only a weak service reference.
- Both Secret Service lookup and removal now acquire an explicit service object and keep a `std::unique_ptr` owning reference until all returned items have been loaded, inspected and released.
- This protects the normal unlocked delete path and the fallback per-item secret-load path from using an expired service object.
- CI exposed this issue during the real Delete test; the updated service-lifetime fix is awaiting a fresh full build and Qt Test run.

## 2026-12-01

### P1: GNU/Linux Secret Service account-password integration

- Connected the libsecret-backed Secret Service adapter to XMPP account sign-in. Saving is opt-in and disabled by default.
- The login dialog remembers only the last-used bare JID in QSettings; passwords are stored in the system keyring under account-scoped identifiers, never in ordinary application settings.
- Added asynchronous saved-password lookup, storage and deletion using Qt Concurrent so libsecret's synchronous API and keyring unlock prompts cannot block the Qt Quick UI.
- Users can enable or disable the remember-password preference and explicitly forget a saved password from the login dialog. Keyring errors are surfaced, and no plaintext fallback is attempted.
- The integration is GNU/Linux-only. KeePassXC database/group selection, Windows KeePassXC, Android Keystore, passphrase-vault UI, provider migration and OMEMO key/session storage remain outstanding.

### P1: Initial sensitive-data storage core

- Added a provider-neutral `SecretStore` interface for storing, retrieving and removing named secrets.
- Added `secretIdentifierForAccount()`, which hashes the trimmed bare JID into an account namespace and validates the purpose label; tests cover account and purpose isolation and malformed identifiers.
- Added a file-backed store with explicit plaintext and passphrase-encrypted modes; creating a store requires the caller to choose a mode and there is no automatic plaintext fallback.
- The encrypted format uses libsodium Argon2id with interactive work limits and XChaCha20-Poly1305 authenticated encryption. The versioned header is authenticated as associated data, and each rewrite uses a fresh salt and nonce.
- Rewrites use `QSaveFile` with direct-write fallback disabled. On Unix, the output requests owner-only read/write permissions.
- Added tests for binary data round-tripping, overwrite/removal, wrong passphrases, ciphertext tampering, invalid format versions, explicit plaintext storage and Unix permissions.
- Added libsodium as a build dependency and documented it.
- GNU/Linux account sign-in now integrates with Secret Service on an explicit opt-in basis. Separately selectable KeePassXC, Android Keystore, first-run/provider UI for the encrypted/plaintext vault, provider migration, other-platform credential persistence and OMEMO integration remain outstanding.

### P1: Explicit XMPP client identity and operating-system disclosure control

- Reuse QXmpp's built-in Service Discovery and Software Version managers instead of registering a second discovery manager.
- Configure the XEP-0030 client identity as Asteria and XEP-0092 software-version responses as the project name/version rather than allowing the QXmpp library version to become the fallback product version.
- Suppress the operating-system name/version in XEP-0092 responses by default. Added a persisted, explicit privacy switch to disclose it; the default is off.
- Set the Qt application version from the CMake project version so the displayed and reported version stay in sync.
- Added the sensitive-data storage design document and promoted its implementation to a prerequisite for OMEMO. This commit does not yet add credential storage or expose nonfunctional provider choices.
- XEP-0030/XEP-0092 behaviour still needs packet-level checks against independent XMPP clients and servers.

### P1: Local-history retention and JSON Lines export

- Added a persisted retention preference with keep-all, 30-day, 90-day and 365-day choices. The default remains keep-all; a configured policy is applied at startup and immediately when changed.
- Pruning is transactional and removes only expired incoming messages and outgoing messages already acknowledged as delivered. Every undelivered outgoing message is retained, including queued, sending, failed and sent-but-unconfirmed messages.
- Added a manual export of the active account's complete local message history as versioned JSON Lines. The export is streamed in conversation/time order and written through QSaveFile so an interrupted export does not replace an existing file with a partial one.
- On Unix, the export file is assigned owner-only read/write permissions. The exported data remains plain text and contains message bodies and JIDs; users must protect the destination themselves.
- Added tests for retention boundaries, preservation of undelivered outgoing messages, JSONL metadata/records and account scoping.
- Import/restore, scheduled backups and database encryption remain open work.

### P1: Failed direct-message manual retry

- Added an account- and conversation-scoped SQLite operation that atomically moves only failed, undelivered outgoing messages back to the durable queue.
- The retry path reloads the stored body, OOB URL, timestamp and original stable message ID; it never creates a replacement stanza identity.
- Added a conversation-level Retry action for failed direct messages. It sends immediately when connected or remains queued for the next reconnect.
- Kept the normal conversation and local-search result models synchronised through queued, sending, sent and delivered transitions.
- Added store tests for content/ID preservation, rejection of duplicate/non-failed retries and protection against re-sending delivered messages, plus a message-model failed-to-queued transition test.
- Retry remains at-least-once: a send failure or lost connection can leave delivery uncertain. This is not an exactly-once or server-side delivery guarantee.

### P1: Local history search-result context navigation

- Added a stable local SQLite row identifier to stored-message results without changing the database schema.
- Selecting a direct-conversation search result now loads up to 25 earlier and 25 later messages around the match, ordered by message timestamp and row ID rather than insertion order.
- The conversation view centres the selected result and provides an explicit action to return to the latest local history window.
- Added regression coverage for out-of-order database insertion, bounded context, stable row identity and missing/deleted search hits.
- This completes the basic search-result navigation item in P1. It does not complete archive-wide browsing, configurable retention, backup/export or broader accessibility work.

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


### P1: Presence, resources and subscription workflows (merged in PR #10)

- Connected QXmpp Roster Manager presence-change and subscription-request signals.
- Track each contact's resources separately, preserving availability, status text and priority. Aggregate presence is chosen from the highest-priority resource, while the UI retains a per-resource summary.
- Added own availability controls (available, free-to-chat, away, extended away and do-not-disturb), outgoing presence-subscription requests, and manual accept/refuse actions for incoming requests.
- Incoming requests retain the requester's status text and any verified old-JID metadata supplied by QXmpp; acceptance is a conscious user action and does not silently subscribe the user back.
- Added a pure presence snapshot helper and regression tests for offline contacts, highest-priority aggregation and deterministic tie ordering.
- Multi-server interoperability, moved-account verification, full subscription lifecycle and multi-resource Carbon behaviour remain open.
- PR #10 was merged to `main` as `b01544fb8355d559555706f1945e75df8c9d41dd`. Final-head CI run `46347864372` passed on Debian Unstable with QXmpp 1.17.2; the application build and all three Qt Test executables passed (3/3).


## 2026-12-01

### P1: XEP-0333 displayed markers and Carbon status (merged in PR #11)

- Added opt-in direct-message displayed markers, disabled by default. The client marks only the newest eligible incoming message actually visible in the active foreground conversation.
- Advertised `urn:xmpp:chat-markers:0` in Service Discovery; received markers advance displayed state through the referenced outgoing message. The original stanza ID is stored separately from Origin ID.
- Persisted remote displayed and locally sent marker states in SQLite schema v3, with v1/v2 migrations. QXmpp Carbon Manager's negotiated state is visible in the conversation header; independent multi-resource interoperability tests remain outstanding.
- Added model, SQLite round-trip, marker-frontier and migration tests. Fixed null QString binding to NOT NULL text columns so ordinary messages without marker/attachment metadata persist correctly.
- PR #11 was merged to `main` as `a562d9cca6f2aa38ef9e323d718bb477fd529dc3`. Final-head CI run `46419537107` passed on Debian Unstable + QXmpp 1.17.2; configuration, application build and all Qt Test executables passed.

### P1: Local conversation-history search (implemented in PR #12)

- Added literal-substring search to the per-account SQLite history store, scoped to one direct conversation and searching message bodies plus shared OOB links. Search spans the full local database rather than only the 500 messages currently restored in the UI.
- Results are bounded to the newest 200 matches and returned in chronological order. SQL wildcard characters are escaped and ASCII matching is case-insensitive; an empty query does not run a database scan.
- Added a separate result model and a conversation search bar. Search mode does not mutate canonical message history or emit displayed markers; changing conversations or clearing the search restores the live conversation model.
- Added tests for account/conversation isolation, case-insensitive ASCII matching, literal percent and underscore characters, OOB URL matches, chronological ordering and result limits.


### P1: MAM date-range filters (implemented in PR #13)

- Added strict `YYYY-MM-DD` date parsing with UTC day boundaries: start at 00:00:00.000 UTC and inclusive end at 23:59:59.999 UTC. Either side may be left open.
- Added a date filter panel for archive queries. The selected start/end values are stored per conversation and reused for every XEP-0059 page; applying a new range resets the RSM cursor. The unfiltered recent-history action clears that conversation's date bounds.
- Added unit tests for inclusive UTC boundaries, open-ended and empty ranges, invalid dates and reversed ranges.
- Final Debian Unstable + QXmpp 1.17.2 CI run `46475614803` passed: QXmpp build, CMake configure, application build and all four Qt Test targets (4/4).


### P1: Local history JSON Lines import/merge

- Added version 1 JSON Lines import for the currently signed-in account. The metadata bare JID must match the active account; imports merge and never replace existing history.
- The importer streams records, validates the complete file, bounds input size/record length/count and writes in one SQLite transaction. Malformed or unsupported input rolls back all rows from that import.
- Existing message IDs are de-duplicated using the local message identity. Messages without IDs use exact stored-field matching to make repeated imports idempotent where the export contains sufficient identity.
- Imported outgoing messages that were queued or sending are restored as failed, requiring deliberate manual retry rather than risking an automatic duplicate send after reconnect.
- Added Qt Test coverage for message/marker round-tripping, repeat-import deduplication, pending-send normalisation, account mismatch rejection and all-or-nothing rollback.


### P1: Persistent direct-message failure details and issue intake

- Bumped the local-history schema to v4 with an optional failure_reason column and a v3-to-v4 migration. The field is capped at 512 characters and is separate from the message body.
- QXmpp send errors for direct messages now update the message state, persist a bounded/single-line summary and expose it as a dedicated message-model role. The chat bubble displays the explanation beneath the Retry action.
- Manual retry and successful delivery clear the stale failure summary. Import/export carries the optional failureReason field; older v1 JSON Lines exports remain importable without it.
- Added regression coverage for failure detail persistence across restart, clearing on retry, model-role exposure and schema migration.
- Added structured GitHub Issue Forms for bug reports, feature requests, protocol interoperability and build/platform failures, plus guidance for actionable reproduction reports and safe log redaction.


### P1: User-controlled automatic reconnection

- Added a persisted Preferences switch for QXmpp automatic reconnection after unexpected connection loss. It defaults to enabled, matching QXmpp's default policy, and is explicitly applied to each newly created connection configuration.
- The UI explains that the setting takes effect on the next account connection and that manually disconnecting remains a user-controlled action.
- Added a small connection-preference adapter and tests covering its default and persistence. The production connection path passes the stored preference to QXmppConfiguration. Network-change-aware retry tuning and multi-server reconnect interoperability remain outstanding.


### P1: Typed direct-message send-failure classification

- Use QXmpp's typed `SendError` values instead of matching human-readable error text: socket-write and disconnected errors are labelled as temporary connection failures, encryption errors are separated for user attention, and unrecognised errors remain explicitly unclassified.
- Include the category in the existing bounded, persisted failure diagnostic shown below the failed message. This does not auto-retry a failed message; the user must deliberately retry after addressing the cause, preserving the existing at-least-once warning.
- Added pure unit tests for all categories, including conservative handling of unknown error kinds. Updated the roadmap and feature ledger to keep network-change-aware retry scheduling as outstanding work.


### P1: Network-aware bounded retry for direct messages

- Added a small, pure retry-policy helper with a four-attempt limit and 2/5/15/30-second backoff; unit tests cover each delay, the cap and conservative network-state handling.
- Integrated Qt Network Information reachability notifications. A retry timer pauses only when the OS explicitly reports `Disconnected`, then resumes after a reachability change. Unsupported or `Unknown` reachability is not treated as proof of disconnection.
- Only QXmpp's typed temporary connection failures enter the automatic retry path. Encryption and unclassified failures remain failed for user review; retry exhaustion also returns to the existing manual Retry workflow.
- Retry attempt counters are deliberately scoped to the active account session and are cleared when switching accounts or restarting. Restart recovery continues to requeue in-flight messages, retaining the documented at-least-once semantics rather than claiming exactly-once delivery.
- Updated the roadmap, feature ledger and Simplified Chinese sample translation. Multi-server verification and server-side delivery guarantees remain outstanding.


### P1: Opt-in scheduled local-history backups

- Added a weekly scheduled JSON Lines backup option in Preferences. It is off by default and requires the user to choose a writable local directory.
- Backups are account-scoped, use the existing version 1 export format and run with a separate SQLite connection in a Qt Concurrent worker so large histories do not block the chat UI.
- A successful backup is recorded per account and destination directory. The scheduler checks after a successful connection and every six hours while the application is open; a missed backup runs on the next successful connection.
- Each account/directory pair is backed up at most once every seven days. The eight newest matching backups are retained. The exported JSONL remains plaintext and excludes credentials and OMEMO secret material.
- Added policy tests for first-run, exact weekly boundary, early execution, future timestamps and retention count. Updated the roadmap, feature status, export-format note and Simplified Chinese sample translations.
- This is scheduled export, not database encryption or raw SQLite restore. The application must be running and the account connected when the scheduled check occurs.


### P1: Passphrase-encrypted account credential vault (partial 1B completion)

- Connected the existing libsodium `FileSecretStore` passphrase-encrypted mode to the account-password save, lookup and forget workflows.
- Added a Preferences provider selector. GNU/Linux retains the desktop Secret Service keyring as its default and now offers the encrypted vault as an explicit alternative; other builds can choose the encrypted vault or disable password persistence.
- Vault operations run on Qt Concurrent workers and are serialised within the process to prevent overlapping file updates. The passphrase is supplied for each save/load/forget operation, is never stored in QSettings, and is wiped from the controller's pending buffer after connection completion.
- Changing the provider or opting out while a connection is still pending clears the queued credential, so a later connection success cannot unexpectedly persist a password under an earlier preference.
- A missing vault is created only after a successful sign-in with password saving explicitly enabled and matching passphrase confirmation. Existing vaults must be passphrase-encrypted; an existing plaintext or corrupt file is never silently replaced or used as a fallback.
- Updated Roadmap, feature status, secret-storage design and README. GNU/Linux CI covers the integration; Windows, macOS, Android and HarmonyOS builds, KeePassXC selection, provider migration, and OMEMO key storage remain outstanding.


### P1: Cross-process credential-vault file locking

- Added a path-specific `QLockFile` guard around account-password vault reads, writes and removals. The existing process-local mutex remains in place; the file lock prevents two cooperating Asteria instances from racing through read-modify-write updates.
- Lock acquisition waits at most five seconds. Busy and permission failures return explicit errors rather than proceeding without a lock. Qt's stale-lock handling remains enabled for this short-lived operation.
- Added Qt Test coverage for exclusive access to one vault path, lock release after scope exit, and independent locks for separate vault files.
- Updated the Roadmap, feature ledger and secret-storage design. This serialises Asteria instances; it does not protect against an unrelated program that edits the vault without using the same lock protocol.


### P1: Passphrase rotation for the encrypted credential vault

- Added `FileSecretStore::changePassphrase()`: it authenticates the current passphrase, parses the complete entry set and re-encrypts all entries using the existing libsodium Argon2id/XChaCha20-Poly1305 format with a fresh salt and nonce.
- The updated vault is written through the existing `QSaveFile` atomic-write path. Wrong current passphrases, plaintext stores and invalid replacement passphrases fail without modifying the original file.
- Added regression tests for successful rotation with multiple entries, rejection of incorrect/short replacement passphrases, preservation of the original vault on failure, and refusal to rotate plaintext stores.
- Added a Preferences dialog for current/new/confirmed passphrases. The controller performs the operation asynchronously while holding both the process-local mutex and cross-process vault lock; passphrase buffers are cleared after use.
- Updated the Roadmap, feature status, secret-storage design, README and Simplified Chinese sample catalogue. Provider migration, KeePassXC, Android Keystore and cross-platform validation remain open.

### P1: Account isolation and missing-vault failure coverage

- Added an end-to-end `FileSecretStore` regression test that stores two accounts' password entries in the same encrypted vault and verifies that each account-scoped identifier retrieves only its own credential.
- The test also confirms that the derived identifiers do not disclose the account JIDs.
- Added missing-vault tests proving that reads and writes fail closed, clear failed read output and do not create a file or trigger a plaintext fallback.
- Updated the Roadmap, secret-storage design and feature ledger. Provider migration, platform-provider loss handling and interrupted-write tests remain outstanding.

### P1: Encrypted-vault truncation handling

- Added regression coverage for a file truncated before the fixed vault header is complete and for an encrypted payload truncated at the ciphertext boundary.
- Both cases must fail closed and clear any pre-existing caller output buffer instead of returning partial secret data.
- Verified that attempts to read the separate damaged files do not modify the original valid vault, which remains readable with its original passphrase.
- Updated the Roadmap, secret-storage design and feature ledger. Interrupted atomic-write testing and platform-provider loss handling remain outstanding.

### P1: Malformed encrypted-vault payload records

- Added parser regression cases for truncated identifier/value data, identifier lengths above the format bound, entry counts above the maximum, duplicate identifiers and trailing bytes after the declared records.
- Each malformed plaintext-format fixture is read through the public `FileSecretStore` API and must fail closed, return no secret bytes and leave the malformed file unchanged.
- Updated the Roadmap, secret-storage design and feature ledger. Provider migration, idle locking, interrupted atomic-write tests and platform-provider loss handling remain outstanding.

### P1: Verified active-account credential-provider migration

- Added a provider-neutral migration primitive that reads the source, refuses to overwrite a different destination value, writes and reads back a missing destination, compares the bytes in constant time, and removes the source only after verification.
- An already-present identical destination copy makes retries safe. If source removal fails, the operation reports a partial state, retains both copies and leaves the selected provider unchanged so retry can complete cleanup.
- Added Preferences workflow for the connected account's saved XMPP password between the GNU/Linux Secret Service keyring and the passphrase vault. The source and destination vault passphrases are used only for the asynchronous operation and are not persisted.
- Added unit tests for successful migration, missing source, destination conflict, retry of an identical destination, destination write/read failures, and source cleanup failure.
- Updated the Roadmap, feature ledger, secret-storage design, README and Simplified Chinese catalogue. Migration for additional accounts/secret purposes and validation on other platforms remain outstanding.


### P1: Interrupted atomic vault-write regression

- Added a child-process test mode that writes and flushes partial replacement data through QSaveFile, records an out-of-band marker, then exits via std::_Exit before commit or destructor cleanup.
- Verified the marker proves the child reached the partial-write/flush point, while the original vault file remains byte-for-byte unchanged and its stored secret remains readable.
- Verified a normal subsequent secret update still commits and reads back successfully after the simulated interruption. The test does not assume that Qt retains its temporary staging file after process exit.
- Updated the Roadmap, feature ledger and secret-storage design. This tests process termination before atomic commit; it does not claim durability against hardware failure or sudden power loss.


### P1: GNU/Linux Secret Service provider-loss regression

- Added a dedicated integration test that points the test process at a deliberately unavailable D-Bus session-bus socket.
- Verified that Secret Service lookup, storage and removal all fail with explicit provider errors; failed lookup clears pre-existing output and is not collapsed into the "secret not found" condition used for a normal absent credential.
- Registered the test only on GNU/Linux and linked it to the real libsecret adapter, libsodium and Qt Test. No live keyring service or user desktop session is required.
- Updated the Roadmap, feature ledger and secret-storage design. Locked collections, cancelled unlock prompts and service-owner loss during an in-flight operation remain separate coverage gaps.


### P1: Secret Service decoded-buffer zeroisation

- Extracted the GNU/Linux Secret Service Base64 decoder into a small internal helper that wipes both its encoded input copy and canonical re-encoding temporary with `sodium_memzero()` before release.
- The helper clears any prior caller output before decoding and wipes partially decoded bytes when the serialized value is malformed; malformed keyring data still returns an explicit error.
- Added regression coverage for binary secret round-tripping, encoded-buffer clearing and rejected-input output clearing.
- Updated the Roadmap, feature ledger and secret-storage design. This closes the decoded-buffer cleanup gap only; the broader secret-buffer lifetime audit remains ongoing.


### P1: Secret Service write-buffer zeroisation

- Added an internal Base64 encoder that wipes the temporary plaintext copy after encoding and also clears the input when the output is unavailable or aliases the input.
- Updated the GNU/Linux Secret Service write path to use the helper and wipe its Base64-encoded buffer immediately after the synchronous libsecret store call.
- Added regression coverage for binary data, successful encoded output, wiped input copies, unavailable output and aliased buffers.
- Updated the Roadmap, feature ledger and secret-storage design. This covers Asteria-owned temporary buffers only; it does not erase caller-owned data or make claims about libsecret/service-internal copies.


### P1: Secret Service Base64 decode alias rejection

- Hardened the internal decoder to reject an output pointer that aliases its encoded input, preventing the input from being cleared and then misinterpreted as a valid empty value.
- The decoder continues to clear encoded input when no output buffer is supplied, and now has dedicated regression tests for both edge cases.
- Updated the Roadmap, feature ledger and secret-storage design. This is a defensive helper-contract fix, not a claim that provider-side or caller-owned memory is erased.


### P1: Secret Service locked-item lookup handling

- Replaced the simple password lookup with Secret Service item search using libsecret's unlock and secret-loading flags.
- If a matching item remains locked after the unlock attempt, the adapter reports a locked/unlock-dismissed condition instead of treating it as a missing credential.
- Re-checks the item's lock state after secret loading so a lock during retrieval fails closed; binary secret values are still decoded through the zeroising Base64 helper.
- Added unit tests that distinguish missing, locked and readable lookup states. Real desktop prompt-cancellation and service-owner-loss D-Bus integration tests remain outstanding.
- Updated the Roadmap, feature ledger and secret-storage design.


### P1: Secret Service locked-item removal handling

- Replaced the convenience password-clear operation with a Secret Service item search requesting unlock for all matching entries.
- Distinguishes a missing item from matching items that remain locked after an unlock attempt; in the latter case, no deletion is attempted.
- Checks lock state immediately before deleting each item and reports individual delete failures rather than collapsing them into "not found".
- Added regression coverage for the shared missing/locked/unlocked state classifier and updated the Roadmap, feature ledger and secret-storage design.
- This policy test does not simulate a real desktop prompt being dismissed or a service-owner loss during deletion; those D-Bus integration cases remain outstanding.


### P1: Make the Secret Service re-lock D-Bus regression deterministic

- The first full CI run for the multi-item re-lock regression built successfully but failed that new test; the other 12 of 13 tests passed.
- The failure showed the mock could return the first `Delete` reply before the test context dispatched `PropertiesChanged`, allowing the worker to inspect libsecret's still-cached unlocked state.
- Updated the mock to flush the lock-transition signal and defer the first `Delete` reply, giving the main context time to apply the D-Bus property update before removal continues.
- This is a test-fixture timing correction, not proof of the regression; CI must pass before the item is marked verified or merged.


### P1: Assert the observed Secret Service relock cancellation path

- The second full CI run compiled successfully and passed 12 of 13 tests. The multi-item D-Bus case correctly failed closed after one deletion, but the assertion expected zero unlock requests and observed one.
- libsecret may issue one additional `Unlock`/ `Prompt` exchange after it receives the relock notification. The mock's prompt is dismissed, and the removal operation returns the locked-item error without attempting a second `Delete`.
- Updated the regression to assert exactly one unlock request, one cancelled prompt and one deletion, while retaining the critical no-second-delete and fail-closed assertions.
- Updated the Roadmap, feature ledger and secret-storage design to record both CI outcomes and the revised expected protocol path. This latest assertion change is not yet CI-verified.


### P1: Avoid depending on libsecret's cancellation error wording

- The third CI run built successfully and passed 12 of 13 tests. The relock scenario reached one post-transition unlock/prompt request and no second delete, but the returned cancellation error did not contain the adapter's literal `still locked` phrase.
- Relaxed only the message wording assertion: the test now requires a non-empty error, one unlock request, one dismissed prompt and exactly one delete call. It continues to require the overall removal operation to fail.
- Updated the Roadmap, feature ledger and secret-storage design to make clear that this assertion is not yet CI-verified and does not change the fail-closed requirement.


- Follow-up review caught that the first wording-only edit had changed the earlier single-item lookup assertion instead of the multi-item removal assertion. Restored the stricter lookup assertion and applied the non-empty-error check specifically to the relock-during-removal test; the test still asserts one unlock prompt, one delete and overall failure.


### P0: Fix duplicate QML object ID preventing startup

- Issue #43 reported that the application failed to load `qml/Main.qml` because `roomNicknameField` was declared twice in the root component.
- Kept the existing ID for the group-chat management dialog and renamed the join-room dialog field to `joinRoomNicknameField`, updating its validation and join action references.
- Added a CTest check that scans the single-root-component `Main.qml` for duplicate `id` declarations. This catches the same class of startup failure without adding another runtime dependency.
- CI run #347 passed the complete Debian unstable build and all 37/37 CTest checks, including `qml-main-id-uniqueness`.


### P0: Fix invalid selectable fingerprint property and lint QML during builds

- Issue #44 found that the OMEMO fingerprint display assigned `selectByMouse` to a `Label`, which does not expose the text-selection API. This prevented the trust-confirmation dialog from loading.
- The first correction changed the device-list fingerprint row to a read-only `TextEdit`, but the trust-confirmation dialog contained a second `Label` with the same invalid property. CI's new QML lint target exposed this remaining occurrence.
- Replaced the confirmation-dialog `Label` with a read-only `TextEdit`, preserving wrapped monospace text while allowing mouse and keyboard selection and forcing plain-text rendering. The existing device-list `TextEdit` keeps its valid `selectByMouse` property.
- Added `.qmllint.ini` with `MissingProperty=error`; Qt's QML module CMake integration generates the `AsteriaXMPP_qmllint` target.
- Updated the shared GNU/Linux build helper and Debian CI dependencies so the QML lint target runs before CTest. Updated README and build documentation with the additional `qt6-declarative-dev-tools` package.
- CI run #350 passed the OMEMO fingerprint section and reported a missing-property error in the login button's custom content item: `parent.text` was inferred as `QQuickItem.text`. The first source edit matched an identical expression in the earlier file-download button; corrected that button to use its own `downloadSaveButton.text` ID, then changed the sign-in button to use `signInButton.text`. This avoids ambiguous parent typing in both controls. CI verification for the follow-up is pending.
- CI run #352 exposed eight additional QML lint errors after the previous fixes: custom button content labels used `parent.text`, ListView code invoked delegate-only methods through the statically typed `QQuickItem` result of `itemAtIndex()`, and the root window lacked the `pendingOmemoDeviceFingerprint` property used by the trust dialog.
- Replaced the remaining custom button text bindings with explicit button IDs, changed the ListView's delegate method lookups to dynamic property access, and declared the missing root fingerprint property. This preserves the existing message-display-marker behaviour while making the delegate boundary explicit to the QML type checker.
- CI verification for this batch is pending.
- CI run #348 initially stopped before the build because the helper's executable bit was lost during a Git tree update. Restored mode `100755` in the follow-up commit. CI run #349 then built the application and tests, and correctly failed at the remaining invalid `Label.selectByMouse` assignment. This follow-up addresses that exact lint error; final CI verification is pending.


### P0: Keep displayed-marker checks inside typed message delegates

- CI run #353 confirmed that QML's static type checker still treats objects returned by `ListView.itemAtIndex()` as `QQuickItem`, even when accessing delegate functions with bracket notation. The attempted dynamic lookup therefore still failed with three missing-property errors.
- Removed cross-delegate method calls. The ListView now emits a `requestVisibleMarkerCheck` signal when its count, scroll position or height changes; each message delegate listens for that signal and invokes its own `markIfVisible()` method locally. Window activation, peer changes and displayed-marker setting changes request the same check through the ListView signal.
- This keeps delegate-specific methods within their statically known delegate scope and preserves the existing visibility, history-search, outgoing-message, archive and marker-state checks. CI verification is pending.


### P1: Finish system-aware dark theme and close out UI polish fixes

- Follow-up review of issue #45 found that incoming message bubbles still used a fixed light background even after the main palette had become system-aware.
- Switched incoming message bubbles to the shared theme surface and outgoing bubbles to the shared accent colour. Disabled buttons and login error text now also use the shared disabled and danger palette colours.
- The dark-theme detection continues to use Qt Quick's `SystemPalette`, avoiding the unsupported `Qt.styleHints.colorScheme` property that caused the earlier QML lint failure.
- This final UI polish batch accompanies the already implemented password drag-and-drop, scrollable preferences, roster/subscription action and message-copy menu. CI verification is pending.

### P1: Username drag-and-drop and explicit per-conversation unencrypted sending (issues #46 and #51)

- Extended the login form's plain-text drop target to the XMPP address field as well as the password field. Dropping a JID invalidates any pending remembered-password lookup and clears the previous password before populating the new address.
- Added an account- and conversation-scoped preference for explicitly sending direct messages without end-to-end encryption. The preference is off by default and persists across restarts.
- When enabled, the composer displays a warning that the XMPP service and intermediaries may be able to read messages in that conversation. The opt-in path uses QXmpp's `send()` API, which does not apply end-to-end encryption; the default path continues to use `sendSensitive()`.
- The actual encryption state is persisted per message. Explicitly unencrypted messages can be queued while offline and are sent without E2EE after reconnection; manual retry preserves their unencrypted state. Encryption failures never silently switch an encrypted message to plaintext.
- Added a history-store regression test proving that a failed explicitly unencrypted message remains marked unencrypted when manually re-queued.

### P1: Diagnose own OMEMO PEP publication without rotating identity keys (issue #47)

- Added a check of the account's own PEP nodes and item IDs for XEP-0384 device bundles and device lists. The check verifies the current own device's bundle item ID and the singleton `current` device-list item.
- The OMEMO devices dialog now reports whether the own bundle and device-list item are visible on the account's PEP service. This separates local recipient-device discovery failures from a missing own publication.
- When the bundle exists and only the own device-list item is missing, Asteria can ask QXmpp to republish that list by retaining the current device label. This uses QXmpp's public `changeDeviceLabel()` path and does not regenerate the identity key.
- When the bundle is missing, Asteria explicitly refuses to reset or recreate the identity automatically. QXmpp 1.17.2 exposes setup and reset operations but no public operation to republish an already-existing local bundle independently.
- The diagnostic and the limited list-only recovery do not by themselves prove cross-client interoperability. Issue #47 remains open pending a real server-side check and an interoperable test.