#!/usr/bin/env bash
# package.sh <build dir> [notes] -- the release files from a build (src/build.sh <build dir>):
#   <build dir>/release/Materia-<version>-portable.zip   Materia.exe, version.dll, Materia README.txt, LICENSE.txt, THIRD-PARTY-NOTICES.txt
#   <build dir>/release/SHA256SUMS.txt                    for the GitHub release
#   <build dir>/release/latest.json                       for the builds branch (Materia's update check)
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
B="$(cd "${1:?usage: package.sh <build dir> [notes]}" && pwd)"
NOTES="${2:-}"
V=$(grep -o 'define APP_VERSION L"[0-9.]*"' "$ROOT/src/configurator/ff7r_configurator.cpp" | grep -o '[0-9][0-9.]*')
python3 -I "$ROOT/src/tests/screenshot_mode.py" "$B/Materia.exe"     # never release the README screenshot build
N="$ROOT/third_party/THIRD-PARTY-NOTICES.txt"
[ "$(head -c 7 "$N")" = Materia ] || { echo "THIRD-PARTY-NOTICES.txt must start with Materia: the updater and the uninstall know it by that"; exit 1; }
for t in "Tsuda Kageyu" "Hacker Disassembler Engine 64" "Patrick Mours" "Omar Cornut" "Sean Barrett" "Tristan Grimmer" "MinGW-w64 runtime licensing"; do
    grep -q "$t" "$N" || { echo "THIRD-PARTY-NOTICES.txt misses $t"; exit 1; }
done
R="$B/release"; rm -rf "$R"; mkdir -p "$R"
ZIP="Materia-$V-portable.zip"
python3 -I - "$R/$ZIP" "$B/Materia.exe" "$B/version.dll" "$ROOT/docs/Materia README.txt" "$ROOT/LICENSE" "$N" <<'PY'
import sys, zipfile
names = ["Materia.exe", "version.dll", "Materia README.txt", "LICENSE.txt", "THIRD-PARTY-NOTICES.txt"]
with zipfile.ZipFile(sys.argv[1], "w", zipfile.ZIP_DEFLATED) as z:
    for name, path in zip(names, sys.argv[2:]):
        info = zipfile.ZipInfo(name, (2026, 1, 1, 0, 0, 0)); info.compress_type = zipfile.ZIP_DEFLATED
        with open(path, "rb") as f: z.writestr(info, f.read())
PY
SHA=$(sha256sum "$R/$ZIP" | cut -c1-64)
echo "$SHA  $ZIP" > "$R/SHA256SUMS.txt"
python3 -I -c 'import json, sys; print(json.dumps({"version": sys.argv[1], "notes": sys.argv[2], "zip": sys.argv[3], "sha256": sys.argv[4]}, indent=2))' \
    "$V" "$NOTES" "$ZIP" "$SHA" > "$R/latest.json"
echo "packaged: $R/$ZIP ($SHA)"
