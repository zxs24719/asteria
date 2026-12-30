# Asteria XMPP

**An Almost 100% vibed XMPP client for GNU/Linux, Microsoft Windows, Apple macOS, Android and Huawei HarmonyOS NEXT.**

Asteria is a Qt Quick / C++20 XMPP client built around QXmpp. Its long-term ambition is to become a powerful, accessible and privacy-respecting free-software client that can serve as an alternative to Gajim, Dino, Kaidan, Psi+, Conversations, monocles, Cheogram and other XMPP clients. This is an ambition, not a claim of present-day feature parity.

> **Development status: early preview.** The main branch has working foundations for direct text messaging, delivery receipts, basic MAM retrieval, multi-user chat management and HTTP file sharing. A GNU/Linux OMEMO runtime, recipient-device readiness gate, encrypted local record/trust storage, manual identity-key trust controls, incoming decryption-failure handling and durable per-message encryption state are implemented. Direct-chat corrections and replies use the fail-closed OMEMO send path. The XEP-0461 reply and SQLite schema-v7 changes passed the QXmpp 1.17.2 build, Asteria build and complete CTest suite in workflow #50590817502. Independent-client interoperability and security review remain outstanding; this is not yet a production-ready or security-reviewed E2EE client.

## Current implementation

- Qt Quick interface with a responsive desktop / narrow-screen layout.
- British English (en_GB) as the initial UI language.
- XMPP account sign-in and roster retrieval through QXmpp.
- Public XMPP identity is configured as **Asteria** with the project version; software-version replies omit the operating system by default, with an explicit opt-in privacy switch.
- Direct text messaging with stable message IDs, composing state, latest-message corrections and contextual replies. End-to-end encryption remains the default; a per-conversation opt-in can explicitly send unencrypted messages, with a warning shown below the composer and per-message encryption status retained in history.
- XEP-0184 delivery-receipt requests and delivery-state indicators.
- Resource-aware contact presence with per-device states and priorities, configurable own availability, outbound presence-subscription requests, and accept/refuse controls for incoming requests.
- Basic XEP-0045 group chat: join and leave rooms, send and receive group messages, view participants and their roles, change subject/nickname when permitted, remove participants when permitted, send and receive mediated invitations, accept/decline invitations and browse advertised public MUC rooms.
- On-demand XEP-0313 archive retrieval with 50-result XEP-0059 pages, per-conversation cursors, chronological merge and duplicate suppression.
- Basic local conversation history backed by SQLite, scoped per account and conversation; the latest 500 locally stored messages are restored when a conversation is selected. Local search can cover the selected direct conversation or all direct contacts in the current roster for the active account; group chats and contacts absent from the current roster are excluded. Search results open with up to 25 surrounding messages on either side and can return to recent history. Optional 30/90/365-day retention, manual JSON Lines export/import/merge and opt-in weekly JSON Lines backups are available. Scheduled backups require a selected folder and a connected account; they are plaintext and retain the newest eight files per account.
- Durable offline direct-message queue with visible queued/sending/sent/delivered/failed states, automatic flushing after reconnect, and manual retry of failed direct messages using the original message ID and content. Failed direct messages retain a bounded server error summary across restarts; manual retry clears it. Automatic reconnection after an unexpected disconnect is configurable and enabled by default; the preference is applied on the next account connection.
- Basic XEP-0363 HTTP file upload and XEP-0066 file sharing. Incoming HTTPS links can be saved manually with progress, cancellation, a 256 MiB cap and atomic file replacement.
- Message de-duplication by message ID and chronological insertion of archive results.
- Qt Test coverage for the message model, CTest regression checks for duplicate QML IDs, strict QML property linting and a Debian Unstable build/test workflow.

## Important limitations

Asteria is still an early preview:

- **OMEMO is implemented on GNU/Linux but not yet independently validated.** Sign-in obtains an account-scoped master key from the default Secret Service collection, opens encrypted QXmpp record and trust stores, loads existing state before connection, and sets up new devices only after authentication. Direct one-to-one sends use QXmpp's sensitive-send API and require successful recipient device-list/session preparation; discovery, storage and encryption failures never fall back to plaintext. The device inspector displays the protocol IdentityKey fingerprint in XEP-0384's grouped hexadecimal format and supports manual trust decisions through QXmpp ATM. Incoming decryption failures are surfaced in chat history. Per-message encryption state and XEP-0461 reply metadata are persisted in SQLite schema v7 and JSON Lines; the reply migration and persistence changes passed workflow #50590817502. Cross-client/multi-device interoperability, QR/Trust Message URI verification, MUC E2EE and independent security review remain outstanding. TLS protects the connection to the server; it does not provide end-to-end encryption. Do not use this preview for sensitive conversations.
- **Sensitive-data storage is only partially implemented.** GNU/Linux account passwords can be saved after explicit opt-in in either the desktop Secret Service keyring or a libsodium Argon2id/XChaCha20-Poly1305 passphrase-encrypted vault. The vault passphrase is requested for each operation and is never saved in QSettings. Users can rotate it from Preferences. While connected, the active account's saved password can also be migrated between the GNU/Linux system keyring and encrypted vault; Asteria verifies the destination before removing the source and never overwrites a different destination credential. Credential lookup, saving, deletion, rotation and migration run asynchronously, with per-vault file locks to serialise concurrent Asteria instances. KeePassXC-specific database/group selection, Android Keystore, Windows/macOS/Android/HarmonyOS platform validation, migration for other accounts or secret purposes, and non-Linux OMEMO key storage remain outstanding. See [Secret storage design](docs/SECRET-STORAGE.md).
- **MAM is still partial.** Archive retrieval uses QXmpp's task-based API and RSM pagination; retrieved messages are cached in SQLite, while complete archive synchronisation remains incomplete. Decryption is attempted by QXmpp when a suitable end-to-end encryption handler is configured. Asteria now wires OMEMO device/key/session management on GNU/Linux, but encrypted archive interoperability and device-state recovery still need testing.
- **MUC is basic rather than complete.** Invitations, public room discovery, participant display and some moderation actions exist. Room bans, complete affiliation management, room configuration and broader interoperability tests remain.
- **Carbons are registered through QXmpp**, but multi-resource behaviour still needs interoperability testing.
- **File uploads are not end-to-end encrypted.** The server and anyone with the share link may be able to access an uploaded file. Downloads are manual, HTTPS-only and size-limited; files are never opened automatically.
- Local history is an early SQLite implementation without database encryption. Retention can be disabled or set to 30, 90 or 365 days; expired incoming and delivered outgoing messages are removed, while undelivered outgoing messages are retained. The current account's complete locally stored message history can be exported and imported/merged manually as plain-text JSON Lines, with same-account validation and transactional rollback. Exports may include bounded server-provided send-failure summaries; protect them like message content. Full database restore and database encryption are not implemented. Scheduled plaintext JSON Lines backups are optional and disabled by default. Local search is available for direct conversations, with bounded context navigation around a selected result. Offline direct messages are queued locally and resent after reconnect; failed direct messages can be manually re-queued from the conversation, preserving the original message ID and content. Group messages are not queued offline, and both manual retry and crash recovery have at-least-once semantics. Multiple simultaneous accounts, push notifications, background mobile sessions, reactions, location sharing, voice/video calls and account registration are also not complete.
- The locale selector and locale catalogue are not equivalent to 200 completed translations. British English is the source language and Simplified Chinese is a partial sample translation; other strings fall back to English.
- The code has not been built and tested on all five target platforms. CI currently targets GNU/Linux only. HarmonyOS support depends on the Qt kit and toolchain available for the target release.

See the [Roadmap](docs/ROADMAP.md), [Feature status](docs/FEATURES.md), [secret storage design](docs/SECRET-STORAGE.md), [local history export format](docs/HISTORY-EXPORT.md), [XEP matrix](docs/XEP-MATRIX.md), [Notification standards note](docs/NOTIFICATION-STANDARDS.md) and [Building guide](docs/BUILDING.md).

## Build

The GNU/Linux build helper builds the project's pinned QXmpp 1.17.2 dependency, verifies its source archive with SHA-256, configures Asteria with OMEMO required, builds the application, runs Qt's QML property linter and executes the test suite. QXmpp is installed only under the ignored `.deps/` directory; no system-wide QXmpp installation is needed.

On Debian GNU/Linux (including Debian Unstable), install the build dependencies:

~~~
sudo apt install ca-certificates build-essential cmake ninja-build pkg-config curl xz-utils \
  qt6-base-dev qt6-declarative-dev qt6-declarative-dev-tools qt6-tools-dev qt6-tools-dev-tools \
  libqt6sql6-sqlite libsodium-dev libsecret-1-dev libssl-dev \
  libomemo-c-dev libqca-qt6-dev libqca-qt6-plugins dbus-daemon
~~~

Then build and test:

~~~
./scripts/build-linux.sh -DCMAKE_BUILD_TYPE=Debug
~~~

The first run downloads and verifies QXmpp 1.17.2, then builds it locally. Subsequent runs reuse the dependency build and install. After compiling Asteria and running QML lint, the helper creates an executable launcher at `build/run-asteria`. Start the application with:

~~~sh
./build/run-asteria
~~~

The launcher remembers the exact executable and local QXmpp library paths from the build, sets the runtime library search path and forwards any command-line arguments. No manual `find`, `LD_LIBRARY_PATH` or other environment setup is needed. When using a custom `BUILD_DIR`, the launcher is created as `$BUILD_DIR/run-asteria`.



On Microsoft Windows, install a matching Qt 6 desktop kit, compiler, CMake, Ninja and pkg-config, then build QXmpp 1.17.2 and its dependencies for that same kit. The Windows helper builds Asteria, deploys Qt/QML and third-party runtime DLLs, and creates the launcher at build-windows/run-asteria.cmd. See [the Windows build instructions](docs/BUILDING.md#microsoft-windows) for the dependency-prefix setup and command.

See [docs/BUILDING.md](docs/BUILDING.md) for manual configuration and Windows, macOS, Android and HarmonyOS guidance.

## Translation

Qt Linguist .ts catalogues are stored in translations/. See [translations/README.md](translations/README.md) for extraction, contribution and review instructions. A locale appearing in the language picker does not imply that a translation exists.

## Free-software licensing

Asteria application code is licensed under GNU GPL version 3 or (at your option) any later version. QXmpp is a separate dependency under LGPL-2.1-or-later. See LICENSE and the upstream QXmpp notices before redistribution.

## Upstream references

- [QXmpp reference documentation](https://doc.qxmpp.org/qxmpp-dev/)
- [QXmpp source code](https://invent.kde.org/libraries/qxmpp)
- [XMPP Extension Protocols](https://xmpp.org/extensions/)
- [Qt supported platforms](https://doc.qt.io/qt-6/supported-platforms.html)
