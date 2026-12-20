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

if [ "$RUN_TESTS" = 1 ]; then
    ctest --test-dir "$BUILD_DIR" --output-on-failure
fi
