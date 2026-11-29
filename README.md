# Asteria XMPP

Asteria is a Qt Quick / C++20 XMPP client starter project. Its goal is a readable, accessible, free-software client for desktop and mobile form factors.

> **Project status: early prototype (0.1.0), not a Gajim/Conversations replacement yet.** The project contains a functioning UI structure and a QXmpp-backed account connection, roster view, direct-message send/receive path, plus registration of QXmpp's Carbon, MAM and MUC managers. Several of those managers are protocol plumbing only: the complete user-facing workflows are not implemented. See [`docs/FEATURES.md`](docs/FEATURES.md) and [`docs/XEP-MATRIX.md`](docs/XEP-MATRIX.md).

## Highlights in this delivery

- Qt Quick interface with adaptive desktop/mobile layout.
- C++20 backend and QXmpp integration; TLS/XMPP stream handling is delegated to QXmpp.
- Account sign-in, roster loading, one-to-one text messaging, and local in-memory conversation filtering.
- British English source strings, a Simplified Chinese sample catalogue, and a selector containing 300+ locale identifiers / regional variants.
- No password persistence. The password field is cleared immediately after handing credentials to QXmpp.
- Platform notes and build instructions for GNU/Linux, Windows, macOS, Android and HarmonyOS.

## Important limitations

A list of 300+ locale identifiers is **not** 300+ completed translations. Only the English source UI and a partial Simplified Chinese translation are included; missing translations intentionally fall back to English. Likewise, complete feature parity with Gajim and Conversations, and complete support for every XEP either project implements, are not claimed. The protocol matrix documents the current scope.

The source has not been compiled or tested on the five target platforms in this delivery environment. Build instructions are supplied, but a successful platform build must be verified in the corresponding Qt toolchain. HarmonyOS is especially provisional because Qt documents its HarmonyOS support as a technology preview.

## Build

Start with [`docs/BUILDING.md`](docs/BUILDING.md). The normal build requires Qt 6.8+ (Qt 6.12 recommended), CMake, a C++20 compiler, pkg-config and a Qt 6 build of QXmpp 1.15+.

```sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The executable is normally `build/AsteriaXMPP` (or `build/AsteriaXMPP.exe` on Windows).

## Free-software licensing

Asteria application code: GNU GPL version 3 or later. QXmpp is a separate dependency released under LGPL-2.1-or-later. See `LICENSE` and upstream QXmpp licensing before redistribution.

## Upstream references

- Qt supported platforms: <https://doc.qt.io/qt-6/supported-platforms.html>
- QXmpp documentation: <https://doc.qxmpp.org/qxmpp-dev/>
- QXmpp source: <https://invent.kde.org/libraries/qxmpp>
- XMPP specifications: <https://xmpp.org/extensions/>
