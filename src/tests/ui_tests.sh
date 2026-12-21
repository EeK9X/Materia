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
    local geo=$1 dpi=$2 name=$3 disp=:$((40 + RANDOM % 50))
    local T=$B/uitest-$name; rm -rf "$T"; mkdir -p "$T/Materia" "$T/game/End/Binaries/Win64" "$T/docs" "$T/shared"
    cp "$B/Materia.exe" "$B/version.dll" "$T/Materia/"
    mkdir -p "$T/Materia/Mods/_replaced/Luma old"; printf old > "$T/Materia/Mods/_replaced/Luma old/dxgi.dll"   # an earlier download
    ln "$B/ff7remake_.exe" "$T/game/End/Binaries/Win64/" 2>/dev/null || cp "$B/ff7remake_.exe" "$T/game/End/Binaries/Win64/"
    Xvfb $disp -screen 0 ${geo}x24 >/dev/null 2>&1 & local XP=$!
    sleep 1
    export DISPLAY=$disp
    "$WINE" reg add 'HKCU\Control Panel\Desktop' /v LogPixels /t REG_DWORD /d $dpi /f >/dev/null 2>&1
    "$WS" -w 2>/dev/null
    export MATERIA_HOME="$("$WINE" winepath -w "$T/shared" | tr -d '\r')"
    local wexe wgame wdocs; wexe=$("$WINE" winepath -w "$T/Materia/Materia.exe" | tr -d '\r')
    wgame=$("$WINE" winepath -w "$T/game/End/Binaries/Win64" | tr -d '\r'); wdocs=$("$WINE" winepath -w "$T/docs" | tr -d '\r')
    echo "== UI tests at $geo, $dpi dpi"
    timeout 600 "$WINE" "$B/materia_ui_test.exe" "$wexe" "$wgame" "$wdocs" "$V" ${SHOTS:+shots} | while IFS= read -r line; do
        line="${line%$'\r'}"
        case "$line" in
            SHOT\ *) [ -n "$SHOTS" ] && mkdir -p "$SHOTS" && import -display $disp -window root "$SHOTS/$name-${line#SHOT }.png"; touch "$T/Materia/shot.ok" ;;
            *) echo "$line" ;;
        esac
    done | tee "$T/ui.log"
    local f; f=$(grep -c '^FAIL' "$T/ui.log"); grep -q '^UI TESTS:' "$T/ui.log" || f=$((f + 1))
    TOTAL=$((TOTAL + f))
    "$WINE" reg add 'HKCU\Control Panel\Desktop' /v LogPixels /t REG_DWORD /d 96 /f >/dev/null 2>&1
    "$WS" -k 2>/dev/null
    kill $XP 2>/dev/null; wait $XP 2>/dev/null
}
case "${UI_ONLY:-all}" in all|100pct) run_at 1920x1080 96 100pct ;; esac
case "${UI_ONLY:-all}" in all|300pct) run_at 3840x2160 288 300pct ;; esac
echo "UI TOTAL FAILURES: $TOTAL"
exit $TOTAL
