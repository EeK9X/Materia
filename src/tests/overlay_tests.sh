#!/bin/bash
# overlay_tests.sh <build dir> [shots dir] -- Materia's own in-game menu on a real Direct3D 11 device (Wine on Xvfb):
# ff7r_test.exe --overlay draws the menu into 8 bit, FP16 (scRGB) and 10 bit (HDR10) targets and checks the pixels, then
# runs the swap chain path (factory hook, Present hook, the key, ReShade's overlay, input). With a shots dir, a PNG of
# the 8 bit menu goes there. Needs wine64, Xvfb and ImageMagick (convert). Exit code: failed checks.
B="$(cd "${1:?usage: overlay_tests.sh <build dir> [shots dir]}" && pwd)"
SHOTS="${2:-}"
export WINEDEBUG=-all
WINE="${WINE:-wine64}"
disp=:$((40 + RANDOM % 50))
Xvfb $disp -screen 0 1920x1080x24 >/dev/null 2>&1 & XP=$!
sleep 1
export DISPLAY=$disp
rm -f "$B/ff7r_loader_test.log" "$B/menu-sdr.ppm"
echo "== Menu drawing tests (Direct3D 11 under Wine)"
( cd "$B" && timeout 300 "$WINE" ff7r_test.exe --overlay >/dev/null 2>&1 )
kill $XP 2>/dev/null; wait $XP 2>/dev/null
F=$(grep -c ' FAIL ' "$B/ff7r_loader_test.log" 2>/dev/null); P=$(grep -c ' PASS ' "$B/ff7r_loader_test.log" 2>/dev/null)
grep -q 'OVERLAY TEST RESULT' "$B/ff7r_loader_test.log" 2>/dev/null || F=$((F + 1))
grep -q 'NOT RUN' "$B/ff7r_loader_test.log" 2>/dev/null && { echo "NOT RUN: no Direct3D 11 device"; F=$((F + 1)); }
grep ' FAIL ' "$B/ff7r_loader_test.log" 2>/dev/null
[ -n "$SHOTS" ] && [ -f "$B/menu-sdr.ppm" ] && mkdir -p "$SHOTS" && convert "$B/menu-sdr.ppm" "$SHOTS/menu-sdr.png"
echo "MENU TESTS: $P passed, $F failed"
exit $F
