#!/bin/bash
# ui_tests.sh <build dir> [shots dir] -- runs tests/ui/materia_ui_test.exe against Materia.exe under Wine on Xvfb,
# twice: a 1920x1080 screen at 100% Windows scale and a 3840x2160 screen at 300% (LogPixels 288). Each run starts
# from a fresh portable folder and a fake game folder. With a shots dir, screenshots of both runs go there.
# UI_ONLY=100pct or 300pct runs one of them. Needs wine64, Xvfb and ImageMagick (import). The build dir must hold Materia.exe, materia_ui_test.exe and the
# game's ff7remake_.exe. Exit code: failed checks.
B="$(cd "${1:?usage: ui_tests.sh <build dir> [shots dir]}" && pwd)"
SHOTS="${2:-}"
export WINEDEBUG=-all
WINE="${WINE:-wine64}"
WS="$(dirname "$(command -v "$WINE")")/wineserver"; [ -x "$WS" ] || WS=wineserver
V=$(grep -o 'define APP_VERSION L"[0-9.]*"' "$(dirname "$0")/../configurator/ff7r_configurator.cpp" | grep -o '[0-9][0-9.]*')
TOTAL=0
run_at() {   # run_at <WxH> <dpi> <name>
    local geo=$1 dpi=$2 name=$3 disp
    local T=$B/uitest-$name; rm -rf "$T"; mkdir -p "$T/Materia" "$T/game/End/Binaries/Win64" "$T/docs"
    cp "$B/Materia.exe" "$B/version.dll" "$(dirname "$0")/../../third_party/THIRD-PARTY-NOTICES.txt" "$T/Materia/"
    ln "$B/ff7remake_.exe" "$T/game/End/Binaries/Win64/" 2>/dev/null || cp "$B/ff7remake_.exe" "$T/game/End/Binaries/Win64/"
    Xvfb -displayfd 3 -screen 0 ${geo}x24 3>"$T/display" >/dev/null 2>&1 & local XP=$!       # a free display number
    for _ in $(seq 50); do [ -s "$T/display" ] && break; sleep 0.1; done; disp=:$(cat "$T/display")
    export DISPLAY=$disp
    "$WINE" reg add 'HKCU\Control Panel\Desktop' /v LogPixels /t REG_DWORD /d $dpi /f >/dev/null 2>&1
    "$WS" -w 2>/dev/null
    local wexe wgame wdocs; wexe=$("$WINE" winepath -w "$T/Materia/Materia.exe" | tr -d '\r')
    wgame=$("$WINE" winepath -w "$T/game/End/Binaries/Win64" | tr -d '\r'); wdocs=$("$WINE" winepath -w "$T/docs" | tr -d '\r')
    mkdir -p "$T/builds"                                                    # the stand-in update server for the check at startup
    printf '{"version":"9.9.9","notes":"n","zip":"Materia-9.9.9-portable.zip","sha256":"%064d"}' 0 > "$T/builds/latest.json"
    python3 -I "$(dirname "$0")/update_server.py" "$T/builds" $((18440 + dpi)) & local SRV=$!
    export MATERIA_UI_MARK=own-mods-$name-$$.dat
    export MATERIA_UI_UPDATE_BASE=http://127.0.0.1:$((18440 + dpi))/
    echo "== UI tests at $geo, $dpi dpi"
    # The wineserver goes too: a Materia window left open when the tests stop early holds the pipe, and the run never ends.
    { timeout 600 "$WINE" "$B/materia_ui_test.exe" "$wexe" "$wgame" "$wdocs" "$V" ${SHOTS:+shots}; "$WS" -k 2>/dev/null; } | while IFS= read -r line; do
        line="${line%$'\r'}"
        case "$line" in
            SHOT\ *) [ -n "$SHOTS" ] && mkdir -p "$SHOTS" && import -display $disp -window root "$SHOTS/$name-${line#SHOT }.png"; touch "$T/Materia/shot.ok" ;;
            *) echo "$line" ;;
        esac
    done | tee "$T/ui.log"
    if [ -n "$(find "${XDG_DATA_HOME:-$HOME/.local/share}/Trash/files" -name "$MATERIA_UI_MARK" 2>/dev/null)" ]; then echo "PASS the downloads in Materia's own Mods folder are in the Recycle Bin"
    else echo "FAIL the downloads in Materia's own Mods folder are in the Recycle Bin"; fi | tee -a "$T/ui.log"
    grep -q '^UI TESTS:' "$T/ui.log" || echo "FAIL the UI tests stopped before the end; the last check: $(grep '^PASS\|^FAIL' "$T/ui.log" | grep -v 'Recycle Bin$' | tail -n 1)" | tee -a "$T/ui.log"
    local f; f=$(grep -c '^FAIL' "$T/ui.log")
    TOTAL=$((TOTAL + f))
    "$WINE" reg add 'HKCU\Control Panel\Desktop' /v LogPixels /t REG_DWORD /d 96 /f >/dev/null 2>&1
    "$WS" -k 2>/dev/null
    kill $SRV 2>/dev/null; wait $SRV 2>/dev/null
    kill $XP 2>/dev/null; wait $XP 2>/dev/null
}
case "${UI_ONLY:-all}" in all|100pct) run_at 1920x1080 96 100pct ;; esac
case "${UI_ONLY:-all}" in all|300pct) run_at 3840x2160 288 300pct ;; esac
echo "UI TOTAL FAILURES: $TOTAL"
exit $TOTAL
