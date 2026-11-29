# Build instructions

## Requirements

- Qt 6.8 or newer with Core, Gui, QML, Quick, Quick Controls 2 and LinguistTools. Qt 6.12 is the suggested baseline for this project.
- C++20 compiler, CMake 3.24+, Ninja (recommended) and pkg-config.
- QXmpp 1.15+ built for the same target platform, Qt major/minor ABI and compiler toolchain. The app looks for the `QXmppQt6` pkg-config module first (used by Debian's `libqxmppqt6-dev`), then `qxmpp-qt6`, then `qxmpp`.
- A working TLS backend provided by the Qt/QXmpp build.

QXmpp is a separate library dependency. Its source is at <https://invent.kde.org/libraries/qxmpp/> and its current API documentation is at <https://doc.qxmpp.org/qxmpp-dev/>.

## 1. Build and install QXmpp

Build QXmpp natively first (for cross-compilation, see the Android and HarmonyOS sections):

```sh
git clone https://invent.kde.org/libraries/qxmpp.git
cmake -S qxmpp -B qxmpp/build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_INSTALL_PREFIX="$HOME/.local" \
  -DBUILD_TESTS=OFF \
  -DBUILD_EXAMPLES=OFF \
  -DBUILD_DOCUMENTATION=OFF
cmake --build qxmpp/build
cmake --install qxmpp/build
```

If your distribution's QXmpp CMake options differ, check the QXmpp version's own CMake options and preserve its Qt 6 configuration. Check the installed pkg-config module (on Debian Sid this is `QXmppQt6`):

```sh
pkg-config --modversion QXmppQt6
pkg-config --list-all | grep -i qxmpp
```

If the `.pc` file is under a non-standard directory, add it to `PKG_CONFIG_PATH`, for example:

```sh
export PKG_CONFIG_PATH="$HOME/.local/lib/pkgconfig:$HOME/.local/lib64/pkgconfig:$PKG_CONFIG_PATH"
```

## 2. Build Asteria

```sh
cmake -S . -B build -G Ninja \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$HOME/Qt/6.12.0/gcc_64;$HOME/.local"
cmake --build build
./build/AsteriaXMPP
```

The `-D` CMake argument accepts a semicolon-separated list on all platforms; the environment variable `CMAKE_PREFIX_PATH` uses the host OS path-list separator. The Qt path shown above is only an example; use the actual Qt kit directory.

If you want to compile only the UI shell without QXmpp (not a usable XMPP client), set `-DASTERIA_REQUIRE_QXMPP=OFF`. The app then displays a diagnostic rather than connecting.

## GNU/Linux (Debian-family example)

Install CMake, Ninja, a C++20 toolchain, Qt 6 development modules and pkg-config from your distribution or a Qt SDK. For Debian-family distributions, package names vary by release; commonly needed packages include:

```sh
sudo apt install build-essential cmake ninja-build pkg-config qt6-base-dev \
  qt6-declarative-dev qt6-tools-dev qt6-tools-dev-tools libqxmppqt6-dev
```

If your Debian release offers `libqxmppqt6-dev`, install it as shown above rather than building QXmpp manually. Build Asteria directly. If using a Qt SDK rather than distribution Qt packages, point `CMAKE_PREFIX_PATH` at that kit and build QXmpp for the same kit. Use the native architecture Qt libraries (for example `gcc_64` or `linux_gcc_64`).

## Microsoft Windows

Use a Qt 6 desktop kit with its matching compiler (MSVC or MinGW), CMake and Ninja. QXmpp must be built with the same Qt kit and compiler. Do not mix MSVC and MinGW binaries.

In a Qt command prompt / developer shell:

```powershell
cmake -S . -B build -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_PREFIX_PATH="C:/Qt/6.12.0/msvc2022_64;C:/deps/qxmpp"
cmake --build build
```

Ensure `PKG_CONFIG_PATH` and the QXmpp `.pc` file point at the Windows build of QXmpp. Alternatively configure CMake from Qt Creator using the matching desktop kit and pass the same CMake variables.

## Apple macOS

Install Xcode Command Line Tools, CMake, Ninja and pkg-config. Install/build Qt and QXmpp for the same architecture (Apple Silicon `arm64` or Intel `x86_64`). With Homebrew-provided packages, check where Qt and QXmpp installed their CMake/pkg-config metadata first.

```sh
brew install cmake ninja pkgconf qt qxmpp
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The Homebrew QXmpp formula may not use the same Qt kit as a separate Qt Online Installer kit. Keep Qt and QXmpp from a consistent toolchain.

## Android

Use the Qt for Android kit, Android SDK, Android NDK and JDK versions required by that exact Qt release. The Qt 6.12 support table currently documents Android API levels 28–37 and an NDK/JDK/Gradle toolchain; consult the release's current Qt docs rather than copying version numbers from another Qt release.

QXmpp must be cross-compiled for Android with the same Qt kit, ABI and NDK. A desktop QXmpp binary cannot be linked into an Android package. Build Asteria through Qt Creator's Android kit or pass the Qt-provided Android toolchain file and package/deployment variables to CMake. Example skeleton (replace every path with the actual SDK/NDK/Qt paths):

```sh
cmake -S . -B build-android -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-28 \
  -DCMAKE_PREFIX_PATH="$QT_ANDROID_PREFIX;$ANDROID_QXMPP_PREFIX" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-android
```

Use Qt's Android deployment tooling / Qt Creator to produce the APK or AAB. This prototype does not yet implement reliable background/push messaging or mobile attachment permissions.

## HarmonyOS Next

Qt's Qt 6.12 supported-platforms page lists Qt for HarmonyOS as a **technology preview**, with Linux as the host and HAP packaging for arm64-v8a devices / x86_64 emulator. Therefore, do not treat this as a production-verified target.

Use the matching Qt for HarmonyOS technology-preview kit, HarmonyOS SDK/toolchain and the deployment workflow supplied with that kit. Build QXmpp for the same HarmonyOS target first. Then open this CMake project in the Qt Creator version supplied for that Qt for HarmonyOS kit. The generic desktop CMake command above is not enough to produce a HAP: the target toolchain, Qt platform plugin, package metadata, signing and HAP packaging are kit-specific.

This source tree contains no vendor SDK, signing credentials, application certificate or HAP. No claim is made that this prototype has been run on HarmonyOS Next hardware.

## Troubleshooting

- **`QXmpp was not found`**: ensure a Qt 6 QXmpp build is installed, `pkg-config --list-all | grep -i qxmpp` returns a module, and `PKG_CONFIG_PATH` points to its `.pc` directory.
- **Headers found, linker errors**: you likely mixed Qt versions, compiler ABIs, architecture or QXmpp builds. Rebuild QXmpp and Asteria with the same kit.
- **QML module not found**: use Qt 6.8+ and ensure the matching Qt Quick / Quick Controls modules are installed.
- **Certificate / TLS errors**: verify the server hostname, system trust store and Qt TLS backend. Do not disable certificate validation as a workaround.
- **No OMEMO icon**: OMEMO is not implemented in this prototype; server TLS is not end-to-end encryption.
