# Asteria XMPP

**An Almost 100% vibed XMPP client for GNU/Linux, Microsoft Windows, Apple macOS, Android and Huawei HarmonyOS NEXT.**

Asteria is a Qt Quick / C++20 XMPP client project built around QXmpp. Its goal is a friendly, accessible, privacy-respecting client that can follow users across desktop and mobile platforms.

> **Development status: early preview.** This branch adds usable foundations for direct messaging, delivery receipts, MAM archive retrieval and basic MUC rooms. It is not yet a production-ready replacement for Gajim or Conversations, and does not claim full XEP parity.

## What is implemented

- Qt Quick interface with a responsive desktop / narrow-screen layout.
- British English (en_GB) as the initial UI language.
- XMPP account sign-in and roster retrieval through QXmpp.
- Direct text messaging with stable message IDs.
- XEP-0184 delivery-receipt requests and delivery-state indicators.
- Basic XEP-0045 group chat: join a room using its JID and nickname, exchange text messages, manage participants, send/receive mediated invitations and browse advertised public room directories.
- On-demand XEP-0313 archive retrieval for the selected conversation.
- Basic XEP-0363 HTTP file upload and XEP-0066 file sharing, with HTTPS-only downloads, a 256 MiB size cap, progress/cancellation and atomic saving.
- Message de-duplication by message ID and chronological insertion of archive results.
- A Qt Test target for the message model and a Debian Unstable build/test workflow.

## Important limitations

Asteria is still an early preview. In particular:

- **OMEMO is not implemented.** TLS protects the connection to the server; it does not provide end-to-end encryption. Do not use this preview for sensitive conversations.
- **MAM is basic.** The current query is a one-shot archive fetch. Pagination, date-range controls and full encrypted-archive handling are not implemented.
- **MUC is basic.** Room join and text send/receive are present; room discovery UI, participants, invitations, leaving a room, room configuration and moderation are not complete.
- **Carbons are registered through QXmpp**, but a full multi-resource interoperability test suite is still needed.
- File downloads, voice/video calls, local persistent chat storage, encrypted local database, multiple simultaneous accounts, push notifications and background mobile sessions are not complete. HTTP upload sends XEP-0066 OOB URL metadata alongside a human-readable message and is not end-to-end encrypted.
- The locale selector contains a broad set of locale identifiers, but that is **not** the same as completed translations. British English is the source language and Simplified Chinese is a partial sample translation. Untranslated strings fall back to English.
- The code has not been built and tested on all five target platforms. CI currently targets GNU/Linux only. HarmonyOS support depends on the Qt kit and toolchain available for the target release.

See docs/FEATURES.md, docs/XEP-MATRIX.md and docs/BUILDING.md for the exact status.

## Build

The desktop build requires Qt 6.8+, CMake 3.24+, a C++20 compiler, pkg-config and QXmpp 1.16+ built for the same Qt kit.

~~~sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
~~~

See docs/BUILDING.md for GNU/Linux, Windows, macOS, Android and HarmonyOS guidance.

## Translation

Qt Linguist .ts catalogues are stored in translations/. See translations/README.md for extraction, contribution and review instructions. A locale appearing in the language picker does not imply that a translation exists.

## Free-software licensing

Asteria application code is licensed under GNU GPL version 3 or (at your option) any later version. QXmpp is a separate dependency under LGPL-2.1-or-later. See LICENSE and the upstream QXmpp notices before redistribution.

## Upstream references

- [QXmpp reference documentation](https://doc.qxmpp.org/qxmpp-dev/)
- [QXmpp source code](https://invent.kde.org/libraries/qxmpp)
- [XMPP Extension Protocols](https://xmpp.org/extensions/)
- [Qt supported platforms](https://doc.qt.io/qt-6/supported-platforms.html)
