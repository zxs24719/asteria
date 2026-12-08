# Sensitive-data storage design

**Status: file-backed encrypted/plaintext storage core implemented; GNU/Linux account-password integration supports the system keyring, opt-in passphrase vault, passphrase rotation and verified active-account migration between the two providers; other platform adapters and OMEMO integration remain incomplete.**

## Current implementation status

- A provider-neutral `SecretStore` interface now defines set/read/remove operations.
- `FileSecretStore` implements two explicitly selected modes: a plaintext file, or a passphrase-encrypted vault.
- The encrypted format uses libsodium Argon2id (interactive work limits) and XChaCha20-Poly1305 authenticated encryption. Each rewrite uses a fresh random salt and nonce; the format header is authenticated as associated data.
- The GNU/Linux Secret Service adapter wipes its owned plaintext copy immediately after Base64 encoding and wipes the resulting encoded buffer after the libsecret store call. On read, it wipes the stored Base64 input copy and canonical re-encoding temporary after decoding. It also clears output before decoding and wipes partially decoded bytes on invalid encoding; missing or aliased output buffers are rejected after clearing the input. These checks cover Asteria-owned temporary buffers only, not the caller's original bytes or libsecret's internal copies; regression tests cover binary values, successful encoding and malformed input.

- Writes use `QSaveFile` with direct-write fallback disabled. On Unix, the file requests owner-only read/write permissions.
- Account-vault reads, writes and removals are serialised both within the process and across cooperating Asteria instances. A path-specific `QLockFile` is acquired with a five-second timeout; Qt's stale-lock handling is enabled for these short-lived operations.
- Unit tests cover binary round-tripping, replacement and removal, wrong passphrases, tamper detection, invalid headers, explicit plaintext creation and Unix file permissions. Additional regressions verify that two accounts remain isolated when sharing one encrypted vault, reads/writes against a missing vault fail without creating a file or silently selecting plaintext, truncated headers/ciphertexts are rejected with output buffers cleared, and malformed serialized payloads (truncated records, oversized lengths/counts, duplicate identifiers and trailing bytes) fail closed. A child-process crash-before-commit regression flushes partial QSaveFile replacement data, records an out-of-band marker, and exits before commit or destructor cleanup. It verifies that the prior encrypted vault remains byte-for-byte intact and readable and that later writes still succeed, without assuming a platform-specific staging-file retention behaviour.
- A GNU/Linux adapter using libsecret and the Freedesktop Secret Service API is present and is now used by the account sign-in flow when the user opts in to remembering their password. Reads, writes and deletion run through Qt Concurrent workers, keeping libsecret's synchronous calls off the Qt Quick UI thread. The system keyring is never silently replaced by a file backend.
- The login dialog remembers the last-used JID (not its password) in QSettings. Saved credentials are looked up only when the user has enabled the opt-in preference, and may be explicitly forgotten from the dialog.
- Account-password persistence is now available on GNU/Linux through the system keyring or an explicitly selected passphrase-encrypted file vault. The passphrase is requested for each operation and never stored in QSettings. The vault is not yet validated on Windows, macOS, Android or HarmonyOS NEXT, and does not store OMEMO keys.
- **Implemented (active-account migration UI):** while connected to an account with password saving opted in, the user may move that account's XMPP password between the GNU/Linux Secret Service keyring and the passphrase vault. Migration authenticates the source, refuses to overwrite a different destination value, verifies the destination by reading it back, and only then removes the source. An identical destination value is treated as a resumable prior copy; if source cleanup fails, both copies remain and the old provider stays selected until the user retries.
- **Added, awaiting CI (provider-neutral batch migration core):** `migrateSecrets()` accepts multiple account/purpose identifiers and uses two phases. It reads each source, creates any missing destination entry, reads it back and verifies the bytes; only after every destination entry is verified does it begin source cleanup. A conflict or staging/verification error leaves all source entries intact (some destination staging copies may remain and are safe to re-check on retry). If source cleanup fails part-way through, the helper returns the remaining identifiers from the failed entry onward, so a caller can retry only those entries rather than reprocessing already-removed sources. Tests cover multiple accounts and purposes, destination conflicts, partial cleanup and retry. This is a reusable core API, not yet a multi-account or multi-secret UI workflow; the current UI still migrates one active-account password.
- **Not yet implemented:** KeePassXC as a separately selectable provider (including explicit database/group selection), Android Keystore, a complete cross-platform provider-selection wizard, migration for additional accounts/secret purposes, Windows/macOS/Android/HarmonyOS builds, and OMEMO key/session integration.
- The system-keyring adapter is GNU/Linux-only. Lookup and removal keep the owning `SecretService` alive while search-result `SecretItem` objects are still in use; this is required because libsecret items hold only a weak reference to their service. A provider-loss integration regression forces an unavailable D-Bus session bus and verifies that Secret Service reads, writes and removals return errors and failed reads clear output. Saved-password lookup now searches for matching items, asks libsecret to unlock them, and checks the item's locked state before and after secret loading; a still-locked match is reported as locked or possibly cancelled rather than as a missing credential. Unit tests verify that missing, locked and readable outcomes remain distinct. Forgetting a password also searches for all matching items with unlock requested, refuses deletion while any match remains locked, and deletes each unlocked match individually while surfacing failures. A private `GTestDBus` integration suite exercises libsecret's `SearchItems`/`Unlock`/`Prompt` path. CI-verified cases cover a dismissed unlock prompt and service disconnection during search. A D-Bus regression for a collection becoming locked again during multi-item deletion passed the complete Debian unstable/QXmpp 1.17.2 CI build and Qt Test suite in PR #32. The mock flushes the `PropertiesChanged` signal and defers the first `Delete` reply so libsecret processes the new lock state. libsecret makes one unlock/prompt request after the relock; the fixture dismisses it and verifies no second `Delete` occurs. The first deletion may already have succeeded, so this path is not transactional. The adapter rechecks each item immediately before deletion, but the first deletion may already have succeeded, so the race is not transactional. This protocol-level coverage is not a substitute for live GNOME Keyring, KWallet or KeePassXC prompt testing; a GTestDBus regression emits Locked=true during `Service.GetSecrets` before returning the secret payload; this passed the complete Debian unstable/QXmpp 1.17.2 CI suite in PR #33 (run #46898219878) and verifies lookup fails and clears output. PR #34 adds a successful retrieval control and asserts the specific still-locked error to rule out unrelated mock failures. The initial PR #35 CI run found that the mock omitted libsecret's `Item.GetSecret` fallback; the fixture now models it alongside `Service.GetSecrets`. The next full run (#47023014065) built successfully but exposed three D-Bus fixture failures after earlier tests reused one GTestDBus session bus. The mock negotiates the plain Secret Service session algorithm, echoes requested session/item paths in `GetSecrets`, and gives each protocol scenario its own CTest process. The process boundary prevents GIO/libsecret session and item-proxy caches from leaking between scenarios. The latest combined run compiled the project but crashed during the positive-read test; the new isolated-process validation is pending. Live desktop prompt behaviour remains unverified. The passphrase-vault account workflow is offered on other builds as an explicit alternative, but its integrated platform behaviour has so far been validated only by GNU/Linux CI. Windows, macOS, Android and HarmonyOS NEXT still need dedicated build/runtime tests before they can be described as supported. No OMEMO secrets exist in this preview, and this store must not be mistaken for shipped end-to-end encryption.

## Multi-entry provider migration semantics

Batch migration is a staged copy-and-verify process, not a cross-provider transaction. All requested source values are read and all destination copies are verified before source cleanup begins. A destination conflict or stage/verification error leaves every source value untouched; already-staged destination copies are intentionally retained and can be checked again on retry. Source cleanup then proceeds in identifier order. If one removal fails, the helper returns the failed and not-yet-attempted identifiers so the caller can retry only that suffix. Earlier source removals are not rolled back, and the helper does not claim crash-atomicity across providers. The caller must retain the returned pending identifier list for reliable retry and must not switch the selected provider until cleanup is complete.

## Lock and idle policy

The current account-password workflow deliberately has no application-managed unlocked-vault session. For the passphrase-encrypted file vault, the user supplies the passphrase for each read, write, removal or migration operation. Asteria places it in a short-lived, zeroising operation buffer and does not save it in QSettings or retain it as an idle session. There is therefore no vault idle timer to expire: the vault is locked again as soon as an operation releases its local passphrase material.

For the GNU/Linux system keyring, collection lock state and idle timeout belong to the Secret Service provider (for example, the active desktop keyring). Asteria must not issue a global lock request merely because its own window is hidden or idle: Secret Service collections can be shared with unrelated applications, so that would exceed Asteria's authority and could interrupt their operations. Asteria instead requests unlock when needed, reports cancellation/provider errors distinctly, re-checks an item's lock state after secret retrieval and before each deletion, and fails closed without returning stale secret bytes.

This is the baseline policy for the shipped account-password paths. Per-provider configuration, explicit diagnostics and live desktop prompt tests remain follow-up work.

## Data in scope

The store will hold only secret material, separated by account and purpose. The shared `secretIdentifierForAccount()` helper derives a stable namespace from the SHA-256 digest of the trimmed bare JID and an allow-listed purpose label, so storage identifiers do not contain the full JID and two accounts cannot collide merely by using the same secret purpose:

- XMPP account passwords and any future XEP-0484 FAST tokens/credentials.
- OMEMO private identity keys, signed and one-time pre-keys, ratchet/session state and trust material.
- Other explicitly approved authentication secrets, such as room passwords, only if the user enables their retention.

Chat bodies, contact JIDs, message history, attachment files and JSON Lines exports are not part of this secret store. OMEMO secrets must never be placed in the chat-history SQLite database, QSettings, ordinary logs, crash reports or the history export format.

## Provider choices and defaults

| Platform | Available choices in the intended UI | Default / first-run behaviour |
|---|---|---|
| GNU/Linux | System keyring (Freedesktop Secret Service); KeePassXC; passphrase-encrypted vault; plaintext | System keyring by default. KeePassXC is an explicit alternative. If the Secret Service is missing or locked, report the failure and ask the user to select another provider; do not silently downgrade. |
| Microsoft Windows | KeePassXC; passphrase-encrypted vault; plaintext | Ask the user to choose passphrase encryption or plaintext at first run. KeePassXC is a separately selectable integration. |
| Android | Android Keystore; passphrase-encrypted vault; plaintext | Android Keystore by default. A generated app key is wrapped by a Keystore-protected key; availability and hardware-backed status are detected rather than assumed. |
| Apple macOS and Huawei HarmonyOS NEXT | Passphrase-encrypted vault; plaintext | Ask the user to choose one of the two modes at first run. |

The provider list describes Asteria's intended policy, not a claim that other operating systems lack credential facilities. Windows has Credential Manager and macOS has Keychain. They are intentionally not selected as defaults in this requested provider policy; a future change may add them as explicit providers.

## Integration details

### GNU/Linux system keyring

The initial `SecretServiceStore` adapter uses libsecret, which communicates through the Freedesktop Secret Service D-Bus API. This can target a desktop keyring implementation such as GNOME Keyring or KWallet, depending on the desktop session. KeePassXC also implements this service interface, but Asteria does not yet expose a separate KeePassXC selector or database/group picker.

The current adapter calls libsecret's synchronous API. Those calls may block while the service prompts the user to unlock a collection, so they must run on a worker thread and must never execute in the Qt Quick UI thread. The caller must surface service errors and cancellation. It must never copy a secret into an unencrypted settings file as a fallback.

`SecretServiceStore::availableCollections()` is a separate GNU/Linux discovery primitive. It reads `org.freedesktop.Secret.Service.Collections` with D-Bus `Properties.Get`, then calls `Properties.GetAll` on each collection object to retrieve its `Label` and `Locked` state. It returns each collection object path together with that metadata. The call is synchronous and must run on a worker thread. This does not yet select a collection for credential writes, reads or removals; the user-facing selector and collection-scoped operations remain follow-up work. The D-Bus regression advertises two collections and checks their labels and lock states; CI validation is pending.

### KeePassXC

On GNU/Linux, KeePassXC can expose a selected database/group through its Freedesktop Secret Service implementation. The integration should use the same Secret Service protocol as the system-keyring backend, while clearly identifying the active KeePassXC collection/database to the user.

On Windows, use the supported keepassxc-cli integration against a user-selected KDBX database. The database unlock secret and stored credential values must not be placed in process arguments, environment variables, temporary files or application logs. Use a carefully tested stdin-based interaction and clearly handle a locked database, missing CLI, cancellation, duplicate entries and database write failures. Never claim Windows support until the real Windows CLI workflow is covered by CI/manual tests.

### Android Keystore

Generate a random application vault key and protect it with a key stored in Android Keystore. Prefer a non-exportable key and the strongest protection supported by the device. The app must handle unavailable, invalidated or user-authentication-required keys explicitly. Do not write the raw vault key to SharedPreferences, QSettings or ordinary app files.

### Passphrase-encrypted vault

Use a well-reviewed library rather than designing cryptographic primitives. The current implementation plan is libsodium: Argon2id for password-based key derivation and XChaCha20-Poly1305 for authenticated encryption. Each vault needs a random salt and nonce, a versioned header with bounded KDF parameters, authenticated metadata/context, atomic writes and a documented password-change/migration path. Never store the passphrase or derived key. Wrong passwords, tampering, truncation and unsupported format versions must fail closed.

The KDF parameters must be calibrated for target devices and checked against safe upper bounds before allocating memory. Secret buffers should be kept short-lived and cleared with the library's secure zeroisation primitives where possible. The vault format must be versioned to permit future algorithm upgrades.
- The Preferences UI supports changing an existing vault passphrase. The current passphrase is verified before any write; all entries are re-encrypted using fresh salt and nonce values and committed atomically. An incorrect current passphrase, invalid replacement or failed atomic write leaves the original vault intact. This rotates the vault passphrase only; it does not migrate data between providers.

### Explicit plaintext mode

Plaintext is an intentional compatibility choice, not an automatic fallback and not secure storage. The UI must identify it as unencrypted and require explicit confirmation. Store files should still use restrictive owner-only permissions/ACLs where the platform allows, but the UI and documentation must never imply that filesystem permissions make plaintext equivalent to encryption.

## Security invariants

1. No provider is silently changed when it is missing, locked or unavailable.
2. No secret is logged, included in telemetry, saved in normal application settings, chat history, diagnostic bundles or history exports.
3. Providers are account-scoped and purpose-scoped; one account cannot read another account's entries by identifier collision.
4. All writes are atomic where the backend permits it. Failed writes must not destroy the last known-good value.
   - **Crash-before-commit regression covered:** abrupt child-process exit with an uncommitted partial QSaveFile replacement leaves the previous vault intact; the test then reads the old secret and successfully commits a later update.
5. **Implemented for GNU/Linux active-account password migration:** read the source, refuse a conflicting destination, write and verify the destination, then remove the source. If cleanup fails, retain both copies and keep the previous provider selected.
6. Unlock, lock, cancellation and authentication errors are visible. An unavailable secure provider fails closed.
7. E2EE must never be reported as enabled until OMEMO has its own interoperability, persistence, trust and downgrade-resistance exit criteria satisfied.

## Implementation order

1. **Implemented (initial core):** provider-neutral set/read/remove API and a versioned file-backed implementation.
2. Implement and test GNU/Linux Secret Service support, including KeePassXC's exposed collection.
3. **Partially implemented:** libsodium Argon2id/XChaCha20-Poly1305 encrypted file vault and explicit plaintext file mode. The encrypted mode is selectable for GNU/Linux account-password persistence; the plaintext mode remains core-only and is not exposed in the application. The current CI coverage is GNU/Linux only; Windows, macOS, Android and HarmonyOS builds still need validation.
4. Implement Windows KeePassXC CLI integration without secret-bearing command-line arguments.
5. Implement Android Keystore wrapping and validate lock/invalidation behaviour on real devices.
6. **Implemented for the current GNU/Linux account-password workflow:** Preferences exposes the Secret Service keyring, passphrase vault and disabled choices; the passphrase vault supports save/load/forget and passphrase rotation. The passphrase is supplied per operation and never persisted, so no app-managed idle-unlocked vault session exists to expire. Secret Service collection locking/idle policy remains under the desktop keyring's control; Asteria does not lock a shared collection on window idle. Provider-specific UX, migration beyond the active account password and platform-specific tests remain outstanding.
7. Only then persist account credentials and begin durable OMEMO key/session integration.

Asteria currently persists account passwords on GNU/Linux only, after explicit user opt-in, through the system keyring or passphrase-encrypted vault. The vault is not yet verified on other platforms. OMEMO material remains non-persistent. Do not use its current SQLite history database as a substitute.

## References

- [Freedesktop Secret Service API](https://specifications.freedesktop.org/secret-service/latest/)
- [KeePassXC Secret Service implementation](https://github.com/keepassxreboot/keepassxc/tree/develop/src/fdosecrets)
- [KeePassXC User Guide](https://keepassxc.org/docs/KeePassXC_UserGuide)
- [libsodium documentation](https://doc.libsodium.org/)
- [Android Keystore system](https://developer.android.com/privacy-and-security/keystore)
