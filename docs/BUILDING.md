# Build instructions

## Requirements

- Qt 6.8 or newer with Core, Gui, Network, Sql, QML, Quick, Quick Controls 2 and LinguistTools. The Qt SQLite SQL driver plugin is required at runtime. Qt 6.12 is a suggested baseline for supported desktop and Android kits.
- C++20 compiler, CMake 3.24+, Ninja (recommended) and pkg-config.
- QXmpp 1.16+ built for the same target platform, Qt version/ABI and compiler toolchain. For OMEMO development, build QXmpp 1.17.2+ with its optional OMEMO component enabled; QXmpp installs the optional Qt 6 package as `QXmppOmemoQt6`.
- A working TLS backend provided by the Qt/QXmpp build.
- libsodium (development headers and library), used by the file-backed encrypted secret vault.
- For the OMEMO-enabled QXmpp build: OpenSSL development files (libssl-dev), libomemo-c-dev, libqca-qt6-dev and the Qt 6 QCA plugins on Debian GNU/Linux.
- On GNU/Linux, libsecret development files (Freedesktop Secret Service adapter).
- To run the GNU/Linux Secret Service D-Bus integration test, install `dbus-daemon`; CI installs it automatically. This is a test runtime dependency, not an application runtime dependency.

QXmpp is a separate library dependency. Its source is at https://invent.kde.org/libraries/qxmpp/ and its API documentation is at https://doc.qxmpp.org/qxmpp-dev/.

## 1. Install QXmpp

The application requires QXmpp 1.16+ because it uses the QXmppMucRoomV2 handle API. Debian package versions may lag behind this requirement; check the installed version with pkg-config and build QXmpp from source when the package is older. CI currently builds the upstream QXmpp 1.17.2 release tarball.

~~~sh
sudo apt install libqxmppqt6-dev
pkg-config --modversion QXmppQt6
pkg-config --list-all | grep -i qxmpp
~~~

For other systems or cross-compilation, build QXmpp for the exact Qt kit and target architecture you will use for Asteria. A native Linux example using the current 1.17.2 release is:

~~~sh
curl -fLO https://download.kde.org/unstable/qxmpp/qxmpp-1.17.2.tar.xz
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
export PKG_CONFIG_PATH="$HOME/.local/lib/pkgconfig:$HOME/.local/lib/x86_64-linux-gnu/pkgconfig:$PKG_CONFIG_PATH"
pkg-config --modversion QXmppQt6
~~~

Use the QXmpp project's own build instructions for any options that differ in a later release. For cross-compilation, build QXmpp with the target Qt kit and toolchain, not the host's native libraries.

The CMake project checks the pkg-config module names QXmppQt6, qxmpp-qt6 and qxmpp, in that order.

## 2. Build and test Asteria

~~~sh
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DASTERIA_REQUIRE_QXMPP_OMEMO=ON
cmake --build build
ctest --test-dir build --output-on-failure
./build/AsteriaXMPP
~~~

If you use a non-standard Qt/QXmpp prefix, pass it with CMAKE_PREFIX_PATH and/or set PKG_CONFIG_PATH. Ensure Qt and QXmpp come from compatible kits.

To compile only the UI shell without QXmpp (not a usable XMPP client), configure with -DASTERIA_REQUIRE_QXMPP=OFF. The app then shows a diagnostic instead of connecting.

## GNU/Linux

For a system package on Debian Unstable, check whether the available QXmpp build is at least 1.16. The CI workflow builds QXmpp 1.17.2 from the upstream KDE release archive, then compiles Asteria against it. The base desktop dependencies can be installed with:

~~~sh
sudo apt install build-essential cmake ninja-build pkg-config \
  qt6-base-dev qt6-declarative-dev qt6-tools-dev qt6-tools-dev-tools \
  libqt6sql6-sqlite libqxmppqt6-dev libsodium-dev libsecret-1-dev \
  libssl-dev libomemo-c-dev libqca-qt6-dev libqca-qt6-plugins
~~~

Other distributions may split Qt Quick Controls 2, LinguistTools and QXmpp into different development packages. Install the development packages for all CMake components listed in CMakeLists.txt.

## Microsoft Windows

Use a Qt 6 desktop kit with its matching compiler (MSVC or MinGW), CMake and Ninja. QXmpp must be built with the same Qt kit and compiler. Do not mix MSVC and MinGW binaries.

From a Qt command prompt / developer shell:

~~~powershell
cmake -S . -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="C:/Qt/6.12.0/msvc2022_64;C:/deps/qxmpp"
cmake --build build
ctest --test-dir build --output-on-failure
~~~

Ensure PKG_CONFIG_PATH and the QXmpp .pc file point at the Windows build of QXmpp. Alternatively configure from Qt Creator with the matching desktop kit.

## Apple macOS

Install Xcode Command Line Tools, CMake, Ninja and pkg-config. Install/build Qt and QXmpp for the same architecture (Apple Silicon arm64 or Intel x86_64).

~~~sh
brew install cmake ninja pkgconf qt qxmpp
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
~~~

A Homebrew QXmpp formula may not use the same Qt kit as a separate Qt Online Installer kit. Keep Qt and QXmpp from a consistent toolchain.

## Android

Use the Qt for Android kit, Android SDK, Android NDK and JDK versions required by the selected Qt release. QXmpp must be cross-compiled for Android with the same Qt kit, ABI and NDK. A desktop QXmpp binary cannot be linked into an Android package.

Build through Qt Creator's Android kit or pass the Qt-provided Android toolchain file and deployment settings to CMake. Example skeleton (replace every path with the actual paths for your installed kit):

~~~sh
cmake -S . -B build-android -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-28 \
  -DCMAKE_PREFIX_PATH="$QT_ANDROID_PREFIX;$ANDROID_QXMPP_PREFIX" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-android
~~~

Use Qt's Android deployment tooling / Qt Creator to produce an APK or AAB. Background/push messaging, reliable reconnection after process suspension and attachment permissions are not implemented yet.

## Huawei HarmonyOS NEXT

Qt's HarmonyOS support and packaging process are tied to the exact Qt for HarmonyOS kit and HarmonyOS SDK release. Do not assume that a generic desktop Qt build or the Android toolchain can produce a HarmonyOS HAP.

Use the Qt for HarmonyOS kit and deployment workflow supplied for that release. Build QXmpp for the same target first, then configure and package Asteria with the matching Qt Creator and HarmonyOS signing/deployment tools.

This source tree does not include a vendor SDK, signing credentials, application certificate or HAP package. No claim is made that the application has been built or run on HarmonyOS NEXT hardware.

## Current verification status

- **Automated CI target:** Debian Unstable / GNU/Linux build and Qt Test suite.
- **Not yet verified in this project:** Windows, macOS, Android and HarmonyOS NEXT builds and runtime behaviour.
- **Not yet verified:** interoperability against a matrix of XMPP servers and other clients.

## Troubleshooting

- **QXmpp not found:** ensure a Qt 6 QXmpp build is installed, pkg-config --list-all | grep -i qxmpp returns a module, and PKG_CONFIG_PATH points to its .pc directory.
- **Headers found, linker errors:** Qt version, compiler ABI, architecture or QXmpp build likely differs. Rebuild with one consistent kit.
- **QML module not found:** install the matching Qt Quick and Quick Controls 2 modules and use Qt 6.8+.
- **SQLite driver not found:** install the Qt SQLite SQL driver plugin for the same Qt installation; on Debian this is provided by `libqt6sql6-sqlite`.
- **Certificate/TLS errors:** verify the server hostname, system trust store and Qt TLS backend. Do not disable certificate validation as a workaround.
- **OMEMO build check fails:** verify that QXmpp was built with `-DWITH_ENCRYPTION=ON -DBUILD_OMEMO=ON`, that `QXmppOmemoQt6Config.cmake` is visible via `CMAKE_PREFIX_PATH`, and that OpenSSL, libomemo-c and QCA development dependencies were present during the QXmpp build. Passing this check confirms dependency and public API availability only; the Asteria application workflow is still not implemented.
