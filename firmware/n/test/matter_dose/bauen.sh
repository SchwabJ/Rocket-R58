#!/bin/bash
# Baut „doppelt“ mit dem SDK aus ~/esp/esp-matter. Aufruf: bauen.sh <Ordner für alles Erzeugte>. Im SDK wird nichts geschrieben
set -euo pipefail
hier=$(cd "$(dirname "$0")" && pwd)
ziel=$1
chip=${CHIP_ROOT:-$HOME/esp/esp-matter/connectedhomeip/connectedhomeip}
export _PW_ACTUAL_ENVIRONMENT_ROOT=$chip/.environment PW_PROJECT_ROOT=$chip PW_ROOT=$chip/third_party/pigweed/repo PYTHONDONTWRITEBYTECODE=1
export PATH=$chip/.environment/cipd/packages/pigweed:$chip/.environment/cipd/packages/pigweed/bin:$chip/.environment/pigweed-venv/bin:$PATH
export ZAP_INSTALL_PATH=${ZAP_INSTALL_PATH:-$chip/.environment/cipd/packages/zap}
mkdir -p "$ziel/quelle/third_party"
cp -R "$hier/.gn" "$hier/args.gni" "$hier/BUILD.gn" "$hier/main.cpp" "$hier/esp" "$ziel/quelle/"
ln -sfn "$chip" "$ziel/quelle/third_party/connectedhomeip"
ln -sfn "$chip/examples/build_overrides" "$ziel/quelle/build_overrides"
gn gen --root="$ziel/quelle" "$ziel/aus" --script-executable="$chip/.environment/pigweed-venv/bin/python3" --args="n_main=\"$hier/../../main\""
ninja -C "$ziel/aus" -j"${JOBS:-6}" doppelt
