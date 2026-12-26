#!/bin/bash
# ui_tests.sh <build folder> <fixtures folder> <work folder> [parts] [dpi] [screen]: the window tests (app/examples/uitest.rs)
# under Wine. The build folder holds Materia-Rust.exe, materia_loader.dll and uitest.exe. Pictures land in <work folder>/shots.
# Needs wine, xvfb and imagemagick. WINEPREFIX: a Wine folder that has the Segoe fonts, or a new one is used.
B="$(cd "$1" && pwd)"; FX="$(cd "$2" && pwd)"; PARTS="${4:-all}"; DPI="${5:-96}"; SCREEN="${6:-1920x1200}"
rm -rf "$3"; mkdir -p "$3/files" "$3/shots"; W="$(cd "$3" && pwd)"
cp "$B/Materia-Rust.exe" "$B/materia_loader.dll" "$FX/ff7remake_.exe" "$W/files/"
export WINEDEBUG=-all WINEPREFIX="${WINEPREFIX:-$W/prefix}"
for d in $(seq 90 140); do [ -e /tmp/.X$d-lock ] || break; done
Xvfb ":$d" -screen 0 "${SCREEN}x24" > /dev/null 2>&1 & X=$!
export DISPLAY=":$d"; sleep 1
wine reg add 'HKCU\Control Panel\Desktop' /v LogPixels /t REG_DWORD /d "$DPI" /f > /dev/null 2>&1
# Takes the pictures the test asks for.
while sleep 0.1; do
    for f in "$W"/shots/*.ask; do [ -f "$f" ] && import -window root "${f%.ask}.png" && rm "$f"; done
done & P=$!
timeout "${UI_TIMEOUT:-600}" wine "$B/uitest.exe" "Z:$W/files" "Z:$W/run" "$PARTS" "Z:$W/shots"; RC=$?
kill $P; env -i PATH="$PATH" HOME="$HOME" WINEPREFIX="$WINEPREFIX" wineserver -k 2>/dev/null; wait $P 2>/dev/null; kill $X; wait $X 2>/dev/null
exit $RC
