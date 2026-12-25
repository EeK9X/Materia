#!/usr/bin/env bash
# screenshots.sh <wine prefix> -- the README pictures in docs/screenshots/ (dev-rules APP_RULES "README screenshots").
#
# The prefix must have Segoe UI Variable from dev-rules snippets/screenshots/setup-segoe-wine.sh (Microsoft's fonts are
# never committed). Builds the screenshot copy (SCREENSHOTS=1, never published) into out-shots, makes a sample install
# on a made-up drive D: (fake Steam game folder, made-up mod files installed with Materia's own command line, a sample
# loader log), opens each page with --tab on a 6400x5200 Xvfb screen at 500% (LogPixels 480), crops the window and
# downscales it once (Lanczos) to 2400 px wide. Needs MinGW-w64, wine, Xvfb, xdotool and ImageMagick.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
PFX="$(cd "${1:?usage: screenshots.sh <wine prefix with Segoe UI Variable>}" && pwd)"
ls "$PFX/drive_c/windows/Fonts/" | grep -qi 'SegoeUIVarText-Regular' || { echo "No Segoe UI Variable in $PFX: run setup-segoe-wine.sh first"; exit 1; }
B="$ROOT/out-shots"; SHOTS="$ROOT/docs/screenshots"; T="$B/sample"
# Wine 9's Uniscribe (edit boxes: the Tools tab's log) applies Segoe UI Variable's mark-positioning lookups to plain
# letters, drawing them broken ("Luma" as "L ma") or crashing; Windows doesn't. Latin text has no marks to place, so turn those
# features off in the prefix's session copies (kerning stays). Never touches the fonts' files anywhere else.
python3 -I - "$PFX/drive_c/windows/Fonts" <<'PY'
import glob, os, sys
from fontTools.ttLib import TTFont
for f in glob.glob(os.path.join(sys.argv[1], "SegoeUIVar*.ttf")):
    t = TTFont(f)
    recs = t["GPOS"].table.FeatureList.FeatureRecord if "GPOS" in t else []
    off = [r for r in recs if r.FeatureTag in ("abvm", "mark", "mkmk")]
    for r in off: r.FeatureTag = "zoff"                              # a tag nothing asks for
    if off: t.save(f)
PY
SCREENSHOTS=1 bash "$ROOT/src/build.sh" "$B" >/dev/null
echo 'int main(){return 0;}' > "$B/obj/stub.c"                       # a stand-in game exe with the Steam build's stamp
x86_64-w64-mingw32-gcc -s -o "$B/ff7remake_.exe" "$B/obj/stub.c"
python3 -I "$ROOT/src/tests/set_pe_stamp.py" "$B/ff7remake_.exe" 0x698BA49C
GSUB="SteamLibrary/steamapps/common/FINAL FANTASY VII REMAKE/End/Binaries/Win64"
GW='D:\SteamLibrary\steamapps\common\FINAL FANTASY VII REMAKE\End\Binaries\Win64'
G="$T/$GSUB"; M="$T/Materia"; MD="$M/Mods"
export DISPLAY=:$((40 + RANDOM % 50))
Xvfb "$DISPLAY" -screen 0 6400x5200x24 >/dev/null 2>&1 & XP=$!
trap 'kill $XP 2>/dev/null; env -i PATH=/usr/bin:/bin WINEPREFIX="$PFX" wineserver -k 2>/dev/null || true' EXIT
sleep 2
W() { env -i PATH=/usr/bin:/bin HOME="$HOME" DISPLAY="$DISPLAY" XDG_RUNTIME_DIR=/tmp/xdg WINEPREFIX="$PFX" WINEDEBUG=-all \
      MATERIA_HOME='D:\Shared' "${WINE:-/usr/bin/wine}" "$@"; }
materia() { (cd "$M" && W 'D:\Materia\Materia.exe' --dir "$GW" --docs 'D:\Documents' "$@" >/dev/null 2>&1); }
mkdir -p -m700 /tmp/xdg
# Windows 11 draws the list and log scroll bars dark; Wine has no dark theme. Turn off Wine's light theme and give the
# classic scroll bars and edges dark system colors instead.
W reg add 'HKCU\Software\Microsoft\Windows\CurrentVersion\ThemeManager' /v ThemeActive /t REG_SZ /d 0 /f >/dev/null 2>&1
for c in "Scrollbar 23 26 31" "ButtonFace 43 47 55" "ButtonShadow 30 33 39" "ButtonDkShadow 30 33 39" "ButtonHilight 30 33 39" \
         "ButtonLight 30 33 39" "ButtonText 160 166 176"; do
    W reg add 'HKCU\Control Panel\Colors' /v "${c%% *}" /t REG_SZ /d "${c#* }" /f >/dev/null 2>&1
done

W reg add 'HKCU\Control Panel\Desktop' /v LogPixels /t REG_DWORD /d 480 /f >/dev/null 2>&1      # 500%: a new prefix starts at 100%
env -i PATH=/usr/bin:/bin WINEPREFIX="$PFX" wineserver -k 2>/dev/null || true; sleep 1                   # read when Wine starts
rm -rf "$T"; mkdir -p "$M/Data" "$G" "$T/Documents" "$T/Shared"
ln -sfn "$T" "$PFX/dosdevices/d:"
cp "$B/Materia.exe" "$B/version.dll" "$M/"; cp "$B/ff7remake_.exe" "$G/"
printf '[Materia]\r\nSettings=Portable\r\n' > "$M/Data/Materia.ini"   # the first-run question, answered
materia --apply --stack DX11
L="$MD/Luma"; mkdir -p "$L/Luma/Bin/DXC" "$L/Luma/Bin/DLSS"          # Luma 3.x's layout
printf sample > "$L/dxgi.dll"; printf sample > "$L/Luma/Bin/DXC/dxcompiler.dll"; printf sample > "$L/Luma/Bin/DLSS/nvngx_dlss.dll"
materia --mod-install Luma --allow-unverified --stack DX11
mkdir -p "$MD/FF7RemakeFix"; printf sample > "$MD/FF7RemakeFix/FF7RemakeFix.asi"; printf '[Sample]\r\n' > "$MD/FF7RemakeFix/FF7RemakeFix.ini"
materia --mod-install FF7RemakeFix --allow-unverified --stack DX11
materia --apply --stack DX11
# Made up, in the loader's own format.
sed 's/$/\r/' > "$G/ff7r_loader.log" <<'LOG'
[20:14:03] FF7R Loader v3.9 (xinput1_3.dll) | FINAL FANTASY VII REMAKE INTERGRADE | TimeDateStamp 0x698BA49C (Steam 10 Feb 2026) | base 0x140000000
[20:14:03] system: Windows 10.0 build 26100, 16 logical processors
[20:14:03] mods: Luma dsound.dll(ASI loader, e.g. FF7RemakeFix)
[20:14:03] stack: DX11 (Materia: DX11 + Luma) -> launch flag forced
[20:14:03] cpu: process priority AboveNormal -> set
[20:14:04]   DevConsole ............. ON
[20:14:04]   ConsoleBlocksInput ..... ON
[20:14:04]   LooseFiles (Engine.ini)  ON
[20:14:04]   KeepIniResolution ...... ON
[20:14:04]   MaxFPSIniPriority ...... ON
[20:14:04]   ExclusiveFullscreen .... ON
[20:14:04]   FOV .................... ON (90)
[20:14:04] summary: build=listed off=0 fallback=0 held=0 safe=0
[20:14:09] console manager: global at RVA 0x5A2E1C8 (4 call site(s) agree)
[20:14:21] cvars: 38 entries (36 keep, 2 once) from ff7_cvars.txt + ff7_cvars_dx11.txt
[20:14:21] cvars: done, 36/36 held at console priority
LOG
touch -d '2026-12-19 20:14' "$G/ff7r_loader.log"

mkdir -p "$SHOTS"
for shot in ${ONLY:-0:setup 7:mods 1:settings-display 3:settings-quality 6:tools 8:options}; do
    page=${shot%%:*}; name=${shot#*:}
    (cd "$M" && W 'D:\Materia\Materia.exe' --dir "$GW" --docs 'D:\Documents' --screenshot-demo --tab "$page" >"$B/wine-$name.log" 2>&1) & MP=$!
    id=; for _ in $(seq 60); do sleep 1; id=$(xdotool search --onlyvisible --name '^Materia ' | tail -1) && [ -n "$id" ] && break; done
    [ -n "$id" ] || { echo "Materia's window did not open for $name"; exit 1; }
    sleep 4                                                          # let it finish drawing
    xdotool mousemove 0 0; sleep 2
    eval "$(xdotool getwindowgeometry --shell "$id")"
    import -window root -crop "${WIDTH}x${HEIGHT}+${X}+${Y}" +repage "$B/raw-$name.png"
    if [ "$WIDTH" -gt 2400 ]; then convert "$B/raw-$name.png" -filter Lanczos -resize 2400x "$SHOTS/$name.png"
    else cp "$B/raw-$name.png" "$SHOTS/$name.png"; fi
    echo "$name.png: $(identify -format '%wx%h' "$SHOTS/$name.png"), $(( $(stat -c %s "$SHOTS/$name.png") / 1024 )) KB"
    env -i PATH=/usr/bin:/bin WINEPREFIX="$PFX" wineserver -k 2>/dev/null || true; wait $MP 2>/dev/null || true
done
