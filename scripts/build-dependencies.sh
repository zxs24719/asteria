#!/usr/bin/env sh
# Build the pinned QXmpp dependency for Asteria.
# This script may be run directly or sourced by scripts/build-linux.sh.
set -eu

if [ -z "${ASTERIA_ROOT_DIR:-}" ]; then
    SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
    ASTERIA_ROOT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
fi

QXMPP_VERSION=1.17.2
QXMPP_SHA256=82c5d89e832d124e73d4284d18c0146a7a3e684af90dd12120e1964bb2a889d7
QXMPP_URL=${QXMPP_URL:-https://download.kde.org/unstable/qxmpp/qxmpp-1.17.2.tar.xz}

ASTERIA_DEPS_DIR=${ASTERIA_DEPS_DIR:-"$ASTERIA_ROOT_DIR/.deps"}
DOWNLOAD_DIR="$ASTERIA_DEPS_DIR/downloads"
SOURCE_DIR="$ASTERIA_DEPS_DIR/src/qxmpp-$QXMPP_VERSION"
BUILD_DIR_QXMPP="$ASTERIA_DEPS_DIR/build/qxmpp-$QXMPP_VERSION"
ASTERIA_QXMPP_PREFIX="$ASTERIA_DEPS_DIR/install/qxmpp-$QXMPP_VERSION"

for tool in cmake ninja curl sha256sum tar pkg-config find sort paste dirname; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        printf 'Missing required tool: %s\n' "$tool" >&2
        return 1 2>/dev/null || exit 1
    fi
done

mkdir -p "$DOWNLOAD_DIR" "$ASTERIA_DEPS_DIR/src" "$ASTERIA_DEPS_DIR/build" "$ASTERIA_QXMPP_PREFIX"
ARCHIVE="$DOWNLOAD_DIR/qxmpp-$QXMPP_VERSION.tar.xz"

archive_is_valid() {
    [ -f "$ARCHIVE" ] &&
        printf '%s  %s\n' "$QXMPP_SHA256" "$ARCHIVE" |
        sha256sum --check --status
}

if ! archive_is_valid; then
    rm -f "$ARCHIVE" "$ARCHIVE.tmp"
    printf 'Downloading QXmpp %s source archive...\n' "$QXMPP_VERSION" >&2
    curl --silent --show-error --fail --location \
        --retry 5 --retry-all-errors --retry-delay 5 --connect-timeout 30 \
        --output "$ARCHIVE.tmp" "$QXMPP_URL"
    printf '%s  %s\n' "$QXMPP_SHA256" "$ARCHIVE.tmp" | sha256sum --check
    mv "$ARCHIVE.tmp" "$ARCHIVE"
fi

if [ ! -f "$SOURCE_DIR/CMakeLists.txt" ]; then
    rm -rf "$SOURCE_DIR"
    tar -xJf "$ARCHIVE" -C "$ASTERIA_DEPS_DIR/src"
fi

printf 'Configuring QXmpp %s...\n' "$QXMPP_VERSION" >&2
cmake -S "$SOURCE_DIR" -B "$BUILD_DIR_QXMPP" -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX="$ASTERIA_QXMPP_PREFIX" \
    -DQT_VERSION_MAJOR=6 \
    -DBUILD_SHARED=ON \
    -DBUILD_DOCUMENTATION=OFF \
    -DBUILD_EXAMPLES=OFF \
    -DBUILD_TESTS=OFF \
    -DWITH_ENCRYPTION=ON \
    -DBUILD_OMEMO=ON \
    -DWITH_GSTREAMER=OFF

cmake --build "$BUILD_DIR_QXMPP" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-2}"
cmake --install "$BUILD_DIR_QXMPP"

QXMPP_PC_FILE=$(find "$ASTERIA_QXMPP_PREFIX" -type f -name 'QXmppQt6.pc' -print -quit)
if [ -z "$QXMPP_PC_FILE" ]; then
    printf 'QXmppQt6.pc was not installed under %s\n' "$ASTERIA_QXMPP_PREFIX" >&2
    return 1 2>/dev/null || exit 1
fi
QXMPP_PC_DIR=$(dirname "$QXMPP_PC_FILE")

if ! PKG_CONFIG_PATH="$QXMPP_PC_DIR${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}" \
    pkg-config --atleast-version=1.17.2 QXmppQt6; then
    printf 'The installed QXmpp pkg-config module is missing or too old.\n' >&2
    return 1 2>/dev/null || exit 1
fi

QXMPP_OMEMO_CONFIG=$(find "$ASTERIA_QXMPP_PREFIX" -type f -name 'QXmppOmemoQt6Config.cmake' -print -quit)
if [ -z "$QXMPP_OMEMO_CONFIG" ]; then
    printf 'QXmppOmemoQt6Config.cmake was not installed. Check QXmpp OMEMO build dependencies.\n' >&2
    return 1 2>/dev/null || exit 1
fi

QXMPP_LIB_DIRS=$(find "$ASTERIA_QXMPP_PREFIX" -type f \
    \( -name '*.so' -o -name '*.so.*' \) -exec dirname {} \; | sort -u | paste -sd: -)

export ASTERIA_QXMPP_PREFIX
export PKG_CONFIG_PATH="$QXMPP_PC_DIR${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
export CMAKE_PREFIX_PATH="$ASTERIA_QXMPP_PREFIX${CMAKE_PREFIX_PATH:+:$CMAKE_PREFIX_PATH}"
if [ -n "$QXMPP_LIB_DIRS" ]; then
    export LD_LIBRARY_PATH="$QXMPP_LIB_DIRS${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi

printf 'Using QXmpp %s from %s\n' "$(pkg-config --modversion QXmppQt6)" "$ASTERIA_QXMPP_PREFIX" >&2
