#!/usr/bin/env sh
set -eu

SCRIPT_DIR=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
ROOT_DIR=$(CDPATH= cd -- "$SCRIPT_DIR/.." && pwd)
BUILD_DIR=${BUILD_DIR:-"$ROOT_DIR/build"}
BUILD_TYPE=${BUILD_TYPE:-Release}
RUN_TESTS=${RUN_TESTS:-1}

ASTERIA_ROOT_DIR="$ROOT_DIR"
export ASTERIA_ROOT_DIR
. "$SCRIPT_DIR/build-dependencies.sh"

cmake -S "$ROOT_DIR" -B "$BUILD_DIR" -G Ninja \
    -DCMAKE_BUILD_TYPE="$BUILD_TYPE" \
    -DASTERIA_REQUIRE_QXMPP_OMEMO=ON \
    -DCMAKE_PREFIX_PATH="$ASTERIA_QXMPP_PREFIX" \
    "$@"

cmake --build "$BUILD_DIR" --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-2}"

# qt_add_qml_module() generates this target. Fail the developer build on invalid
# QML properties instead of discovering them only when the app starts.
cmake --build "$BUILD_DIR" --target AsteriaXMPP_qmllint \
    --parallel "${CMAKE_BUILD_PARALLEL_LEVEL:-2}"

# Generate a self-contained launcher next to the built executable. It carries
# the exact QXmpp runtime library search path so users do not need to export
# LD_LIBRARY_PATH or locate the executable themselves.
APP_EXECUTABLE="$BUILD_DIR/AsteriaXMPP"
LAUNCHER="$BUILD_DIR/run-asteria"
if [ ! -x "$APP_EXECUTABLE" ]; then
    printf 'The Asteria executable was not created at %s\n' "$APP_EXECUTABLE" >&2
    exit 1
fi

shell_quote() {
    printf "'"
    printf '%s' "$1" | sed "s/'/'\\\\''/g"
    printf "'"
}

{
    printf '%s\n' '#!/usr/bin/env sh' 'set -eu'
    printf 'APP_EXECUTABLE=%s\n' "$(shell_quote "$APP_EXECUTABLE")"
    printf 'QXMPP_LIBRARY_DIRS=%s\n' "$(shell_quote "$QXMPP_LIB_DIRS")"
    cat <<'LAUNCHER_EOF'
if [ ! -x "$APP_EXECUTABLE" ]; then
    printf 'Asteria executable not found: %s\\n' "$APP_EXECUTABLE" >&2
    exit 1
fi

if [ -n "$QXMPP_LIBRARY_DIRS" ]; then
    export LD_LIBRARY_PATH="$QXMPP_LIBRARY_DIRS${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi

exec "$APP_EXECUTABLE" "$@"
LAUNCHER_EOF
} > "$LAUNCHER"
chmod 755 "$LAUNCHER"
sh -n "$LAUNCHER"
printf 'Launcher created: %s\\n' "$LAUNCHER" >&2
printf 'Run Asteria with: %s\\n' "$LAUNCHER" >&2

if [ "$RUN_TESTS" = 1 ]; then
    ctest --test-dir "$BUILD_DIR" --output-on-failure
fi
