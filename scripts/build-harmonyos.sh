#!/usr/bin/env sh
# HarmonyOS packaging is toolchain/Qt-preview-kit specific. This script is a
# guarded reminder rather than a fabricated generic HAP command.
set -eu
if [ -z "${QT_HARMONYOS_PREFIX:-}" ] || [ -z "${HARMONYOS_SDK_ROOT:-}" ]; then
  echo "Set QT_HARMONYOS_PREFIX and HARMONYOS_SDK_ROOT, then configure this project" >&2
  echo "with the CMake toolchain supplied by your Qt for HarmonyOS kit." >&2
  exit 2
fi
cat <<MSG
The Qt for HarmonyOS technology-preview kit must provide the matching CMake
 toolchain, deployment helper, HAP packaging, signing and target ABI settings.
Build QXmpp for the same HarmonyOS kit first. Open this project in the matching
Qt Creator kit and follow that kit's HAP deployment instructions.
MSG
