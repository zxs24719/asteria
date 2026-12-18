# Asteria Roadmap

**Last reviewed: 2026-12-13**

Asteria's long-term goal is to become a capable, privacy-respecting, free-software XMPP client across GNU/Linux, Microsoft Windows, Apple macOS, Android and Huawei HarmonyOS NEXT. The ambition is broad enough to make Asteria a practical alternative to clients such as Gajim, Dino, Kaidan, Psi+, Conversations, monocles and Cheogram. This is a direction, not a claim that Asteria currently matches their feature sets.

The roadmap is ordered by the priorities set for the project. It is milestone-based rather than date-based: a phase advances when its exit criteria are met, not because a calendar date has passed.

## Roadmap at a glance

```mermaid
flowchart TD
    A["Current preview foundation<br/>Qt Quick + QXmpp<br/>basic DM, MUC, file sharing"] --> P1["P1 · Secure one-to-one messaging"]
    P1 --> DM["Reliable text chat<br/>presence, multi-resource, local history,<br/>MAM/RSM pagination and recovery"]
    DM --> SEC["Sensitive-data storage<br/>credential providers, encrypted vault,<br/>explicit plaintext choice"]
    SEC --> OM["OMEMO 2<br/>durable key/session storage,<br/>device lists, trust and verification"]
    OM --> P2["P2 · Reliable notifications"]
    P2 --> PUSH["XEP-0357 interoperability study<br/>Deferred: exploratory until the standard<br/>and deployment ecosystem mature"]
    PUSH --> DESK["Desktop background sessions<br/>native OS notifications, reconnect,<br/>privacy controls and delivery tests"]
    DESK --> P3["P3 · Account registration"]
    P3 --> REG["XEP-0077 in-band registration<br/>server discovery, forms, errors<br/>and account lifecycle"]
    REG --> EXPAND["Broader XMPP client capabilities"]
    EXPAND --> CHAT["Messaging UX<br/>reactions, replies, corrections,<br/>displayed markers and blocking"]
    EXPAND --> SOCIAL["Presence and social features<br/>location, mood, activity, avatars<br/>and currently-playing music"]
    EXPAND --> GROUP["Advanced group communication<br/>MUC administration, MIX,<br/>bookmarks and moderation"]
    EXPAND --> MEDIA["Files and real-time media<br/>richer file sharing, Jingle,<br/>voice and video"]
    EXPAND --> CRYPTO["Additional encryption interoperability<br/>OpenPGP profiles and legacy OTR study"]
    CHAT --> QUALITY["Cross-platform parity, accessibility,<br/>localisation and interoperability"]
    SOCIAL --> QUALITY
    GROUP --> QUALITY
    MEDIA --> QUALITY
    CRYPTO --> QUALITY
```

## Priority 1: dependable one-to-one text messaging and OMEMO

This is the first release-quality gate. Sending a message is already possible, but the current preview is not yet a secure everyday messenger.

### 1A. Finish the direct-message foundation

- Basic outgoing state tracking and durable direct-message queuing are implemented: offline direct messages are stored locally and sent after reconnect; in-flight sends are recovered as queued after a restart. Failed direct messages can be manually re-queued from the conversation while preserving their body, OOB URL and stable message ID. Typed QXmpp send errors distinguish temporary connection failures (`SocketWriteError` / `Disconnected`), encryption failures requiring attention, and unclassified failures. Temporary connection failures now receive at most four automatic retries with 2/5/15/30-second backoff; the timer pauses only when Qt explicitly reports `Disconnected` and resumes after a reachability change. `Unknown` reachability does not block retries. The retry counter is session-local and is cleared on account change or process restart; after restart, in-flight messages are recovered as queued and may be sent on the next successful connection. After the automatic retry limit, deliberate manual retry remains available. Automatic reconnection can be enabled/disabled in Preferences (default on, persisted and applied to the next account connection); a manual disconnect remains deliberate. Network-change-aware bounded retry is now implemented; server-side delivery guarantees and multi-resource interoperability remain outstanding.
- Basic Presence and subscription workflows are implemented: per-resource contact states and priorities, an aggregate contact indicator, own availability controls, outgoing subscribe requests, and manual accept/refuse of incoming requests. Multi-resource interoperability against independent clients/servers, moved-account verification and richer subscription lifecycle handling remain outstanding.
- Message Carbons (XEP-0280) are handled by QXmpp's Carbon Manager: supported carbons are negotiated and routed by QXmpp, and Asteria exposes whether the manager is enabled. Independent multi-resource interoperability tests remain outstanding.
- Client metadata is explicitly configured as Asteria for XEP-0030 discovery and XEP-0092 software-version replies. The project version is reported; operating-system name/version disclosure is off by default and user-controlled. Protocol-level interoperability checks remain outstanding.
- Delivery receipts (XEP-0184) are implemented as a basic direct-message workflow. XEP-0333 Displayed Markers now has a basic direct-message workflow: outgoing direct messages request markers, and when the user explicitly enables the preference (off by default), Asteria sends one marker for the newest eligible incoming message actually visible in the active foreground conversation. A received marker advances the displayed state through the referenced outgoing message. MUC markers, thread handling, broader accessibility work and independent-client interoperability tests remain outstanding.
- SQLite-backed per-account/per-conversation local history is implemented at a basic level: the latest 500 saved messages are restored when a conversation is selected, and incoming, outgoing and MAM messages are cached. Schema v4 persists remote displayed state, whether this client has already sent a marker, the referenced wire stanza ID and bounded direct-message send-failure details; v1/v2/v3 migrations are covered. Local search supports both the selected direct conversation and an account-scoped search across roster direct conversations, checks message bodies and shared links, returns up to the newest 200 matches and identifies each result's conversation. Group chats and contacts absent from the current roster are deliberately excluded from account-wide search. Configurable 30/90/365-day retention, manual versioned JSON Lines export and same-account JSON Lines merge import are implemented. Import validates the complete file and runs transactionally; duplicate messages are skipped and pending outgoing records are restored as failed so they cannot be silently resent. Opt-in weekly scheduled JSON Lines backups are implemented: the user chooses a local directory, export runs off the UI thread while the account is connected, and the eight newest backups per account are retained. These are plaintext exports; full database encryption and full database-file restore remain outstanding.
- Use QXmpp's modern asynchronous MAM retrieval API with XEP-0059 Result Set Management pagination. The current implementation loads 50-result pages with per-conversation cursors, supports inclusive UTC start/end date filters that persist across pages, ignores stale responses after account/conversation changes, and merges pages chronologically without duplicate messages. Retrieved messages are cached in the local SQLite store; complete history synchronisation remains separate work.
- Basic full-context navigation from local search results is implemented: selecting a result loads up to 25 messages before and after the hit from SQLite, centres the hit in the conversation view and offers a return to recent history. Keyboard navigation, RTL validation, richer empty/error/loading states and formal accessibility testing remain outstanding.

**Exit criteria:** normal direct conversations survive application restarts; reconnect and multi-resource behaviour are tested; MAM can retrieve multiple pages without duplicates; at least two independent XMPP server implementations are covered by interoperability tests.

### 1B. Build a common sensitive-data storage layer

This is a prerequisite for OMEMO and future remembered-account sign-in. Account passwords, XMPP FAST credentials, OMEMO private identity keys, pre-keys, sessions and trust material must use this store; message history must remain a separate data class.

- **Implemented (non-Secret Service first-run provider choice):** platforms without Secret Service no longer silently settle on `disabled`. A modal first-run prompt asks the user to choose the passphrase-encrypted vault or no password persistence. Password saving remains a separate opt-in. Plaintext is deliberately not offered in this prompt; a dedicated warning/confirmation flow and platform tests would be required before exposing it.
- **Account-password integration (GNU/Linux CI verified, opt-in):** users can choose the desktop Freedesktop Secret Service keyring or a passphrase-encrypted local vault. Keyring and vault lookup, write and removal run in Qt Concurrent workers. The vault uses the existing versioned libsodium Argon2id/XChaCha20-Poly1305 format; its passphrase is requested for each operation and never written to QSettings. The file-backed vault is offered on other builds as an explicit alternative, but those platforms have not yet been validated. The JID is saved separately as non-secret account metadata. This is not a blanket remember-by-default policy: users must explicitly enable password saving.
- GNU/Linux system keyring remains the default secure storage backend. The passphrase vault is now a selectable alternative. **Implemented and CI-verified (Secret Service collection discovery):** `SecretServiceStore::availableCollections()` enumerates the service's collection object paths and retrieves each collection's label and locked state through D-Bus `Properties.Get` / `GetAll`. The two-collection integration case passed in PR #39's full Debian unstable/QXmpp 1.17.2 CI run #47970507943 (18/18 CTest targets). This discovery API is now complemented by a provider-level selected-collection path: a `SecretServiceStore` constructed with a collection object path routes writes to that collection and scopes reads/removals with `secret_collection_search_sync()`. The D-Bus-path constructor is currently part of libsecret's unstable API and is explicitly enabled only inside `SecretServiceStore.cpp`; the default constructor resolves the `default` alias for backward compatibility. Reads and removals unlock a locked selected collection before loading its `Items` property, then fail closed if the prompt is dismissed or the collection locks again during loading/search. An unavailable explicit path does not fall back to the default collection. D-Bus regressions cover same-identifier read/write/removal across two collections, a missing selected path, dismissed collection-unlock prompts, and successful collection unlock followed by reloading the now-visible Items list; all 24 CTest targets passed in PR #40's Debian unstable/QXmpp 1.17.2 CI run #48553324769. The selected collection is now exposed in Preferences; the picker refreshes its collection list asynchronously, preserves an unavailable saved path instead of falling back, and passes the chosen path through account-password load/save/forget and provider migration. The Preferences integration passed the main-branch Debian unstable/QXmpp 1.17.2 workflow run #48572627056 (24/24 CTest targets) for commit `4d6f2ecfe75a70b4bc77a59ebbfcaaf9937221a1`. Live desktop prompt UX remains unverified.
- **Partially implemented (GNU/Linux KeePassXC through Secret Service):** KeePassXC databases are selectable through the existing Secret Service collection picker when KeePassXC exposes them on D-Bus. KeePassXC presents one collection per open database; the user selects the database in Asteria and configures the exposed group in KeePassXC itself. Asteria deliberately reuses `SecretServiceStore` rather than introducing a duplicate protocol backend. The generic collection-scoped D-Bus tests cover read/write/removal isolation, but live KeePassXC testing (including database lock, close/reopen and prompt behaviour) remains outstanding. GNOME Keyring and KWallet use the same Secret Service path; broader live desktop diagnostics still need validation.
- Microsoft Windows: provide an explicit KeePassXC integration. The current first-run UI asks the user to choose a passphrase-encrypted vault or not to save passwords. KeePassXC CLI integration and any separately consented plaintext option remain unimplemented; do not silently pick either.
- Android Keystore is the intended protected-key backend, but it is not implemented. Until that integration exists, Android builds expose the passphrase-encrypted vault or no password persistence rather than claiming a Keystore-backed default. The future integration must respect device lock/authentication state and hardware capabilities.
- **Implemented (file-backed core):** a provider-neutral `SecretStore` interface and `FileSecretStore` with explicit plaintext and passphrase-encrypted modes. The encrypted format uses libsodium Argon2id with interactive work limits and XChaCha20-Poly1305; it authenticates its versioned header, uses fresh salt/nonce values for each rewrite and writes atomically. Unit tests cover round trips, updates/removal, wrong passphrases, ciphertext tampering, malformed headers, explicit plaintext creation and Unix file permissions. Cross-platform builds and application integration are not yet verified.
- **Partially implemented (provider selection in Preferences):** GNU/Linux exposes the Secret Service adapter (including KeePassXC databases exposed as collections) and passphrase vault; builds without Secret Service expose the passphrase vault or no-save choice. Windows KeePassXC CLI integration, Android Keystore, explicit plaintext consent and platform-specific validation remain outstanding.
- On Windows, KeePassXC CLI integration remains future work and must not put database passwords or secret values in process arguments, environment variables or temporary files. On GNU/Linux, select an exposed KeePassXC database from the Secret Service collection picker; configure the exposed group in KeePassXC.
- Current first-run behaviour: GNU/Linux keeps the Secret Service default. Builds without Secret Service ask the user to choose the passphrase vault or no password persistence. Windows KeePassXC CLI, Android Keystore and an explicitly confirmed plaintext mode are still planned work; the current UI does not present plaintext as a quick choice.
- A missing, locked or unavailable secure provider must fail closed and explain the issue. Never fall back silently to plaintext. Plaintext is available only after explicit consent.
- **Implemented (file-vault concurrency):** in-process vault calls are serialised by a mutex, and a path-specific `QLockFile` serialises reads, writes and removals across cooperating Asteria processes. Lock acquisition has a five-second timeout; tests cover competing access, lock release and independent vault paths. This does not protect against unrelated programs that edit the vault without using the same lock protocol.
- **Implemented (vault passphrase rotation):** Preferences can change the passphrase of an existing encrypted vault. The current passphrase must unlock it; the new passphrase is confirmed and must contain at least 12 bytes. All entries are re-encrypted with fresh salt/nonce values and an atomic file replacement. Wrong current passphrases, mismatched confirmations and invalid new passphrases leave the existing vault unchanged. This is not provider migration.
- **Implemented (verified provider migration, GNU/Linux known accounts):** while connected and password saving is explicitly enabled, users can migrate saved account passwords for known JIDs between the Secret Service collection and passphrase vault. The migration probes and skips accounts with no saved source password, stages and verifies all destination copies before any source deletion, refuses conflicting destination values, and updates the active provider only after complete source cleanup. A partial source cleanup can leave already-migrated destination copies beside the old provider; the operation reports the pending suffix and must be retried before switching provider.
- **Implemented and CI-verified (provider-neutral batch migration core and known-account Preferences workflow; run #50081988119):** `migrateSecrets()` stages and reads back every requested destination entry before removing any source entry. It rejects duplicate/blank identifiers and conflicting destination values without overwriting them; partial source cleanup returns the remaining suffix for retry. Preferences now migrates saved XMPP account passwords for known accounts, defined as the most recently used account plus distinct account JIDs in local message history. Candidate identifiers are probed first so accounts without a saved source password are skipped, while locked providers, unlock errors and other backend failures abort. Destination entries are verified before source cleanup, and the active provider changes only after complete success. The interface exposes only the number of known accounts, not the JID list. This cannot discover a saved credential for an account that has neither appeared in local history nor been used as the last account.
- **Implemented (file-vault account-isolation regressions):** tests place two accounts' password identifiers in the same encrypted vault and verify that each identifier retrieves only its own value; identifiers are derived from account JIDs without embedding the JID itself. Missing-vault reads and writes are also tested to fail closed without creating a new file or falling back to plaintext.
- **Implemented (truncated-vault corruption regressions):** tests reject files truncated before the fixed header and encrypted payloads truncated before authentication can succeed. Failed reads clear caller output, and the original valid vault remains readable and unchanged.
- **Implemented (malformed-payload regressions):** the plaintext format parser is tested against truncated record bodies, identifiers longer than the format bound, entry counts above the limit, duplicate identifiers and unexpected trailing bytes. Each case is rejected, leaves the caller's output buffer empty and preserves the damaged input file for diagnosis.
- **Implemented (interrupted atomic-write regression):** a separate test process writes and flushes only a partial QSaveFile replacement, records an out-of-band marker, then exits via `std::_Exit()` before commit or destructor cleanup. The test verifies that the child reached the partial-write/flush point, the last committed encrypted vault remains byte-for-byte unchanged and readable, and a subsequent normal write succeeds. It deliberately does not depend on whether Qt retains or removes its temporary staging file. This covers process termination before atomic commit; it is not a claim about storage-device failure or power-loss durability.
- **Implemented (GNU/Linux Secret Service session-bus outage regression):** a dedicated integration test redirects the test process to a nonexistent session-bus socket and verifies that keyring reads, writes and removals all fail with an explicit provider error. Failed reads clear caller output and are not misreported as a missing credential, preserving the controller's fail-closed distinction. This covers an unavailable session bus; it does not simulate a running bus with a locked collection, user cancellation or the service disappearing mid-request.
- **Implemented and CI-verified (Secret Service item-level retrieval and locked-item classification):** account-password lookup uses libsecret's item-search API with `SECRET_SEARCH_UNLOCK` and then loads only the selected item through `Item.GetSecret`; it does not use the bulk `SECRET_SEARCH_LOAD_SECRETS` path. If an item remains locked after the unlock attempt, Asteria reports a locked/unlock-dismissed condition instead of misreporting a missing credential; it re-checks lock state after secret loading and does not expose data if a lock transition is observed. Unit tests keep missing, locked and readable outcomes distinct. Prompt cancellation, service-owner loss and a lock transition during `Item.GetSecret` have protocol-level D-Bus coverage. The complete suite passed in PR #39's Debian unstable/QXmpp 1.17.2 CI run #47970507943 (18/18 CTest targets). Live desktop prompt behaviour remains unverified.
- **Implemented (Secret Service locked-item removal handling):** forgetting a saved password searches all matching items with unlock requested, distinguishes no match from a match that remains locked, checks lock state before each deletion and propagates per-item failures. It refuses to begin deletion when any match is locked during initial preflight. Policy tests cover missing, locked and unlocked matches. A GTestDBus regression now re-locks one of two matching items while the first deletion is in flight; after PropertiesChanged is processed, libsecret requests one unlock/prompt exchange, which the fixture dismisses, and Asteria stops before issuing a second Delete. The complete Debian unstable/QXmpp 1.17.2 CI build and Qt Test suite passed in PR #32. The first deletion may already have succeeded, so this is fail-closed best effort, not an all-or-nothing transaction.
- **Implemented (Secret Service decode-buffer zeroisation):** Base64 decoding now wipes the original encoded input and canonical re-encoding temporary after use, and wipes both any previous output and partially decoded bytes before returning a malformed-entry error. The helper also rejects aliased input/output buffers and clears the input when no output buffer is supplied, rather than accidentally treating the cleared input as a valid empty secret. Regression coverage verifies binary round-tripping, malformed input, unavailable output and alias rejection.
- **Implemented and CI-verified (Secret Service object/service lifetime):** lookup and removal retain a strong SecretService reference for as long as returned SecretItem objects are inspected, loaded or deleted. This is required because SecretItem keeps a weak reference to its owning service; allowing that owner to expire after search can make a subsequent load/delete call fail. The fix and unlocked removal path passed the full D-Bus regression suite in PR #32.
- **Implemented (Secret Service D-Bus cancellation, owner-loss and removal lock-transition regressions):** a private GTestDBus mock exercises libsecret's SearchItems/Unlock/Prompt flow, verifies a dismissed unlock prompt remains fail-closed, and confirms service disconnection during search becomes a provider error. It also simulates one of two matching items becoming locked while the first Delete is pending, verifies the re-unlock prompt is cancelled and confirms no second Delete is issued. All these cases passed the complete Debian unstable/QXmpp 1.17.2 CI build and Qt Test suite for PR #32. A D-Bus regression now emits `PropertiesChanged(Locked=true)` during the selected item's `Item.GetSecret` call and verifies lookup fails closed and clears output. This and the single-item retrieval path passed PR #39's full Debian unstable/QXmpp 1.17.2 CI run #47970507943 (18/18 CTest targets). Lookup no longer requests `SECRET_SEARCH_LOAD_SECRETS`, avoiding libsecret's bulk `Service.GetSecrets` path when Asteria needs only one credential. This is protocol-level coverage, not a substitute for live GNOME Keyring, KWallet or KeePassXC desktop testing.
- **Implemented (Secret Service write-buffer zeroisation):** before storage, the adapter creates an owned temporary copy of the caller-provided secret bytes, Base64-encodes it and wipes that plaintext copy before entering libsecret; the encoded buffer is wiped immediately after the synchronous store call. Tests cover binary data and confirm that the input copy is cleared, including the no-output and aliased-output failure paths. This covers Asteria-owned temporary buffers only, not the caller's original data or libsecret's internal copies.

- Still provide a broader lock/idle policy, live desktop keyring prompt validation, migration for accounts not discoverable from local history/last-used metadata and for additional secret purposes, plus non-GNU/Linux providers. Continue auditing all secret-buffer lifetimes, and never emit secret material to logs, crash reports, history or JSONL exports.

- **Implemented (credential-input lifecycle cleanup):** account sign-in, credential migration and vault-passphrase rotation dialogs clear their password/passphrase fields when closed, including cancellation. This is best-effort UI clearing; Qt/QML does not guarantee zeroisation of every internal or copied string.
- **Implemented (remembered-password account-switch isolation):** each asynchronous lookup has a request epoch, and results are discarded when superseded or invalidated by closing sign-in, changing provider/collection, disabling password saving, forgetting the password or editing the account JID. Editing the JID also clears the existing password field so a previous account's password cannot be submitted for the newly selected account. Temporary C++ result strings are wiped after signal delivery, on stale-result discard and when the result object is destroyed. This is best-effort clearing of Asteria-owned `QString` buffers; it does not cancel an already-running backend operation or guarantee zeroisation of Qt/QML copies and allocator memory.

**Exit criteria:** each selectable provider has a real end-to-end implementation and platform test; the selected provider and default match the documented policy; secrets survive restart only through the chosen backend; provider failure never silently downgrades; independent security review is complete. The GNU/Linux keyring and file-vault integration are covered by current CI; the platform-neutral file-vault path has not yet been validated on Windows, macOS, Android or HarmonyOS NEXT. Android Keystore, Windows KeePassXC CLI, live KeePassXC desktop interoperability and OMEMO secret persistence are not complete.

**Platform note:** Windows provides Credential Manager and macOS provides Keychain, despite these not being part of the requested provider/default policy. The current plan follows the explicitly requested KeePassXC / passphrase / plaintext choices rather than claiming those native facilities do not exist. See [Secret storage design](SECRET-STORAGE.md).

### 1C. Implement OMEMO 2 as a real end-to-end encryption system

OMEMO is the primary encryption priority. Implement the current XEP-0384 profile rather than presenting TLS as end-to-end security.

- Enable and integrate QXmpp's OMEMO implementation and its required trust manager.
- Build durable OMEMO and trust storage. Private identity keys, signed pre-keys, one-time pre-keys, sessions and trust decisions must not be written as plaintext.
- Protect the storage key with an appropriate platform credential facility. If secure key storage is unavailable or locked, fail closed; never silently fall back to plaintext.
- Device-list discovery, device labels, session creation, stale-device handling and multi-device encryption.
- A comprehensible device and trust UI: show new or changed devices, let users verify fingerprints/identities through supported mechanisms, and distinguish undecided, trusted, distrusted and authenticated keys.
- Make encryption state visible per conversation and message. Do not silently downgrade an encrypted conversation to plaintext. Explain when a recipient device cannot be reached or trusted.
- Test encrypted direct messages, multiple devices, session resets, device removal, reconnects, archived messages and mixed-capability contacts.

**Exit criteria:** encrypted direct messages work across independent implementations; persistent keys and trust decisions survive restart; device changes are visible; failure paths do not silently send plaintext; security review and regression tests pass. No E2EE claim is made before this gate is met.

**Standards note:** XEP-0384 is currently Experimental (version 0.9.1, 2026-04-06). Track the profile revision explicitly and re-check compatibility before each release.

## Priority 2: reliable notifications

Notifications must be dependable, privacy-conscious and honest about whether the app is connected. This is a separate system from message encryption and should not weaken the first priority.

### 2A. XMPP push interoperability

- Track XEP-0357 support discovery, enabling/disabling, notification filtering, per-device registration state and safe removal of stale registrations.
- Avoid leaking message bodies, sender identities, group names or sensitive metadata in notification payloads unless the user explicitly chooses that policy.
- Test service discovery, reconnects, multiple devices, account removal and notification disablement against real server implementations.
- Treat the current XEP-0357 document as exploratory only while it remains Deferred. Do not describe it as a production-ready stable standard.

### 2B. Desktop background operation

- A user-controlled background session that remains connected when the main window is closed or hidden.
- Native desktop notification integration, per-account controls, quiet hours, notification grouping and privacy modes.
- Reliable reconnect, network-change handling, suspend/resume behaviour and bounded resource use.
- A visible indicator and a simple way to pause or fully exit background operation.

**Exit criteria:** desktop notifications are tested on GNU/Linux, Windows and macOS; duplicate and stale notifications are handled; users can disable background activity and remove all push registrations.

Mobile notification-provider choices are deliberately not specified in this XEP roadmap because no corresponding XMPP-standard binding has been identified. See [Notification standards and platform boundary](NOTIFICATION-STANDARDS.md).

## Priority 3: account registration

Implement account creation as an optional workflow, respecting the server operator's policy.

- XEP-0077 In-Band Registration: discover whether registration is offered before presenting the form.
- Render server-provided registration fields and data forms instead of assuming every server asks for the same username/password fields.
- Handle CAPTCHA or other registration challenges where the server supports the relevant extension.
- Give clear outcomes for closed registration, duplicate names, invalid fields, rate limits, server errors and interrupted registration.
- Provide password change and account removal only when the server advertises and permits those operations.
- Never imply that Asteria can create an account on a server that has disabled public registration.

**Exit criteria:** registration works against multiple independent servers, including servers that deny public registration and servers that request additional fields.

## Broader XMPP capability programme

Once the three priorities above have release-quality implementations, expand capability by capability. The following list is a target portfolio, not a promise that every extension is already implemented or equally mature.

| Capability area | Target protocols and features | Notes |
|---|---|---|
| Message interaction | XEP-0444 reactions, XEP-0308 corrections, XEP-0333 displayed markers, XEP-0461 replies, XEP-0382 spoilers, XEP-0191 blocking | Negotiate support and preserve behaviour with clients that do not implement each feature. |
| Presence and social data | XEP-0163 PEP, XEP-0107 mood, XEP-0108 activity, XEP-0118 tune, XEP-0084 avatars | Users decide what is published and to whom. |
| Location | XEP-0080 user location | Explicit per-share consent, precision controls, expiry and a clear stop-sharing action are required. |
| Files | XEP-0363 HTTP upload, XEP-0066 OOB data and appropriate file-sharing profiles | Add richer metadata, previews and safe handling without implying that server-mediated uploads are E2EE. |
| Group communication | XEP-0045 advanced MUC administration, XEP-0402 bookmarks, XEP-0369 MIX | Roles, affiliations, configuration, moderation and migration need careful UX. |
| Real-time media | XEP-0166 Jingle and supported transport/media profiles | Requires a maintainable free-software media backend, codec policy, permissions and platform testing. |
| Additional encryption | XEP-0373/XEP-0374 OpenPGP profiles; OTR compatibility research | These standards have maturity and security limitations described in the XEP matrix. OMEMO remains the first encryption priority. |
| Service and account management | XEP-0030 discovery, XEP-0077 registration, PubSub and bookmarks | Expose useful, permission-aware user workflows instead of a raw protocol browser. |

## Cross-platform and product-quality work

These requirements apply throughout the roadmap, not just at the end:

- Build and test on GNU/Linux, Microsoft Windows, Apple macOS, Android and HarmonyOS NEXT. A Debian-only green build is not evidence of five-platform compatibility.
- Keep the Qt Quick/C++ core portable. Isolate platform-specific code behind small, optional adapters; proprietary SDKs must not become mandatory dependencies of the free-software core.
- Use structured GitHub Issue Forms for bugs, feature requests, XMPP interoperability reports and platform/build failures. Templates collect actionable reproduction context and testable acceptance criteria while warning contributors not to publish secrets or private chat data.
- Test accessibility, keyboard navigation, screen readers, high-contrast modes, touch layouts, RTL scripts and low-bandwidth/restricted-network conditions.
- Keep British English (en_GB) as the default source language. Build a real translation workflow targeting at least 200 language/locales, with reviewed translations, plural rules, fallback behaviour and RTL checks. A locale identifier in a selector is not a translation.
- Provide import/export, interoperable data formats, migration paths and clear diagnostics.
- Maintain protocol interoperability tests and publish an accurate XEP support matrix. Compare with Gajim, Dino, Kaidan, Psi+, Conversations, monocles and Cheogram by named feature and tested version; do not claim generic feature parity.

## Definition of done

A feature is not complete merely because a QXmpp manager exists or a stanza can be sent.

1. The XEP revision, status, dependencies and interoperability expectations are recorded.
2. Capability discovery and negotiation are correct.
3. The complete user workflow exists, including permissions, errors, cancellation and accessibility.
4. Automated tests cover parsing, state transitions and failure cases.
5. Interoperability is tested against at least two independent implementations where practical.
6. Security and privacy implications are documented and reviewed.
7. Relevant target platforms build and pass tests.
8. README, feature status and XEP matrix describe the shipped behaviour accurately.

## Current baseline

As of 2026-12-01, the main branch has a usable preview foundation: direct text messaging, roster retrieval, basic XEP-0184 delivery receipts, opt-in direct-message XEP-0333 displayed markers, QXmpp-managed XEP-0280 Carbons negotiation, paginated XEP-0313 MAM retrieval with XEP-0059 cursors and inclusive UTC date filters, local history search, MUC join/leave and room management, mediated MUC invitations and public MUC room discovery, plus basic XEP-0363 upload and bounded HTTPS file download.

OMEMO device/key management, live KeePassXC desktop interoperability and Windows KeePassXC CLI, Android Keystore, cross-platform file-vault validation, migration for credentials outside the known-account set and purposes beyond XMPP passwords, full database restore and database encryption, server-side MAM search, account registration, push notification delivery, multi-account chat support, voice/video and five-platform CI are not complete. Version 1 same-account JSON Lines merge import and opt-in scheduled local-history backups are implemented. Standardised GitHub issue forms now cover bugs, feature requests, protocol interoperability and build/platform reports. The provider-neutral secret-store API, local file-backed encrypted/plaintext implementations, GNU/Linux Secret Service integration and selectable passphrase-encrypted account-password vault are present. The vault is requested for each operation; its passphrase is never saved. Password persistence remains unverified on Windows, macOS, Android and HarmonyOS NEXT, and OMEMO material is not stored. Basic local-history retention, manual JSON Lines export and same-account JSON Lines merge import are now implemented. Search-result context navigation is now implemented at a basic level; it is a bounded local-history view, not a complete archive browser. Client metadata is configured as Asteria, with OS disclosure disabled by default. QXmpp's modern MAM API attempts decryption when a suitable E2EE handler is configured, but Asteria does not yet integrate OMEMO. Consult [Feature status](FEATURES.md), the [secret storage design](SECRET-STORAGE.md) and the [XEP matrix](XEP-MATRIX.md) for the implementation ledger.
