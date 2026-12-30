# Build instructions

## Requirements

- Qt 6.8 or newer with Core, Gui, Network, Sql, QML, Quick, Quick Controls 2 and LinguistTools. The Qt SQLite SQL driver plugin is required at runtime. Qt 6.12 is a suggested baseline for supported desktop and Android kits.
- C++20 compiler, CMake 3.24+, Ninja and pkg-config.
- A working TLS backend provided by the Qt/QXmpp build.
- libsodium development headers and library, used by Asteria's file-backed encrypted secret vault.
- On GNU/Linux, libsecret development files (Freedesktop Secret Service adapter).
- For the GNU/Linux QXmpp 1.17.2 bootstrap: curl, xz-utils, coreutils (sha256sum), OpenSSL development files, libomemo-c-dev, libqca-qt6-dev and Qt 6 QCA plugins.
- Install `qt6-declarative-dev-tools` to run Qt's `qmllint` target; the shared GNU/Linux build helper runs it automatically.
- To run the GNU/Linux Secret Service D-Bus integration tests, install dbus-daemon; CI installs it automatically.

QXmpp is a separate library dependency under LGPL-2.1-or-later. Its upstream repository is https://invent.kde.org/libraries/qxmpp/ and its API documentation is https://doc.qxmpp.org/qxmpp-dev/.

## GNU/Linux: recommended build

The repository provides one shared developer/CI build path. It builds the pinned QXmpp 1.17.2 source release, installs it under .deps/qxmpp-1.17.2/install, then builds Asteria against that exact local dependency with OMEMO required.

Install the system packages on Debian GNU/Linux:

~~~
sudo apt install ca-certificates build-essential cmake ninja-build pkg-config curl xz-utils \
  qt6-base-dev qt6-declarative-dev qt6-declarative-dev-tools qt6-tools-dev qt6-tools-dev-tools \
  libqt6sql6-sqlite libsodium-dev libsecret-1-dev libssl-dev \
  libomemo-c-dev libqca-qt6-dev libqca-qt6-plugins dbus-daemon
~~~

Run the build and tests from the repository root:

~~~
./scripts/build-linux.sh -DCMAKE_BUILD_TYPE=Debug
~~~

The helper script:

- Downloads the official QXmpp 1.17.2 release archive only when needed.
- Verifies the archive against the pinned SHA-256 digest before extraction.
- Builds QXmpp with Qt 6, shared libraries and its optional OMEMO component enabled.
- Installs QXmpp into the repository-local, ignored .deps/ directory. It does not write to /usr or require root privileges for QXmpp.
- Configures Asteria with ASTERIA_REQUIRE_QXMPP_OMEMO=ON, builds it and runs the generated `AsteriaXMPP_qmllint` target. The repository's `.qmllint.ini` treats missing QML properties as errors.
- Generates an executable `run-asteria` launcher inside the selected build directory. For the default build directory, launch the app with `./build/run-asteria`; the script sets the local QXmpp runtime library path automatically and forwards command-line arguments.
- Executes CTest after creating and syntax-checking the launcher. The launcher is available once the application binary and QML lint target have built successfully, even if a later test fails.

The archive SHA-256 pin is:

~~~
82c5d89e832d124e73d4284d18c0146a7a3e684af90dd12120e1964bb2a889d7
~~~

The QXmpp release archive is fetched from:

https://download.kde.org/unstable/qxmpp/qxmpp-1.17.2.tar.xz

Build outputs and the local dependency installation are kept in ignored directories. To choose a different Asteria build directory, set BUILD_DIR; to choose a different dependency cache directory, set ASTERIA_DEPS_DIR. The QXmpp release version and checksum are intentionally pinned in scripts/build-dependencies.sh.

For a manual Asteria configure/build after bootstrapping the dependency, source the helper into the current shell:

~~~
. ./scripts/build-dependencies.sh
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DASTERIA_REQUIRE_QXMPP_OMEMO=ON \
  -DCMAKE_PREFIX_PATH="$ASTERIA_QXMPP_PREFIX"
cmake --build build
ctest --test-dir build --output-on-failure
~~~

The helper exports PKG_CONFIG_PATH, CMAKE_PREFIX_PATH and LD_LIBRARY_PATH for the local QXmpp install. If you run it as a standalone process, those exports apply only to that process; use scripts/build-linux.sh for the simplest one-command workflow.

## Manual QXmpp build

For a non-Linux desktop kit or cross-compilation, build QXmpp for the exact target platform, Qt version/ABI and compiler toolchain. QXmpp 1.17.2 is the version currently exercised by Asteria CI. A native Linux example, equivalent to the bootstrap helper, is:

~~~
curl --fail --location --retry 5 --retry-all-errors \
  -o qxmpp-1.17.2.tar.xz \
  https://download.kde.org/unstable/qxmpp/qxmpp-1.17.2.tar.xz
printf '%s  %s\\n' \
  '82c5d89e832d124e73d4284d18c0146a7a3e684af90dd12120e1964bb2a889d7' \
  qxmpp-1.17.2.tar.xz | sha256sum --check
tar -xJf qxmpp-1.17.2.tar.xz
cmake -S qxmpp-1.17.2 -B qxmpp-build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$HOME/.local" \
  -DQT_VERSION_MAJOR=6 \
  -DBUILD_SHARED=ON \
  -DBUILD_DOCUMENTATION=OFF \
  -DBUILD_EXAMPLES=OFF \
  -DBUILD_TESTS=OFF \
  -DWITH_ENCRYPTION=ON \
  -DBUILD_OMEMO=ON \
  -DWITH_GSTREAMER=OFF
cmake --build qxmpp-build
cmake --install qxmpp-build
~~~

The install prefix must be added to PKG_CONFIG_PATH, CMAKE_PREFIX_PATH and the platform's dynamic-library search path before configuring Asteria. For cross-compilation, use the target Qt kit and toolchain, not the host's native libraries.

The Asteria CMake project checks the pkg-config module names QXmppQt6, qxmpp-qt6 and qxmpp, in that order. QXmpp's optional OMEMO component is discovered separately as QXmppOmemoQt6.

## Microsoft Windows

Use a Qt 6 desktop kit with its matching compiler (MSVC or MinGW), CMake and Ninja. QXmpp must be built with the same Qt kit and compiler. Do not mix MSVC and MinGW binaries. Build QXmpp 1.17.2 with its OMEMO component enabled and install it to a prefix visible to CMake and pkg-config.

From a Qt command prompt / developer shell:

~~~
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="C:/Qt/6.12.0/msvc2022_64;C:/deps/qxmpp" -DASTERIA_REQUIRE_QXMPP_OMEMO=ON
cmake --build build
ctest --test-dir build --output-on-failure
~~~

Ensure the pkg-config module and QXmpp CMake package files point at the Windows build of QXmpp. Alternatively configure from Qt Creator with the matching desktop kit.

## Apple macOS

Install Xcode Command Line Tools, CMake, Ninja and pkg-config. Install/build Qt and QXmpp 1.17.2 for the same architecture (Apple Silicon arm64 or Intel x86_64), with OMEMO enabled.

~~~
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$HOME/.local" -DASTERIA_REQUIRE_QXMPP_OMEMO=ON
cmake --build build
ctest --test-dir build --output-on-failure
~~~

Keep Qt and QXmpp from a consistent toolchain.

## Android

Use the Qt for Android kit, Android SDK, Android NDK and JDK versions required by the selected Qt release. QXmpp 1.17.2 must be cross-compiled for Android with the same Qt kit, ABI and NDK, including its OMEMO component and dependencies. A desktop QXmpp binary cannot be linked into an Android package.

Build through Qt Creator's Android kit or pass the Qt-provided Android toolchain file and deployment settings to CMake. Example skeleton (replace every path with the actual paths for your installed kit):

~~~
cmake -S . -B build-android -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-28 \
  -DCMAKE_PREFIX_PATH="$QT_ANDROID_PREFIX;$ANDROID_QXMPP_PREFIX" \
  -DASTERIA_REQUIRE_QXMPP_OMEMO=ON \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-android
~~~

Use Qt's Android deployment tooling / Qt Creator to produce an APK or AAB. Background/push messaging, reliable reconnection after process suspension and attachment permissions are not implemented yet. Android OMEMO key storage is not yet implemented, so do not treat an Android build as having the GNU/Linux OMEMO runtime described in the README.

## Huawei HarmonyOS NEXT

Qt's HarmonyOS support and packaging process are tied to the exact Qt for HarmonyOS kit and HarmonyOS SDK release. Do not assume that a generic desktop Qt build or the Android toolchain can produce a HarmonyOS HAP.

Use the Qt for HarmonyOS kit and deployment workflow supplied for that release. Build QXmpp for the same target first, then configure and package Asteria with the matching Qt Creator and HarmonyOS signing/deployment tools.

This source tree does not include a vendor SDK, signing credentials, application certificate or HAP package. No claim is made that the application has been built or run on HarmonyOS NEXT hardware. Non-Linux protected OMEMO key storage is not yet implemented.

## Current verification status

- **Automated CI target:** Debian Unstable / GNU/Linux build and Qt Test suite, using the same dependency bootstrap script as local GNU/Linux builds.
- **Not yet verified in this project:** Windows, macOS, Android and HarmonyOS NEXT builds and runtime behaviour.
- **Not yet verified:** interoperability against a matrix of XMPP servers and other clients.

## Troubleshooting

- **QXmpp not found:** run ./scripts/build-linux.sh on GNU/Linux, or check that the target-platform QXmpp 1.17.2 Qt 6 pkg-config file is visible through PKG_CONFIG_PATH.
- **OMEMO component not found:** ensure QXmpp was built with -DWITH_ENCRYPTION=ON -DBUILD_OMEMO=ON and that QXmppOmemoQt6Config.cmake is visible through CMAKE_PREFIX_PATH.
- **Archive checksum mismatch:** delete the cached archive under .deps/downloads/ and retry. Do not disable checksum verification.
- **Headers found, linker errors:** Qt version, compiler ABI, architecture or QXmpp build likely differs. Rebuild with one consistent kit.
- **QML module not found:** install the matching Qt Quick and Quick Controls 2 modules and use Qt 6.8+.
- **SQLite driver not found:** install the Qt SQLite SQL driver plugin for the same Qt installation; on Debian this is provided by libqt6sql6-sqlite.
- **Certificate/TLS errors:** verify the server hostname, system trust store and Qt TLS backend. Do not disable certificate validation as a workaround.
