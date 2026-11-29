#!/usr/bin/env sh
# Template only: cross-compile QXmpp for the same Android ABI/Qt kit first.
set -eu
: "${ANDROID_NDK:?Set ANDROID_NDK to the Android NDK directory}"
: "${QT_ANDROID_PREFIX:?Set QT_ANDROID_PREFIX to the Qt Android kit prefix}"
: "${ANDROID_QXMPP_PREFIX:?Set ANDROID_QXMPP_PREFIX to the Android QXmpp install prefix}"
ABI=${ANDROID_ABI:-arm64-v8a}
API=${ANDROID_PLATFORM:-android-28}
cmake -S . -B build-android -G Ninja \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI="$ABI" -DANDROID_PLATFORM="$API" \
  -DCMAKE_PREFIX_PATH="$QT_ANDROID_PREFIX;$ANDROID_QXMPP_PREFIX" \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build-android --parallel
