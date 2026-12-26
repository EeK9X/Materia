#!/bin/bash
# configurator_tests.sh <build dir> -- scenario tests for Materia.exe (command-line mode) under Wine.
# The build dir must hold version.dll, Materia.exe and a copy of the game's ff7remake_.exe. Optional: <build dir>/fixtures/
# d3d12.dll (the audited Async Shader Compile build) for the verified-hash test.
# Builds a portable Materia folder and a fake game folder in <build dir>/cfgtest and checks the Mods folders (file
# identification, checks, wrong folders), per-mod install and removal, backups, graphics modes, ReShade settings per
# mode, SCSKiller's recorder, pak mods, Restore vanilla, Uninstall, moving from FF7R Configurator 3.x, Engine.ini blocks,
# presets and the in-game options file. Needs wine64.
ROOT="$(cd "$(dirname "$0")/../.." && pwd)"
B="$(cd "${1:?usage: configurator_tests.sh <build dir>}" && pwd)"
export WINEDEBUG=-all
export MATERIA_TEST_NVDRIVER=61664          # an NVIDIA PC with a current driver, whatever runs the tests
WINE="${WINE:-wine64}"          # set WINE=/usr/lib/wine/wine64 if wine64 is not on PATH
T=$B/cfgtest; M=$T/Materia; MD=$M/Mods; G=$T/game/End/Binaries/Win64; D=$T/docs
E="$D/My Games/FINAL FANTASY VII REMAKE/Saved/Config/WindowsNoEditor/Engine.ini"; PK="$T/game/End/Content/Paks/~mods"
rm -rf "$T"; mkdir -p "$G" "$D" "$M" "$T/shared"
export MATERIA_HOME="$("$WINE" winepath -w "$T/shared" | tr -d '\r')"   # the shared Materia.ini, kept out of the real profile
GW="$("$WINE" winepath -w "$G" | tr -d '\r')"; DW="$("$WINE" winepath -w "$D" | tr -d '\r')"
FAIL=0
ok()   { echo "PASS $*"; }
bad()  { echo "FAIL $*"; FAIL=$((FAIL+1)); }
check(){ local d="$1"; shift; if eval "$@"; then ok "$d"; else bad "$d   [$*]"; fi; }
runw() { local gw="$1"; shift; ( cd $M && timeout 120 "$WINE" "$M/Materia.exe" --dir "$gw" --docs "$DW" "$@" ); RC=$?; tr -d '\r' < $M/materia_cli.log > $T/cli.log; }
run()  { runw "$GW" "$@"; }
iniget(){ tr -d '\r' < $G/ff7r_loader.ini | awk -F= -v s="[$1]" -v k="$2" '$0==s{f=1;next} /^\[/{f=0} f&&$1==k{print substr($0,length(k)+2)}'; }
owned(){ tr -d '\r' < $G/materia/installed.txt | OW="G\\$1" awk -F'\t' '$1=="F"&&$3==ENVIRON["OW"]{print $2}'; }   # owned <path in Win64>

ln "$B/ff7remake_.exe" $G/ff7remake_.exe 2>/dev/null || cp "$B/ff7remake_.exe" $G/; cp "$B/version.dll" "$B/Materia.exe" $M/
mkdir -p $T/game/.egstore

# luma3 <dir>: a stand-in Luma 3.x download (dxgi.dll is Luma itself, its files under Luma\Bin and Luma\Shaders)
luma3(){ mkdir -p "$1/Luma/Bin/DXC" "$1/Luma/Bin/DLSS" "$1/Luma/Shaders"; printf LUMADXGI > "$1/dxgi.dll"; printf DXC > "$1/Luma/Bin/DXC/dxcompiler.dll"
         printf LUMADLSS > "$1/Luma/Bin/DLSS/nvngx_dlss.dll"; printf hlsl > "$1/Luma/Shaders/a.hlsl"; }
# iniput <file> <section> <key> <value>: sets a key the way an older Materia wrote it
iniput(){ python3 -I - "$@" <<'PY'
import sys
p, sec, key, val = sys.argv[1:5]
try: t = open(p, newline='').read()
except FileNotFoundError: t = ''
head = '[' + sec + ']'
if head not in t: t += '\r\n' + head + '\r\n'
t = t.replace(head + '\r\n', head + '\r\n' + key + '=' + val + '\r\n', 1)
open(p, 'w', newline='').write(t)
PY
}
# record <mod> <dest> <file>: an entry an older Materia wrote in installed.txt for a file it put in the game
record(){ mkdir -p $G/materia; printf 'F\t%s\t%s\t%s\r\n' "$1" "$2" "$(sha256sum < "$3" | cut -c1-64)" >> $G/materia/installed.txt; }

echo "== T1 first run: no mods; the folders of retired rows tidied"
mkdir -p $MD/DLSS-NR/rhi $MD/OptiScaler $MD/DLSS5 $MD/Streamline; printf NROLD > $MD/DLSS-NR/rhi/nvngx_dlssnr.dll
run --apply
check "T1 rc 0" '[ $RC -eq 0 ]'
check "T1 mode Off" '[ "$(iniget Stack Mode)" = Off ]'
check "T1 Mods folders made, one per row" '[ -d $MD/Luma -a -d $MD/RenoDX -a -d $MD/Async -a -d $MD/ReShade -a -d $MD/NVIDIA -a -d $MD/FF7RemakeFix -a -d $MD/SCSKiller -a ! -e $MD/Movies60 ]'
check "T1 old DLSS-NR download moved into NVIDIA files, empty retired folders gone" '[ "$(cat $MD/NVIDIA/DLSS-NR/rhi/nvngx_dlssnr.dll)" = NROLD -a ! -e $MD/DLSS-NR -a ! -e $MD/OptiScaler -a ! -e $MD/DLSS5 -a ! -e $MD/Streamline -a ! -e $MD/DLSS -a ! -e $MD/FOVPlus ]'
rm -rf $MD/NVIDIA/*
check "T1 loader installed as xinput1_3.dll and listed" 'cmp -s $G/xinput1_3.dll $M/version.dll && [ "$(owned xinput1_3.dll)" = Loader -a ! -e $G/version.dll ]'
cp $M/version.dll $T/version.dll.orig; printf X >> $M/version.dll         # a newer Materia build
run --apply
check "T1 newer loader replaces the installed one" 'cmp -s $G/xinput1_3.dll $M/version.dll'
cp $T/version.dll.orig $M/version.dll; run --apply
check "T1 game folder remembered in Data" 'grep -q "Game=" $M/Data/Materia.ini && [ ! -e $M/Materia.ini ]'
check "T1 three cvar files" '[ -f $G/ff7_cvars.txt -a -f $G/ff7_cvars_dx11.txt -a -f $G/ff7_cvars_dx12.txt ]'
check "T1 Engine.ini has tearing for game-default mode" 'grep -q "r.D3D12.UseAllowTearing=1" "$E"'

echo "== T2 folder checks"
run --status
check "T2 empty" 'grep -q "^Luma: Empty" $T/cli.log'
printf zip > "$MD/Luma/Luma-Final_Fantasy_VII_Remake.zip"
run --status
check "T2 zip not unzipped" 'grep -q "^Luma: Unzip Luma-Final_Fantasy_VII_Remake.zip here" $T/cli.log'
L=$MD/Luma/Luma-Final_Fantasy_VII_Remake; luma3 "$L"
printf r > $L/README.txt; printf x > $L/foo.dat; printf MZ > $L/setup.exe
run --status
check "T2 wrapper folder skipped, unverified build" 'grep -q "^Luma: Unverified: " $T/cli.log'
check "T2 unknown and program files reported" 'grep "^Luma:" $T/cli.log | grep -q "left out: foo.dat" && grep "^Luma:" $T/cli.log | grep -q "programs: .*setup.exe"'
cp -r $L/dxgi.dll $L/Luma $MD/Async/
run --status
check "T2 wrong folder" 'grep -q "^Async: Wrong folder: Luma files" $T/cli.log'
rm -rf $MD/Async/*

echo "== T3 enable Luma 3.x"
run --mod-install Luma --stack DX11
check "T3 unverified refused without consent" '[ $RC -ne 0 ] && grep -q "unverified files" $T/cli.log && [ ! -e $G/dxgi.dll ]'
run --mod-install Luma --allow-unverified --stack DX11
check "T3 rc 0" '[ $RC -eq 0 ] && grep -q "Luma enabled" $T/cli.log'
check "T3 files in place" '[ "$(cat $G/dxgi.dll)" = LUMADXGI -a -f $G/Luma/Bin/DXC/dxcompiler.dll -a -f $G/Luma/Shaders/a.hlsl -a "$(cat $G/Luma/Bin/DLSS/nvngx_dlss.dll)" = LUMADLSS -a ! -e $G/nvngx_dlss.dll ]'
check "T3 extras left out" '[ ! -e $G/foo.dat -a ! -e $G/setup.exe -a ! -e $G/README.txt ]'
check "T3 listed as Luma's" '[ "$(owned dxgi.dll)" = Luma -a "$(owned "Luma\\Shaders\\a.hlsl")" = Luma ]'
check "T3 enabled" '[ "$(iniget Mods Luma)" = 1 ]'
run --apply --stack DX11
check "T3 apply keeps it" '[ $RC -eq 0 -a "$(iniget Stack Mode)" = DX11 -a -f $G/Luma/Shaders/a.hlsl ]'
check "T3 Engine.ini tearing block removed (DX11)" '! grep -q "UseAllowTearing" "$E"'
run --status --stack DX11
check "T3 status: trusted by you, Enabled" 'grep -q "^Luma: Trusted by you | Enabled |" $T/cli.log'

echo "== T4 Async: verified hash, mode switch"
if [ -f "$B/fixtures/d3d12.dll" ]; then cp "$B/fixtures/d3d12.dll" $MD/Async/; VER=1; else printf ASYNC > $MD/Async/d3d12.dll; VER=0; fi
printf r > $MD/Async/readme.txt
run --status
check "T4 audited build recognized" '[ $VER -eq 0 ] || grep -q "^Async: Verified (Nexus 2130)" $T/cli.log'
run --mod-install Async --allow-unverified --stack DX11
check "T4 waits for its mode" '[ $RC -eq 0 -a ! -e $G/d3d12.dll ] && grep -q "goes in when you use DX12" $T/cli.log'
run --apply --stack DX12
check "T4 d3d12 in" 'cmp -s $G/d3d12.dll $MD/Async/d3d12.dll'
check "T4 Luma out" '[ ! -e $G/Luma -a ! -e $G/dxgi.dll ]'
run --apply --stack DX11
check "T4 back to DX11" '[ ! -e $G/d3d12.dll -a "$(cat $G/dxgi.dll)" = LUMADXGI ]'

echo "== T5 RenoDX: ReShade from the ReShade row, original kept, ReShade settings per mode"
run --apply --stack DX12
printf MYDXGI > $G/dxgi.dll
printf reno > $MD/RenoDX/renodx-ff7remake.addon64
run --mod-install RenoDX --allow-unverified --stack DX12
check "T5 RenoDX without a ReShade download: says so" '[ -f $G/renodx-ff7remake.addon64 -a "$(cat $G/dxgi.dll)" = MYDXGI ] && grep -q "RenoDX needs ReShade" $T/cli.log'
printf RSDXGI > $MD/ReShade/dxgi.dll
run --apply --stack DX12 --allow-unverified
check "T5 RenoDX in, ReShade's download loads it (row not enabled)" '[ -f $G/renodx-ff7remake.addon64 -a "$(cat $G/dxgi.dll)" = RSDXGI -a "$(owned dxgi.dll)" = RenoDX ]'
check "T5 original dxgi kept" '[ "$(cat $G/materia/backup/G/dxgi.dll)" = MYDXGI ]'
check "T5 Streamline note" 'grep -q "need NVIDIA Streamline" $T/cli.log'
MATERIA_TEST_NVDRIVER=0 run --apply --stack DX12
check "T5 AMD or Intel graphics: nothing about NVIDIA Streamline" '[ $RC -eq 0 ] && ! grep -q "Streamline" $T/cli.log'
run --status --stack DX12
check "T5 with RenoDX on, ReShade's row says RenoDX uses it" 'grep "^ReShade:" $T/cli.log | grep -q " | In the game, for RenoDX"'
printf 'renoini' > $G/ReShade.ini
run --mod-install ReShade --allow-unverified --stack DX11
check "T5 DX12 ReShade settings stored" '[ "$(cat $G/materia/reshade/DX12/ReShade.ini)" = renoini ] && ! grep -q renoini $G/ReShade.ini'
check "T5 DX11: Luma is dxgi.dll, ReShade beside it as ReShade64.dll" '[ "$(cat $G/dxgi.dll)" = LUMADXGI -a "$(owned dxgi.dll)" = Luma -a "$(cat $G/ReShade64.dll)" = RSDXGI ]'
printf 'lumaini' > $G/ReShade.ini
run --apply --stack DX12
check "T5 settings swap" '[ "$(cat $G/ReShade.ini)" = renoini -a "$(owned dxgi.dll)" = ReShade ] && head -1 $G/materia/reshade/DX11/ReShade.ini | grep -q "^lumaini"'
printf '[renodx-preset1]\r\nFXBloom=50\r\nToneMapType=3\r\n\r\n[renodx-preset2]\r\nFXVignette=50\r\n' > $G/ReShade.ini
run --apply --stack DX12 --set Bloom=1 --set Vignette=1
rx(){ tr -d '\r' < $G/ReShade.ini | grep -c "^$1\$"; }
check "T5 Materia's Bloom and Vignette win over RenoDX's, in every preset" '[ $RC -eq 0 -a "$(rx FXBloom=0)" = 2 -a "$(rx FXVignette=0)" = 2 -a "$(rx ToneMapType=3)" = 1 ]'
run --apply --stack DX12 --set Bloom=0 --set Vignette=0
check "T5 Game default: RenoDX's own default again, its other settings kept" '[ $RC -eq 0 ] && ! grep -q "^FXBloom\|^FXVignette" $G/ReShade.ini && [ "$(rx ToneMapType=3)" = 1 ]'
printf '[GENERAL]\r\nX=1\r\n[INPUT]\r\nKeyScreenshot=0,0,0,0\r\n[SCREENSHOT]\r\nSavePath=.\\shots\r\n' > $G/ReShade.ini
run --apply --stack DX11
check "T5 the player's ReShade keys follow to the other mode, its own settings stay" 'tr -d "\r" < $G/ReShade.ini | grep -qx "KeyScreenshot=0,0,0,0" && tr -d "\r" < $G/ReShade.ini | grep -qx "SavePath=.\\\\shots" && head -1 $G/ReShade.ini | grep -q "^lumaini" && ! grep -q "^X=1" $G/ReShade.ini'
run --mod-remove ReShade --stack DX11
check "T5 ReShade disabled: ReShade64.dll out, its DX11 settings stored" '[ ! -e $G/ReShade64.dll -a ! -e $G/ReShade.ini -a "$(cat $G/dxgi.dll)" = LUMADXGI ] && head -1 $G/materia/reshade/DX11/ReShade.ini | grep -q "^lumaini"'
run --apply --stack DX12; printf 'renoini' > $G/ReShade.ini
run --mod-remove RenoDX --stack DX12
check "T5 remove puts the original back" '[ $RC -eq 0 -a "$(cat $G/dxgi.dll)" = MYDXGI -a ! -e $G/renodx-ff7remake.addon64 -a ! -e $G/materia/backup/G/dxgi.dll ] && grep -q "RenoDX disabled" $T/cli.log'
check "T5 ReShade settings stored when no ReShade" '[ ! -e $G/ReShade.ini -a "$(cat $G/materia/reshade/DX12/ReShade.ini)" = renoini ]'
rm $G/dxgi.dll

echo "== T6 retired mods: what an older Materia put in comes out on Apply, their [Mods] keys go"
run --apply --stack DX11
mkdir -p $G/OptiScaler; printf OPTI > $G/OptiScaler/OptiScaler.dll; printf '[Upscalers]\r\n' > $G/OptiScaler.ini; printf D5 > $G/renodx-dlss5.addon64
mkdir -p "$PK"; printf fovpak > "$PK/FOVPlus_P.pak"
record OptiScaler 'G\OptiScaler\OptiScaler.dll' $G/OptiScaler/OptiScaler.dll; record OptiScaler 'G\OptiScaler.ini' $G/OptiScaler.ini
record DLSS5 'G\renodx-dlss5.addon64' $G/renodx-dlss5.addon64; record FOVPlus 'P\FOVPlus_P.pak' "$PK/FOVPlus_P.pak"
for k in OptiScaler DLSS5 FOVPlus Streamline; do iniput $G/ff7r_loader.ini Mods $k 1; done
mkdir -p $MD/OptiScaler; printf keepme > $MD/OptiScaler/OptiScaler.dll
run --apply --stack DX11
check "T6 OptiScaler, the DLSS 5 add-on and FOV Plus out of the game and the list" '[ $RC -eq 0 -a ! -e $G/OptiScaler -a ! -e $G/OptiScaler.ini -a ! -e $G/renodx-dlss5.addon64 -a ! -e "$PK/FOVPlus_P.pak" ] && ! tr -d "\r" < $G/materia/installed.txt | grep -q "OptiScaler\|DLSS5\|FOVPlus"'
check "T6 Luma 3.x untouched" '[ "$(cat $G/dxgi.dll)" = LUMADXGI -a -f $G/Luma/Shaders/a.hlsl ]'
check "T6 retired keys gone, an old Streamline row turns NVIDIA files on" '[ -z "$(iniget Mods OptiScaler)" -a -z "$(iniget Mods DLSS5)" -a -z "$(iniget Mods FOVPlus)" -a -z "$(iniget Mods Streamline)" -a "$(iniget Mods NVIDIA)" = 1 ]'
check "T6 a retired mod's download is left alone" '[ "$(cat $MD/OptiScaler/OptiScaler.dll)" = keepme ]'
run --status --stack DX11
check "T6 the NVIDIA files row starts empty" 'grep -q "^NVIDIA: Empty" $T/cli.log'
rm -rf $MD/OptiScaler; run --mod-remove NVIDIA --stack DX11

echo "== T7 NVIDIA files: nested folders, newer DLSS wins; used by RenoDX (DX12) and Luma 3.x (DX11)"
run --mod-install RenoDX --stack DX12
mkdir -p $MD/NVIDIA/sl-2.13/bin/x64; S=$MD/NVIDIA/sl-2.13/bin/x64
printf SLI > $S/sl.interposer.dll; printf SLC > $S/sl.common.dll; printf SLDLSS > $S/nvngx_dlss.dll; printf NR > $S/nvngx_dlssnr.dll
run --mod-install NVIDIA --allow-unverified --stack DX12
check "T7 files in (DX12, for RenoDX)" '[ "$(cat $G/sl.interposer.dll)" = SLI -a "$(cat $G/nvngx_dlss.dll)" = SLDLSS -a -f $G/nvngx_dlssnr.dll -a "$(owned sl.interposer.dll)" = NVIDIA ]'
check "T7 no Streamline or DLSS 5 note now" '! grep -q "need NVIDIA Streamline\|DLSS 5 needs nvngx_dlssnr" $T/cli.log'
run --apply --stack DX11
check "T7 DX11 with Luma 3.x: DLSS into Luma\\Bin, no Streamline or DLSS 5 file" '[ "$(cat $G/Luma/Bin/DLSS/nvngx_dlss.dll)" = SLDLSS -a ! -e $G/sl.interposer.dll -a ! -e $G/nvngx_dlssnr.dll -a ! -e $G/nvngx_dlss.dll ]'
run --mod-remove NVIDIA --stack DX11
check "T7 disabled: Luma's DLSS back" '[ "$(cat $G/Luma/Bin/DLSS/nvngx_dlss.dll)" = LUMADLSS ]'
run --mod-remove Luma --stack DX11
run --status --stack DX11
check "T7 DX11 without Luma: NVIDIA files say why they're not used" 'grep "^NVIDIA:" $T/cli.log | grep -q "| Needs Luma"'
run --mod-install Luma --stack DX11

echo "== T7b Streamline SDK layout (bin\\x64 beside include, docs, development), DLSS 5 runtime beside it"
rm -rf $MD/NVIDIA/sl-2.13
R=$MD/NVIDIA/streamline-sdk-v2.14.16; mkdir -p $R/bin/x64/development $R/include $R/docs $R/lib/x64
printf SLI2 > $R/bin/x64/sl.interposer.dll; printf SLC2 > $R/bin/x64/sl.common.dll; printf SLDG > $R/bin/x64/nvngx_dlssg.dll
printf DEVI > $R/bin/x64/development/sl.interposer.dll; printf DEVX > $R/bin/x64/development/sl.extra.dll
printf h > $R/include/sl.h; printf l > $R/lib/x64/sl.interposer.lib; printf d > $R/docs/guide.md; printf lic > $R/license.txt
run --mod-install NVIDIA --allow-unverified --stack DX12
check "T7b SDK files flat, release builds only" '[ "$(cat $G/sl.interposer.dll)" = SLI2 -a "$(cat $G/nvngx_dlssg.dll)" = SLDG -a ! -e $G/sl.extra.dll -a ! -e $G/bin -a ! -e $G/sl.h -a ! -e $G/sl.interposer.lib ]'
check "T7b RenoDX's DLSS 5 still needs the runtime" 'grep -q "DLSS 5 needs nvngx_dlssnr.dll" $T/cli.log'
mkdir -p "$MD/NVIDIA/compat-fp16-310.9.16"; printf PATCHEDNR > "$MD/NVIDIA/compat-fp16-310.9.16/nvngx_dlssnr.dll"
run --apply --allow-unverified --stack DX12
check "T7b DLSS 5 runtime in" '[ "$(cat $G/nvngx_dlssnr.dll)" = PATCHEDNR -a "$(owned nvngx_dlssnr.dll)" = NVIDIA ] && ! grep -q "DLSS 5 needs nvngx_dlssnr" $T/cli.log'
export MATERIA_TEST_NVDRIVER=61088; run --apply --stack DX12
check "T7b DLSS 5 on an older NVIDIA driver: says which one it needs and which one this PC has" 'grep -q "needs NVIDIA driver 616.64 or newer, and this PC has 610.88" $T/cli.log'
export MATERIA_TEST_NVDRIVER=61664; run --apply --stack DX12
check "T7b driver 616.64: no driver note" '! grep -q "needs NVIDIA driver" $T/cli.log'
cp $B/fixtures/ngx/nvngx_dlss_2.13.dll $G/sl.interposer.dll; run --apply --stack DX12
check "T7b Streamline 2.13 in the game: DLSS 5 needs 2.14" 'grep -q "needs NVIDIA Streamline 2.14 or newer" $T/cli.log'
cp $B/fixtures/ngx/nvngx_dlss_2.14.dll $G/sl.interposer.dll; run --apply --stack DX12
check "T7b Streamline 2.14: no note" '! grep -q "Streamline 2.14 or newer" $T/cli.log'
printf SLI2 > $G/sl.interposer.dll
run --mod-remove NVIDIA --stack DX12
check "T7b all out" '[ ! -e $G/nvngx_dlssnr.dll -a ! -e $G/sl.interposer.dll -a ! -e $G/nvngx_dlssg.dll ]'
rm -rf $MD/NVIDIA/*

echo "== T7d DLSS SDK: the release nvngx_dlss.dll, never the dev build"
mkdir -p $MD/NVIDIA/DLSS-310.9/lib/Windows_x86_64/rel $MD/NVIDIA/DLSS-310.9/lib/Windows_x86_64/dev
printf NEWDLSS > $MD/NVIDIA/DLSS-310.9/lib/Windows_x86_64/rel/nvngx_dlss.dll; printf DEVDLSS > $MD/NVIDIA/DLSS-310.9/lib/Windows_x86_64/dev/nvngx_dlss.dll
run --mod-install NVIDIA --allow-unverified --stack DX11
check "T7d release DLSS where Luma loads it" '[ "$(cat $G/Luma/Bin/DLSS/nvngx_dlss.dll)" = NEWDLSS -a "$(owned "Luma\\Bin\\DLSS\\nvngx_dlss.dll")" = NVIDIA ]'
run --mod-remove NVIDIA --stack DX11
check "T7d Luma's DLSS back" '[ "$(cat $G/Luma/Bin/DLSS/nvngx_dlss.dll)" = LUMADLSS -a "$(owned "Luma\\Bin\\DLSS\\nvngx_dlss.dll")" = Luma ]'

echo "== T7e NVIDIA files: several versions, the newest of each wins"
FX=$B/fixtures/ngx
if [ -f $FX/nvngx_dlss_310.5.dll ]; then
    rm -rf $MD/NVIDIA/*; mkdir -p $MD/NVIDIA/310.5 $MD/NVIDIA/310.6 $MD/NVIDIA/old
    cp $FX/nvngx_dlss_310.5.dll $MD/NVIDIA/310.5/nvngx_dlss.dll; cp $FX/nvngx_dlss_310.6.dll $MD/NVIDIA/310.6/nvngx_dlss.dll
    cp $FX/nvngx_dlss_310.5.dll $MD/NVIDIA/310.5/nvngx_dlssg.dll; cp $FX/nvngx_dlss_310.5.dll $MD/NVIDIA/old/nvngx_dlss.dll
    cp $FX/nvngx_dlss_2.13.dll $MD/NVIDIA/old/sl.interposer.dll; cp $FX/nvngx_dlss_2.14.dll $MD/NVIDIA/310.6/sl.interposer.dll
    run --mod-install NVIDIA --allow-unverified --stack DX12
    check "T7e newest SR and Streamline, from different folders" 'cmp -s $G/nvngx_dlss.dll $FX/nvngx_dlss_310.6.dll && cmp -s $G/nvngx_dlssg.dll $FX/nvngx_dlss_310.5.dll && cmp -s $G/sl.interposer.dll $FX/nvngx_dlss_2.14.dll'
    run --status --stack DX12
    check "T7e versions shown" 'grep -q "^DLSS in the game: SR 310.6.0 (NVIDIA), FG 310.5.0 (NVIDIA)" $T/cli.log && grep "^NVIDIA:" $T/cli.log | grep -q "SR 310.6.0" && grep "^NVIDIA:" $T/cli.log | grep -q "Streamline 2.14.0"'
    run --mod-remove NVIDIA --stack DX12
    check "T7e removed" '[ ! -e $G/nvngx_dlss.dll -a ! -e $G/nvngx_dlssg.dll -a ! -e $G/sl.interposer.dll ]'
    rm -rf $MD/NVIDIA/*
else echo "SKIP T7e (no fixtures/ngx)"; fi
run --mod-remove RenoDX --stack DX12

echo "== T8 SCSKiller's recorder"
run --apply --stack DX12
check "T8 Async in" 'cmp -s $G/d3d12.dll $MD/Async/d3d12.dll'
printf SCSREC > $G/d3d12.dll; printf x > $G/scskiller.ini
run --apply --stack DX12
check "T8 recorder kept" '[ "$(cat $G/d3d12.dll)" = SCSREC ] && grep -q "recorder uses d3d12.dll" $T/cli.log'
run --apply --stack DX11
check "T8 recorder kept in DX11" '[ "$(cat $G/d3d12.dll)" = SCSREC ]'
rm $G/scskiller.ini $G/d3d12.dll
run --apply --stack DX12
check "T8 Async back after recorder" 'cmp -s $G/d3d12.dll $MD/Async/d3d12.dll'

echo "== T10 restore vanilla"
printf 'xxFFVIIHookxx' > $G/xinput1_3.dll; printf vanilla > $G/steam_api64.dll; mkdir -p $G/Movies; printf m > $G/Movies/a.bk2
printf other > "$PK/other_P.pak"
SAV="$D/My Games/FINAL FANTASY VII REMAKE/Steam/123"; mkdir -p "$SAV"; printf save > "$SAV/ff7remakedevice.sav"
run --apply --stack DX12
ls $G | grep -v "^ReShade" | sort > $T/before.ls
run --restore-vanilla --stack DX12
check "T10 rc 0" '[ $RC -eq 0 ]'
check "T10 game files kept" '[ -f $G/ff7remake_.exe -a -f $G/steam_api64.dll -a -f $G/Movies/a.bk2 ]'
check "T10 saves kept" '[ "$(cat "$SAV/ff7remakedevice.sav")" = save ]'
check "T10 nothing else left" '[ -z "$(ls $G | grep -v "^ff7r_\|^ff7_\|^materia$\|^Movies$\|^ff7remake_.exe$\|^steam_api64.dll$")" ]'
check "T10 ~mods empty, other pak set aside" '[ -z "$(ls "$PK" 2>/dev/null)" ] && ls $G/materia/set-aside/*/Paks/other_P.pak >/dev/null'
check "T10 FFVIIHook kept as the loader's original" '[ "$(cat $G/materia/backup/G/xinput1_3.dll)" = xxFFVIIHookxx ]'
check "T10 Engine.ini block gone" '! grep -q "Materia" "$E"'
run --status
check "T10 status says vanilla" 'grep -q "^VANILLA" $T/cli.log && grep -q "^Loader: Included | Off (vanilla)" $T/cli.log'
run --apply --stack DX12
check "T10 apply puts Materia's files back" '[ $RC -eq 0 -a -f $G/xinput1_3.dll -a -f $G/d3d12.dll ] && grep -q "Materia" "$E"'
check "T10 same folder as before" 'diff <(ls $G | grep -v "^ReShade" | sort) $T/before.ls'

echo "== T11 Engine.ini: UTF-16, existing sections, idempotent, removal, 3.x blocks"
python3 -c "
import sys
t='[Core.System]\r\nPaths=../../../End/Content\r\n\r\n[SystemSettings]\r\n; >>> FF7R Configurator (managed block: Apply replaces everything up to the end marker)\r\nr.Old=1\r\n; <<< FF7R Configurator\r\nr.Foo=1\r\n'
open(sys.argv[1],'wb').write(b'\xff\xfe'+t.encode('utf-16-le'))" "$E"
run --apply --stack DX12 --set ALT=1 --set ShaderLoad=1 --set PSOCache=1 --set FrameQueue=2
u16(){ python3 -c "import sys; b=open(sys.argv[1],'rb').read(); print(b[2:].decode('utf-16-le'))" "$E"; }
u16 > $T/e1.txt
check "T11 UTF-16 kept" 'head -c2 "$E" | od -An -tx1 | grep -q "ff fe"'
check "T11 user line kept, 3.x block replaced" 'grep -q "r.Foo=1" $T/e1.txt && ! grep -q "r.Old=1" $T/e1.txt && ! grep -q "FF7R Configurator" $T/e1.txt'
check "T11 ALT section" 'grep -q "^\[/Script/Engine.StreamingSettings\]" $T/e1.txt && grep -q "s.AsyncLoadingThreadEnabled=True" $T/e1.txt'
check "T11 frame queue" 'grep -q "RHI.MaximumFrameLatency=1" $T/e1.txt && grep -q "D3D12.MaximumFrameLatency=1" $T/e1.txt'
run --apply --stack DX12 --set ALT=1 --set ShaderLoad=1 --set PSOCache=1 --set FrameQueue=2
u16 > $T/e2.txt
check "T11 idempotent" 'cmp -s $T/e1.txt $T/e2.txt'
run --apply --stack DX11 --set ALT=0 --set ShaderLoad=0 --set PSOCache=0 --set FrameQueue=0
u16 > $T/e3.txt
check "T11 blocks removed" '! grep -q "Materia" $T/e3.txt && grep -q "r.Foo=1" $T/e3.txt'
printf '[SystemSettings]\r\n; >>> Materia (managed block: Apply replaces everything up to the end marker)\r\nr.D3D12.UseAllowTearing=1\r\n\r\nr.Mine=2\r\n[Other]\r\nx=1\r\n' > "$E"
run --apply --stack DX11
check "T11 missing end marker: own line kept" 'grep -q "r.Mine=2" "$E" && grep -q "^x=1" "$E" && ! grep -q "UseAllowTearing" "$E"'

echo "== T12 render size check, custom resolution"
run --apply --stack DX11 --set Upscale=1 --set Resolution=6
check "T12 5K DLAA warns" 'grep -q "above the 4096 px limit" $T/cli.log'
run --apply --stack DX11 --set Upscale=2 --set Resolution=6
check "T12 5K DLSS Q fine" '! grep -q "4096 px" $T/cli.log'
check "T12 SetRes line" 'grep -q "once: r.SetRes 5120x2880wf" $G/ff7_cvars_dx11.txt'
run --apply --stack DX11 --set Upscale=1 --set Resolution=7 --custom 3440x1440 --set Fullscreen=1
check "T12 custom + exclusive" 'grep -q "once: r.SetRes 3440x1440f" $G/ff7_cvars_dx11.txt && grep -q "once: r.SetRes 3440x1440wf" $G/ff7_cvars_dx12.txt'
check "T12 exclusive in loader ini (DX11)" '[ "$(iniget Features ExclusiveFullscreen)" = 1 ]'
run --apply --stack DX12 --set Fullscreen=1
check "T12 exclusive off for DX12" '[ "$(iniget Features ExclusiveFullscreen)" = 0 ]'
run --apply --stack DX11 --set Resolution=7 --custom nonsense
check "T12 bad custom refused" '[ $RC -ne 0 ] && grep -q "Custom resolution must look like" $T/cli.log'
run --apply --stack DX11 --set Resolution=0 --set Fullscreen=0 --custom 3440x1440

echo "== T12b render scale presets and custom percentage, DLSS model, vignette"
run --apply --stack DX11 --set Upscale=3
check "T12b Balanced 58%" 'grep -q "r.DynamicRes.MinScreenPercentage 58" $G/ff7_cvars_dx11.txt && grep -q "r.DynamicRes.MaxScreenPercentage 58" $G/ff7_cvars_dx11.txt'
check "T12b fixed scale forces dynamic res on (mode 2)" 'grep -q "r.DynamicRes.OperationMode 2" $G/ff7_cvars_dx11.txt && grep -q "r.DynamicRes.PausingDenied 1" $G/ff7_cvars_dx11.txt && grep -q "r.DynamicRes.CPUBoundScreenPercentage 58" $G/ff7_cvars_dx11.txt && ! grep -q "r.DynamicRes.OperationMode 1" $G/ff7_cvars_dx11.txt'
run --apply --stack DX11 --set Upscale=6 --scale 60
check "T12b custom 60%" 'grep -q "r.DynamicRes.MinScreenPercentage 60" $G/ff7_cvars_dx11.txt && [ "$(iniget Configurator RenderScale)" = 60 ]'
check "T12b custom 60% mode 2" 'grep -q "r.DynamicRes.OperationMode 2" $G/ff7_cvars_dx11.txt && grep -q "r.DynamicRes.CPUBoundScreenPercentage 60" $G/ff7_cvars_dx11.txt'
run --apply --stack DX11 --set Upscale=6 --scale 77
check "T12b Luma custom 77% refused" '[ $RC -ne 0 ] && grep -q "33 to 67%, or 100" $T/cli.log'
run --apply --stack DX12 --set ResScale=5 --scale 85
check "T12b no-Luma custom 85% allowed" '[ $RC -eq 0 ] && grep -q "r.DynamicRes.MinScreenPercentage 85" $G/ff7_cvars_dx12.txt'
run --apply --stack DX11 --set Upscale=6 --scale 20
check "T12b custom 20% refused" '[ $RC -ne 0 ] && grep -q "Render scale must be" $T/cli.log'
run --apply --stack DX12 --set ResScale=5 --scale 100
check "T12b custom 100% = native (no Luma)" 'grep -q "r.ScreenPercentage 100" $G/ff7_cvars_dx12.txt && grep -q "r.DynamicRes.OperationMode 0" $G/ff7_cvars_dx12.txt'
mkdir -p $G/Luma; printf '[Luma.SuperResolution]\r\nProvider = "Auto"\r\n' > $G/Luma/Luma.toml                    # Luma 3.x writes it on its first run
lt(){ tr -d '\r' < $G/Luma/Luma.toml | grep -c "^$1\$"; }
run --apply --stack DX11 --set Upscale=4 --set DLSSPreset=1 --set Vignette=1
check "T12b Auto model at Performance = M, Luma vignette 0" '[ "$(lt "DlssPreset = \"M\"")" = 1 -a "$(lt "FXVignette = 0")" = 1 ]'
check "T12b vignette cvar" 'grep -q "ShowFlag.Vignette 0" $G/ff7_cvars_dx11.txt && grep -q "ShowFlag.Vignette 0" $G/ff7_cvars_dx12.txt'
run --apply --stack DX11 --set Upscale=5 --set DLSSPreset=1 --set Vignette=0
check "T12b Auto at Ultra Performance = L, vignette back to Luma's" '[ "$(lt "DlssPreset = \"L\"")" = 1 ] && ! grep -q "FXVignette" $G/Luma/Luma.toml && ! grep -q "ShowFlag.Vignette" $G/ff7_cvars_dx11.txt'
run --apply --stack DX11 --set Upscale=2 --set DLSSPreset=3
check "T12b fixed model M" '[ "$(lt "DlssPreset = \"M\"")" = 1 ]'
run --apply --stack DX12 --set DLSSPreset=0
check "T12b Luma.toml follows while DX12 is in use: DLL default takes the key out" '! grep -q "DlssPreset" $G/Luma/Luma.toml && [ "$(lt "Provider = \"Auto\"")" = 1 ]'
run --apply --stack DX11 --set DLSSPreset=9
check "T12b the last model, O, can be picked" '[ $RC -eq 0 -a "$(lt "DlssPreset = \"O\"")" = 1 ] && ! grep -q "bad --set" $T/cli.log'
run --apply --stack DX11 --set DLSSPreset=0
rm -rf $G/Luma
sed -i 's/^Upscale=.*/Upscale=DLSS Performance (49%)\r/' $G/ff7r_loader.ini
run --apply --stack DX11
check "T12b 4.1 choice names still load" 'grep -q "r.DynamicRes.MinScreenPercentage 50" $G/ff7_cvars_dx11.txt'
run --apply --stack DX11 --preset recommended

echo "== T13 hand-made cvar file kept once, presets, notes"
printf 'r.Mine 1\r\n' > $G/ff7_cvars_dx12.txt
run --apply --stack DX11
check "T13 .bak" '[ "$(cat $G/ff7_cvars_dx12.txt.bak)" = "$(printf "r.Mine 1\r\n")" ] && grep -q "Generated by Materia" $G/ff7_cvars_dx12.txt'
run --apply --preset vanilla --stack DX11
check "T13 vanilla preset: empty dx11 payload" '[ $(grep -v "^;" $G/ff7_cvars_dx11.txt | tr -d "\r" | grep -c .) -eq 0 ]'
run --apply --preset recommended --stack DX11
check "T13 recommended matched" 'grep -q "preset match 1" $T/cli.log'
check "T13 recommended shadows" 'grep -q "r.Shadow.MaxResolution 4096" $G/ff7_cvars_dx11.txt'
run --apply --preset highend --stack DX11
check "T13 old highend id = recommended" 'grep -q "preset match 1" $T/cli.log'
check "T13 labels saved" '[ "$(iniget Configurator FrameCap)" = "120 fps (max, for 144 Hz+ VRR)" ]'
check "T13 no HDR peak option" '[ -z "$(iniget Configurator HDRPeak)" ]'
check "T13 recommended FOV 90" '[ "$(iniget FOV Enabled)" = 1 -a "$(iniget FOV Value)" = 90 ]'
sed -i 's/^Value=90/Value=100/' $G/ff7r_loader.ini      # the loader saved an in-game change
run --apply --stack DX11
check "T13 in-game FOV kept by Apply" '[ "$(iniget FOV Value)" = 100 -a "$(iniget Configurator FOV)" = 100 ]'
run --apply --stack DX11 --set FOV=0
check "T13 FOV game default" '[ "$(iniget FOV Enabled)" = 0 ]'
run --apply --preset recommended --stack DX11
printf 'xxFFVIIHookxx' > $G/xinput1_3.dll; printf x > $G/ff7_cvars_test.txt
run --apply --stack DX11
check "T13 FFVIIHook replaced by the loader" 'cmp -s $G/xinput1_3.dll $M/version.dll && grep -q FFVIIHook $G/materia/set-aside/G/xinput1_3.dll'
check "T13 test note" 'grep -q "anti-placebo test is still on" $T/cli.log'
rm -f $G/xinput1_3.dll $G/ff7_cvars_test.txt

echo "== T13b saved presets, FOV keys"
mget(){ tr -d '\r' < $M/Data/Materia.ini | awk -F= -v s="[$1]" -v k="$2" '$0==s{f=1;next} /^\[/{f=0} f&&$1==k{print substr($0,length(k)+2)}'; }
run --apply --preset recommended --stack DX12 --set FrameCap=1 --scale 70 --save-preset "Night run"
check "T13b preset saved with mode and scale" '[ $RC -eq 0 -a "$(mget Presets Count)" = 1 -a "$(mget Preset1 Name)" = "Night run" -a "$(mget Preset1 Stack)" = DX12 -a "$(mget Preset1 RenderScale)" = 70 ]'
check "T13b saved preset selected" '[ "$(iniget Configurator Preset)" = "Night run" -a "$(mget Preset1 FrameCap)" = "$(iniget Configurator FrameCap)" ]'
run --apply --preset recommended --stack DX11
check "T13b built-in preset back" '[ "$(iniget Configurator Preset)" = Recommended -a "$(iniget Configurator Stack)" = DX11 ]'
run --apply --preset "night run"
check "T13b saved preset loads mode and settings" '[ $RC -eq 0 -a "$(iniget Configurator Stack)" = DX12 -a "$(iniget Configurator FrameCap)" = "$(mget Preset1 FrameCap)" -a "$(iniget Configurator Preset)" = "Night run" ]'
run --apply --save-preset Recommended
check "T13b built-in names refused" '[ $RC -ne 0 ] && grep -q "already used" $T/cli.log'
run --apply --stack DX11 --set FrameCap=2 --save-preset "Night run"
check "T13b same name replaces" '[ "$(mget Presets Count)" = 1 -a "$(mget Preset1 Stack)" = DX11 ]'
run --apply --stack DX12 --set FrameCap=1 --save-preset "Day run"
run --rename-preset "Day run" "Night run"
check "T13b rename onto another preset refused" '[ $RC -ne 0 -a "$(mget Preset2 Name)" = "Day run" ]'
run --rename-preset "Day run" "recommended"
check "T13b rename to a built-in name refused" '[ $RC -ne 0 -a "$(mget Preset2 Name)" = "Day run" ]'
run --rename-preset "day run" "Evening"
check "T13b preset renamed, selection follows" '[ $RC -eq 0 -a "$(mget Presets Count)" = 2 -a "$(mget Preset2 Name)" = Evening -a "$(mget Preset2 Stack)" = DX12 -a "$(iniget Configurator Preset)" = Evening ]'
run --apply --preset Evening
check "T13b renamed preset loads" '[ $RC -eq 0 -a "$(iniget Configurator Stack)" = DX12 ]'
run --delete-preset Evening
check "T13b other preset kept after delete" '[ $RC -eq 0 -a "$(mget Presets Count)" = 1 -a "$(mget Preset1 Name)" = "Night run" ]'
run --delete-preset "Night run"
check "T13b preset deleted" '[ $RC -eq 0 -a "$(mget Presets Count)" = 0 -a -z "$(mget Preset1 Name)" -a "$(iniget Configurator Preset)" = Recommended ]'
run --apply --stack DX12 --save-preset "High-end"; run --apply --stack DX12
check "T13b a saved preset may be named High-end" '[ $RC -eq 0 -a "$(iniget Configurator Preset)" = High-end ]'
run --delete-preset "High-end"; run --apply --preset recommended --stack DX11
run --apply --stack DX11 --key KeyRecommended=F11 --key KeyDown=PageDown
check "T13b FOV keys written" '[ $RC -eq 0 -a "$(iniget FOV KeyRecommended)" = F11 -a "$(iniget FOV KeyDown)" = PageDown -a "$(iniget FOV KeyUp)" = F8 -a "$(iniget FOV KeyToggle)" = F9 ]'
run --apply --stack DX11 --key KeyUp=F11
check "T13b same key twice refused" '[ $RC -ne 0 ] && grep -q "used twice" $T/cli.log && [ "$(iniget FOV KeyUp)" = F8 ]'
run --apply --stack DX11
check "T13b FOV keys kept by Apply" '[ "$(iniget FOV KeyRecommended)" = F11 -a "$(iniget FOV KeyDown)" = PageDown ]'
run --apply --preset recommended --stack DX11 --key KeyRecommended=F10 --key KeyDown=F7

echo "== T14 in-game options file (HDR untouched)"
SV="$D/My Games/FINAL FANTASY VII REMAKE/Steam/456"; mkdir -p "$SV"
python3 -c "
import sys; d=bytearray(1056); d[0x10:0x20]=b'COSD'*4; d[0x400:0x410]=b'COSD'*4
d[0x7A]=0xFD; d[0x26B]=1; d[0x26D]=1; d[0x300]=0x55; open(sys.argv[1],'wb').write(d)" "$SV/ff7remakedevice.sav"
cp "$SV/ff7remakedevice.sav" $T/sav.before
byte(){ od -An -tu1 -j $(($2)) -N1 "$1" | tr -d ' '; }
run --apply --stack DX12 --set GameMenu=1
check "T14 note" 'grep -q "In-game options set" $T/cli.log'
check "T14 texture High, 120 fps" '[ $(byte "$SV/ff7remakedevice.sav" 0x26B) = 0 -a $(byte "$SV/ff7remakedevice.sav" 0x26D) = 3 ]'
check "T14 HDR luminance untouched" '[ $(byte "$SV/ff7remakedevice.sav" 0x7A) = 253 ]'
check "T14 unmapped bytes kept" '[ $(byte "$SV/ff7remakedevice.sav" 0x300) = 85 ] && [ $(stat -c %s "$SV/ff7remakedevice.sav") = 1056 ]'
check "T14 backup of the original" 'cmp -s "$SV/ff7remakedevice.sav.ff7r-backup" $T/sav.before'
check "T14 odd file left alone" '[ "$(cat "$SAV/ff7remakedevice.sav")" = save ]'

echo "== T15 uninstall"
run --apply --stack DX12
printf MYDXGI2 > $G/dxgi.dll
run --mod-install RenoDX --allow-unverified --stack DX12
run --uninstall-game --stack DX12
check "T15 rc 0" '[ $RC -eq 0 ]'
check "T15 loader, mods and settings gone" '[ "$(cat $G/xinput1_3.dll)" = xxFFVIIHookxx -a ! -e $G/version.dll -a ! -e $G/d3d12.dll -a ! -e $G/renodx-ff7remake.addon64 -a ! -e $G/ff7r_loader.ini -a ! -e $G/ff7_cvars_dx11.txt -a ! -e $G/materia/installed.txt ]'
check "T15 your own ff7_cvars_dx12.txt from T13 is back" '[ "$(cat $G/ff7_cvars_dx12.txt)" = "$(printf "r.Mine 1\r\n")" -a ! -e $G/ff7_cvars_dx12.txt.bak ]'
check "T15 original put back" '[ "$(cat $G/dxgi.dll)" = MYDXGI2 ]'
check "T15 set-aside files stay" 'ls $G/materia/set-aside/*/Paks/other_P.pak >/dev/null'
check "T15 ~mods clean" '[ -z "$(ls "$PK" 2>/dev/null)" ]'
check "T15 Engine.ini clean, game and Mods kept" '! grep -q "Materia" "$E" && [ -f $G/ff7remake_.exe -a -f $MD/Async/d3d12.dll ]'
rm $G/dxgi.dll

echo "== T16 moving from FF7R Configurator 3.x"
G2=$T/game2/End/Binaries/Win64; mkdir -p $G2/ff7r_stacks/DX11 $G2/ff7r_bundled/Async "$T/game2/End/Content/Paks/~mods"
G2W="$("$WINE" winepath -w "$G2" | tr -d '\r')"
cp $G/ff7remake_.exe $G2/; cp "$B/version.dll" $G2/; printf exe > "$G2/FF7R Configurator.exe"
printf luma > "$G2/ff7r_stacks/DX11/Luma-Final Fantasy VII Remake.addon"; printf OLDDXGI > $G2/ff7r_stacks/DX11/dxgi.dll
printf lumaini3 > $G2/ff7r_stacks/DX11/ReShade.ini; printf oldasync > $G2/d3d12.dll; printf renoini3 > $G2/ReShade.ini
printf pak > "$T/game2/End/Content/Paks/~mods/FF7R_60fps_P.pak"
printf '[Configurator]\r\nVersion=3.9\r\nStack=DX12\r\n[Mods]\r\nLuma=latest-3\r\nMovies60=file: a.pak\r\n' > $G2/ff7r_loader.ini
runw "$G2W" --migrate --stack DX12
check "T16 rc 0" '[ $RC -eq 0 ]'
check "T16 old storage and files aside" '[ ! -e $G2/ff7r_stacks -a -d $G2/materia/old/ff7r_stacks -a "$(cat $G2/materia/old/game/d3d12.dll)" = oldasync -a ! -e $G2/d3d12.dll ]'
check "T16 old app gone" '[ ! -e "$G2/FF7R Configurator.exe" -a ! -e $G2/ff7r_bundled ]'
check "T16 ReShade settings become mode profiles" '[ "$(cat $G2/materia/reshade/DX12/ReShade.ini)" = renoini3 -a "$(cat $G2/materia/reshade/DX11/ReShade.ini)" = lumaini3 ]'
check "T16 mods in use turned on, 60 fps movies retired" 'tr -d "\r" < $G2/ff7r_loader.ini | grep -q "^Luma=1" && tr -d "\r" < $G2/ff7r_loader.ini | grep -q "^Async=1" && ! tr -d "\r" < $G2/ff7r_loader.ini | grep -q "^Movies60=."'
check "T16 old paks aside" '[ -f $G2/materia/old/Paks/FF7R_60fps_P.pak -a -z "$(ls "$T/game2/End/Content/Paks/~mods")" ]'
runw "$G2W" --apply --stack DX12
check "T16 old version.dll loader replaced" '[ ! -e $G2/version.dll ] && cmp -s $G2/xinput1_3.dll $M/version.dll'
check "T16 apply installs from Mods" '[ $RC -eq 0 ] && cmp -s $G2/d3d12.dll $MD/Async/d3d12.dll && [ "$(cat $G2/ReShade.ini 2>/dev/null)" = "" -o ! -e $G2/dxgi.dll ]'

echo "== T17 Mods folder anywhere: mods found by their files, DLSS SDK sorted, trusted files"
LIB="$T/My Mods"; LW="$("$WINE" winepath -w "$LIB" | tr -d '\r')"
LL="$LIB/Luma-Final_Fantasy_VII_Remake (1)"; luma3 "$LL"
SDK="$LIB/DLSS_SDK_310.9.16"; mkdir -p "$SDK/lib/Windows_x86_64/rel" "$SDK/lib/Windows_x86_64/dev" "$SDK/lib/Windows_x86_64/x64" "$SDK/include" "$SDK/tools"
printf SR2 > "$SDK/lib/Windows_x86_64/rel/nvngx_dlss.dll"; printf FG2 > "$SDK/lib/Windows_x86_64/rel/nvngx_dlssg.dll"; printf RR2 > "$SDK/lib/Windows_x86_64/rel/nvngx_dlssd.dll"
printf DEV > "$SDK/lib/Windows_x86_64/dev/nvngx_dlss.dll"; printf lib > "$SDK/lib/Windows_x86_64/x64/nvsdk_ngx_d.lib"; printf h > "$SDK/include/nvsdk_ngx.h"
printf reg > "$SDK/tools/ngx_driver_onscreenindicator.reg"
mkdir -p "$LIB/reshade 6.8" "$LIB/renodx build"; printf RS > "$LIB/reshade 6.8/ReShade64.dll"; printf reno2 > "$LIB/renodx build/renodx-ff7remake.addon64"
runw "$G2W" --mods-dir "$LW" --status
check "T17 folder remembered" 'tr -d "\r" < $M/Data/Materia.ini | grep -q "^Mods=.*My Mods"'
check "T17 a folder per mod made there too" '[ -d "$LIB/Luma" -a -d "$LIB/Async" -a -d "$LIB/NVIDIA" ]'
check "T17 Luma found by its files" 'grep "^Luma:" $T/cli.log | grep -q "in Mods.Luma-Final_Fantasy_VII_Remake (1)"'
check "T17 DLSS SDK, ReShade and RenoDX found" 'grep "^NVIDIA:" $T/cli.log | grep -q "in Mods.DLSS_SDK_310.9.16" && grep "^ReShade:" $T/cli.log | grep -q "in Mods.reshade 6.8" && grep "^RenoDX:" $T/cli.log | grep -q "in Mods.renodx build"'
check "T17 SDK extras not reported" '! grep "^NVIDIA:" $T/cli.log | grep -q "left out"'
runw "$G2W" --mod-install RenoDX --allow-unverified --stack DX12
runw "$G2W" --mod-install NVIDIA --allow-unverified --stack DX12
check "T17 SR and FG from rel, no RR, no dev build" '[ "$(cat $G2/nvngx_dlss.dll)" = SR2 -a "$(cat $G2/nvngx_dlssg.dll)" = FG2 -a ! -e $G2/nvngx_dlssd.dll ]'
runw "$G2W" --status --stack DX12
check "T17 installed files are trusted now" 'grep -q "^NVIDIA: Trusted by you" $T/cli.log'
runw "$G2W" --mod-remove NVIDIA --stack DX12
runw "$G2W" --mod-install NVIDIA --stack DX12
check "T17 trusted files go in without asking" '[ $RC -eq 0 -a "$(cat $G2/nvngx_dlss.dll)" = SR2 ]'
runw "$G2W" --mod-remove NVIDIA --stack DX12
printf 'version https://git-lfs.github.com/spec/v1\noid sha256:abc\nsize 1\n' > "$SDK/lib/Windows_x86_64/rel/nvngx_dlss.dll"
runw "$G2W" --status --stack DX12
check "T17 Git LFS placeholder flagged" 'grep "^NVIDIA:" $T/cli.log | grep -q "Git LFS placeholder"'
rm -rf "$SDK"; SO="$LIB/DLSS 310.9.16 (sorted)"; mkdir -p "$SO/SR" "$SO/RR" "$SO/FG" "$LIB/DLSS-arm/lib/Windows_arm64/rel"
printf SR3 > "$SO/SR/nvngx_dlss.dll"; printf RR3 > "$SO/RR/nvngx_dlssd.dll"; printf FG3 > "$SO/FG/nvngx_dlssg.dll"; printf v > "$SO/versions.txt"
runw "$G2W" --mod-install NVIDIA --allow-unverified --stack DX12
check "T17 DLSSX layout: SR and FG, no RR" '[ "$(cat $G2/nvngx_dlss.dll)" = SR3 -a "$(cat $G2/nvngx_dlssg.dll)" = FG3 -a ! -e $G2/nvngx_dlssd.dll ]'
runw "$G2W" --mod-remove NVIDIA --stack DX12
rm -rf "$SO"; mkdir -p "$LIB/DLSS-arm/lib/Windows_x86_64/rel"; printf ARM > "$LIB/DLSS-arm/lib/Windows_arm64/rel/nvngx_dlss.dll"; printf X64 > "$LIB/DLSS-arm/lib/Windows_x86_64/rel/nvngx_dlss.dll"
runw "$G2W" --mod-install NVIDIA --allow-unverified --stack DX12
check "T17 ARM build skipped" '[ "$(cat $G2/nvngx_dlss.dll)" = X64 ]'
runw "$G2W" --mod-remove NVIDIA --stack DX12
runw "$G2W" --mod-remove RenoDX --stack DX12
runw "$G2W" --mods-dir "" --status
check "T17 back to Materia's own Mods" '! tr -d "\r" < $M/Data/Materia.ini | grep -q "^Mods=" && grep -q "^Mods folder: .*Materia.Mods" $T/cli.log'

echo "== T18 launch flag: -dx11 on the Steam URL only until the loader is proven"
LV="$(grep -ao 'FF7R Loader v[0-9.]*' $M/version.dll | head -1)"
lflag(){ runw "$G2W" --status --stack "$1"; grep '^launch flag:' $T/cli.log; }
setll(){ local ini=$G2/ff7r_loader.ini; tr -d '\r' < $ini | grep -v '^LastLaunch=' | awk -v v="LastLaunch=$1" '{print} $0=="[Configurator]"{print v}' > $ini.t && mv $ini.t $ini; }
rm -f $G2/ff7r_loader.log
check "T18 no log: flag" 'lflag DX11 | grep -q "^launch flag: -dx11 (no loader log yet)"'
check "T18 DX12 modes never need it" 'lflag DX12 | grep -q "^launch flag: none"'
printf '[00:00:00] %s (xinput1_3.dll) | FF7R\r\n[00:00:00] stack: DX11 (Mode=DX11) -> launch flag forced\r\n' "$LV" > $G2/ff7r_loader.log
check "T18 proven log: no flag" 'lflag DX11 | grep -q "^launch flag: none (loader confirmed"'
setll $(( ($(date +%s) + 3600 + 11644473600) * 10000000 ))
check "T18 launch after the log: flag again" 'lflag DX11 | grep -q "^launch flag: -dx11 (the last launch"'
setll 0
printf '[00:00:00] FF7R Loader v0.1 (xinput1_3.dll) | FF7R\r\n[00:00:00] stack: DX11 (Mode=DX11) -> launch flag forced\r\n' > $G2/ff7r_loader.log
check "T18 log from another loader version: flag" 'lflag DX11 | grep -q "^launch flag: -dx11 (loader updated"'
SP=$T/steam; mkdir -p $SP/userdata/42/config
printf '"UserLocalConfigStore"\n{\n\t"apps"\n\t{\n\t\t"1462040"\n\t\t{\n\t\t\t"cloud"\t\t"{x}"\n\t\t\t"LaunchOptions"\t\t"-dx11 -skipintro"\n\t\t}\n\t\t"10"\n\t\t{\n\t\t\t"LaunchOptions"\t\t"-other"\n\t\t}\n\t}\n}\n' > $SP/userdata/42/config/localconfig.vdf
"$WINE" reg add 'HKCU\Software\Valve\Steam' /v SteamPath /d "$("$WINE" winepath -w $SP | tr -d '\r')" /f >/dev/null 2>&1
lflag DX11 >/dev/null
check "T18 Steam launch options read" 'grep -q "^steam options: -dx11 -skipintro$" $T/cli.log'
"$WINE" reg delete 'HKCU\Software\Valve\Steam' /v SteamPath /f >/dev/null 2>&1

echo "== T19 Materia run from a folder without the mods: installed mods stay"
runw "$G2W" --mod-install Async --stack DX12   # T17/T18 left DX11 on
M2=$T/Materia2; mkdir -p $M2; cp $M/Materia.exe $M/version.dll $M2/
( cd $M2 && timeout 120 "$WINE" "$M2/Materia.exe" --dir "$G2W" --docs "$DW" --apply --stack DX12 ); RC=$?; tr -d '\r' < $M2/materia_cli.log > $T/cli.log
check "T19 rc 0, Async kept" '[ $RC -eq 0 ] && cmp -s $G2/d3d12.dll $MD/Async/d3d12.dll'
check "T19 note names it" 'grep -q "Still in the game, though missing from .*Materia2.Mods.*Async Shader Compile" $T/cli.log && ! grep -q "removed" $T/cli.log'
runw "$G2W" --mod-remove Async --stack DX12
check "T19 turning it off still removes it" '[ $RC -eq 0 -a ! -e $G2/d3d12.dll ]'

echo "== T20 shader cache: move to another folder (junction) and back"
LA=$T/lad; mkdir -p $LA/NVIDIA/DXCache/sub; printf a > $LA/NVIDIA/DXCache/a.nvph; printf b > $LA/NVIDIA/DXCache/sub/b.nvph
LAW="$("$WINE" winepath -w "$LA" | tr -d '\r')"; mkdir -p $T/sc; SCW="$("$WINE" winepath -w "$T/sc" | tr -d '\r')"
export MATERIA_LOCALAPPDATA="$LAW"
run --shader-cache "$LAW\\NVIDIA\\DXCache"
check "T20 refuses a folder inside the cache" '[ $RC -ne 0 ] && grep -q "outside the shader cache" $T/cli.log && [ -d $LA/NVIDIA/DXCache -a ! -e "$LA/NVIDIA/DXCache/NVIDIA DXCache" ]'
run --shader-cache "$SCW"
if grep -q "Could not link" $T/cli.log; then        # Wine 9 has no junctions: the move must undo itself completely
    check "T20 (Wine: no junctions) undone, nothing lost" '[ $RC -ne 0 -a "$(cat $LA/NVIDIA/DXCache/a.nvph)" = a -a "$(cat $LA/NVIDIA/DXCache/sub/b.nvph)" = b -a ! -e "$T/sc/NVIDIA DXCache" -a ! -e $LA/NVIDIA/DXCache.materia-move ]'
else
    check "T20 moved" '[ $RC -eq 0 -a "$(cat "$T/sc/NVIDIA DXCache/a.nvph")" = a -a "$(cat "$T/sc/NVIDIA DXCache/sub/b.nvph")" = b ]'
    check "T20 old place links to it" '[ "$(cat $LA/NVIDIA/DXCache/a.nvph)" = a -a ! -e $LA/NVIDIA/DXCache.materia-move ]'
    run --shader-cache default
    check "T20 back to default" '[ $RC -eq 0 -a -d $LA/NVIDIA/DXCache -a "$(cat $LA/NVIDIA/DXCache/sub/b.nvph)" = b -a ! -e "$T/sc/NVIDIA DXCache" ]'
fi
run --shader-cache default
check "T20 default when already there" '[ $RC -eq 0 ] && grep -q "already there" $T/cli.log'
unset MATERIA_LOCALAPPDATA

echo "== T21 settings copy: a new Materia copy elsewhere restores the Mods folder, game folder, trusted files and presets"
SC="$T/settings copy"; SCW="$("$WINE" winepath -w "$SC" | tr -d '\r')"; export MATERIA_SETTINGS_COPY="$SCW"
LIB2="$T/Mod Library"; SO2="$LIB2/DLSS 310.9.16 (sorted)"; mkdir -p "$SO2/SR" "$SO2/RR" "$SO2/FG" "$LIB2/renodx"; printf reno4 > "$LIB2/renodx/renodx-ff7remake.addon64"
printf SR4 > "$SO2/SR/nvngx_dlss.dll"; printf RR4 > "$SO2/RR/nvngx_dlssd.dll"; printf FG4 > "$SO2/FG/nvngx_dlssg.dll"; printf v > "$SO2/versions.txt"
runw "$G2W" --mods-dir "$("$WINE" winepath -w "$LIB2" | tr -d '\r')" --mod-install RenoDX --allow-unverified --stack DX12
runw "$G2W" --mod-install NVIDIA --allow-unverified --stack DX12
runw "$G2W" --apply --stack DX12 --save-preset "Shared one" --settings-copy appdata
check "T21 sorted DLSS installed from the library" '[ $RC -eq 0 -a "$(cat $G2/nvngx_dlss.dll)" = SR4 -a "$(cat $G2/nvngx_dlssg.dll)" = FG4 ]'
check "T21 settings copy written" 'grep -q "^settings copy: .*settings copy" $T/cli.log && tr -d "\r" < "$SC/Materia.ini" | grep -q "^Mods=.*Mod Library" && grep -q "^Game=" "$SC/Materia.ini" && [ -f "$SC/ff7r_loader.ini" ]'
check "T21 nothing written outside the folder otherwise" '[ ! -e $T/shared/Materia.ini ]'
M3="$T/Materia 4.4 (new download)"; mkdir -p "$M3"; cp $M/Materia.exe $M/version.dll "$M3/"
m3(){ ( cd "$M3" && timeout 120 "$WINE" "$M3/Materia.exe" --docs "$DW" "$@" ); RC=$?; tr -d '\r' < "$M3/materia_cli.log" > $T/cli.log; }
m3 --restore-from "$SCW" --status
check "T21 new copy finds the game without --dir" '[ $RC -eq 0 ] && grep -q "^restored from:" $T/cli.log'
check "T21 new copy uses the restored Mods folder" 'grep -q "^Mods folder: .*Mod Library" $T/cli.log && [ ! -e "$M3/Mods" ]'
check "T21 new copy trusts the same files" 'grep -q "^NVIDIA: Trusted by you" $T/cli.log'
m3 --mod-remove NVIDIA --stack DX12; m3 --mod-install NVIDIA --stack DX12
check "T21 new copy reinstalls without asking" '[ $RC -eq 0 -a "$(cat $G2/nvngx_dlss.dll)" = SR4 ]'
m3 --delete-preset "Shared one"
check "T21 new copy sees saved presets" 'grep -q "^delete-preset: OK" $T/cli.log'
m3 --mod-remove NVIDIA --stack DX12; m3 --mods-dir "" --status
check "T21 changes mirrored to the copy" '! tr -d "\r" < "$SC/Materia.ini" | grep -q "^Mods=" && ! grep -q "Shared one" "$SC/Materia.ini"'
runw "$G2W" --settings-copy "$SCW\\Materia.ini\\copy"
check "T21 a folder that can't be written to leaves the settings copy where it was" 'grep -q "^settings copy: .*settings copy.$" $T/cli.log && ! tr -d "\r" < $M/Data/Materia.ini | grep -q "^Copy=.*Materia.ini"'

echo "== T22 move the Mods folder, portable copies, scale pins r.ScreenPercentage"
M4="$T/Materia portable"; mkdir -p "$M4/Mods/Luma" "$M4/Mods/Async"; cp $M/Materia.exe $M/version.dll "$M4/"; printf X > "$M4/Mods/Luma/note.txt"
printf '[Materia]\r\nSettings=Portable\r\n' > "$M4/Materia.ini"          # 4.7 layout: Materia.ini next to the exe
m4(){ ( cd "$M4" && timeout 120 "$WINE" "$M4/Materia.exe" --docs "$DW" "$@" ); RC=$?; tr -d '\r' < "$M4/materia_cli.log" > $T/cli.log; }
NEWM="$T/Moved Mods"
m4 --dir "$G2W" --move-mods "$("$WINE" winepath -w "$NEWM" | tr -d '\r')"
check "T22 downloads and empty mod folders moved" '[ -f "$NEWM/Luma/note.txt" -a -d "$NEWM/Async" -a ! -e "$M4/Mods/Luma" ]'
check "T22 moved folder in use" 'grep -q "^Mods folder: .*Moved Mods" $T/cli.log && tr -d "\r" < "$M4/Data/Materia.ini" | grep -q "^Mods=.*Moved Mods" && [ ! -e "$M4/Materia.ini" ]'
NEWM2="$T/Moved Mods 2"; mkdir -p "$NEWM/Holiday" "$NEWM/renodx build"; printf photo > "$NEWM/Holiday/a.jpg"; printf tax > "$NEWM/tax.pdf"; printf reno > "$NEWM/renodx build/renodx-ff7remake.addon64"
m4 --dir "$G2W" --move-mods "$("$WINE" winepath -w "$NEWM2" | tr -d '\r')"
check "T22 out of a picked folder only the mods move, whatever their folder's name" '[ -f "$NEWM2/Luma/note.txt" -a -d "$NEWM2/Async" -a -f "$NEWM2/renodx build/renodx-ff7remake.addon64" -a ! -e "$NEWM/Luma" ]'
check "T22 other files in the old folder stay" '[ "$(cat "$NEWM/Holiday/a.jpg")" = photo -a "$(cat "$NEWM/tax.pdf")" = tax -a ! -e "$NEWM2/tax.pdf" -a ! -e "$NEWM2/Holiday" ]'
check "T22 no shared settings written" '[ ! -e $T/shared/Materia.ini ]'
runw "$G2W" --apply --stack DX11 --set Upscale=3
check "T22 fixed DLSS scale pins r.ScreenPercentage 100" 'grep -q "r.DynamicRes.MinScreenPercentage 58" $G2/ff7_cvars_dx11.txt && grep -A1 "CPUBoundScreenPercentage 58" $G2/ff7_cvars_dx11.txt | grep -q "r.ScreenPercentage 100"'

echo "== T23 DLSS folder outside Mods, upload pacing, DLSS indicator"
DF="$T/DLSS Sorter out"; mkdir -p "$DF/SR" "$DF/RR" "$DF/FG"
printf SR5 > "$DF/SR/nvngx_dlss.dll"; printf RR5 > "$DF/RR/nvngx_dlssd.dll"; printf FG5 > "$DF/FG/nvngx_dlssg.dll"; printf v > "$DF/versions.txt"
rm -rf "$SO2"                                                                          # only the DLSS folder has NVIDIA files now
runw "$G2W" --dlss-dir "$("$WINE" winepath -w "$DF" | tr -d '\r')" --mod-install NVIDIA --allow-unverified --stack DX12
check "T23 DLSS from its own folder" '[ $RC -eq 0 -a "$(cat $G2/nvngx_dlss.dll)" = SR5 -a "$(cat $G2/nvngx_dlssg.dll)" = FG5 -a ! -e $G2/nvngx_dlssd.dll ]'
check "T23 folder mirrored to the settings copy" 'tr -d "\r" < "$SC/Materia.ini" | grep -q "^DLSS=.*DLSS Sorter out"'
m3 --restore-from "$SCW" --status
check "T23 new copy finds it" 'grep -q "^DLSS folder: .*DLSS Sorter out" $T/cli.log && grep "^NVIDIA:" $T/cli.log | grep -q "Trusted by you"'
runw "$G2W" --mod-remove NVIDIA --stack DX12; runw "$G2W" --mod-remove RenoDX --stack DX12; runw "$G2W" --dlss-dir "" --status
mkdir -p "$DF/Pick/DLSS"; printf SRX > "$DF/Pick/DLSS/nvngx_dlss.dll"; PKW="$("$WINE" winepath -w "$DF/Pick" | tr -d '\r')"
M8="$T/Materia first pick"; mkdir -p "$M8"; cp $M/Materia.exe $M/version.dll "$M8/"
( cd "$M8" && timeout 120 "$WINE" "$M8/Materia.exe" --docs "$DW" --dir "$G2W" --mods-dir "$PKW" --dlss-dir "$PKW\\DLSS" --status ) >/dev/null 2>&1
check "T23 a DLSS folder inside a newly picked Mods folder stays where it is" '[ -f "$DF/Pick/DLSS/nvngx_dlss.dll" -a ! -e "$DF/Pick/NVIDIA/DLSS" ] && tr -d "\r" < "$M8/materia_cli.log" | grep -q "^DLSS folder: .*Pick.DLSS"'
check "T23 DLSS folder cleared" '! grep -q "^DLSS folder:" $T/cli.log'
runw "$G2W" --apply --stack DX11 --set UploadPacing=2
check "T23 upload pacing Strong" 'grep -q "r.Streaming.AmortizeCPUToGPUCopy 1" $G2/ff7_cvars_dx11.txt && grep -q "r.Streaming.NumStaticComponentsProcessedPerFrame 3" $G2/ff7_cvars_dx11.txt'
"$WINE" reg add 'HKLM\SOFTWARE\NVIDIA Corporation\Global\NGXCore' /f >/dev/null 2>&1
sed -i 's/^\[Features\]\r$/[Features]\r\nDLSSIndicator=1\r/' $G2/ff7r_loader.ini
runw "$G2W" --apply --stack DX11
check "T23 DLSS indicator only in this game: Apply keeps it" '[ $RC -eq 0 ] && [ "$(tr -d "\r" < $G2/ff7r_loader.ini | grep -c "^DLSSIndicator=1$")" = 1 ]'
sed -i '/^DLSSIndicator=/d' $G2/ff7r_loader.ini
( cd $M && timeout 60 "$WINE" "$M/Materia.exe" --dlss-indicator on ); IR=$?
check "T23 DLSS indicator on" '[ $IR -eq 0 ] && "$WINE" reg query "HKLM\SOFTWARE\NVIDIA Corporation\Global\NGXCore" /v ShowDlssIndicator 2>/dev/null | tr -d "\r" | grep -qi "0x400"'
( cd $M && timeout 60 "$WINE" "$M/Materia.exe" --dlss-indicator off )
check "T23 DLSS indicator off" '"$WINE" reg query "HKLM\SOFTWARE\NVIDIA Corporation\Global\NGXCore" /v ShowDlssIndicator 2>/dev/null | tr -d "\r" | grep -qi "0x0"'
( cd $M && timeout 60 "$WINE" "$M/Materia.exe" --dlss-indicator 1 )
check "T23 DLSS indicator: an earlier value goes back" '"$WINE" reg query "HKLM\SOFTWARE\NVIDIA Corporation\Global\NGXCore" /v ShowDlssIndicator 2>/dev/null | tr -d "\r" | grep -qi "0x1$"'
( cd $M && timeout 60 "$WINE" "$M/Materia.exe" --dlss-indicator none )
check "T23 DLSS indicator: one that wasn't set is removed" '! "$WINE" reg query "HKLM\SOFTWARE\NVIDIA Corporation\Global\NGXCore" /v ShowDlssIndicator >/dev/null 2>&1'
"$WINE" reg delete 'HKLM\SOFTWARE\NVIDIA Corporation' /f >/dev/null 2>&1

echo "== T24 SCSKiller 1.4.7: scskiller.cfg, preloader and extra files left alone"
G3=$T/game3/End/Binaries/Win64; mkdir -p $G3; cp $G2/ff7remake_.exe $G3/; G3W="$("$WINE" winepath -w $G3 | tr -d '\r')"
printf SCSREC > $G3/d3d12.dll; printf x > $G3/scskiller.cfg; printf ORIG > $G3/d3d12-original.dll; printf AGS > $G3/amd_ags_x64_scskiller.dll
printf 'MZ..S\0C\0S\0K\0i\0l\0l\0e\0r\0 \0r\0e\0c\0o\0r\0d\0e\0r\0 \0p\0r\0e\0l\0o\0a\0d\0e\0r\0' > $G3/version.dll
runw "$G3W" --apply --stack DX11
check "T24 recorder kept with .cfg" '[ "$(cat $G3/d3d12.dll)" = SCSREC -a -f $G3/d3d12-original.dll -a -f $G3/amd_ags_x64_scskiller.dll ]'
check "T24 preloader version.dll kept" 'grep -qa "S.C.S.K" $G3/version.dll && [ -f $G3/xinput1_3.dll ]'
runw "$G3W" --restore-vanilla
check "T24 Restore vanilla leaves SCSKiller alone" '[ "$(cat $G3/d3d12.dll)" = SCSREC -a -f $G3/scskiller.cfg -a -f $G3/d3d12-original.dll -a -f $G3/amd_ags_x64_scskiller.dll -a -f $G3/version.dll ]'

echo "== T25 ReShade Async PSO retired: a copy an older Materia installed comes out on Apply; distant shadows"
mkdir -p $G3/materia; printf APSO > $G3/dxgi.dll
printf 'F\tAsyncPSO\tG\\dxgi.dll\t%s\r\n' "$(printf APSO | sha256sum | cut -c1-64)" >> $G3/materia/installed.txt
runw "$G3W" --apply --stack DX12 --set ShadowFar=2
check "T25 Async PSO's dxgi.dll removed, the recorder keeps d3d12.dll" '[ $RC -eq 0 -a ! -e $G3/dxgi.dll -a "$(cat $G3/d3d12.dll)" = SCSREC ] && ! tr -d "\r" < $G3/materia/installed.txt | grep -q AsyncPSO'
check "T25 distant shadows Ultra" 'grep -q "r.Shadow.TexelsPerPixel 3" $G3/ff7_cvars_dx12.txt && grep -q "r.Shadow.CSM.TransitionScale 2" $G3/ff7_cvars_dx12.txt'

echo "== T26 update: check and install from the builds branch (public, no sign-in)"
U=$T/upd; UE=$T/upd-empty; mkdir -p $U $UE
cp "$B/fixtures/update/Materia.exe" $T/Materia-next.exe 2>/dev/null
if [ ! -f $T/Materia-next.exe ] || ! command -v python3 >/dev/null; then bad "T26 needs fixtures/update/Materia.exe (build.sh test) and python3"; else
mkzip() {   # mkzip <zip> <name=file>...   (deflate, README stored)
    python3 -I - "$@" <<'PY'
import sys, zipfile
z = zipfile.ZipFile(sys.argv[1], "w")
for a in sys.argv[2:]:
    n, f = a.split("=", 1)
    z.write(f, n, zipfile.ZIP_STORED if n.endswith(".txt") else zipfile.ZIP_DEFLATED)
PY
}
latest() { printf '{\n  "version": "%s",\n  "notes": "New: \\"faster\\"\\nFixed: things",\n  "zip": "%s",\n  "sha256": "%s"\n}\n' "$2" "$3" "$4" > $1/latest.json; }
printf 'readme 9.9.9' > $T/readme-next.txt
mkzip $U/Materia-9.9.9-portable.zip "Materia.exe=$T/Materia-next.exe" "version.dll=$M/version.dll" "Materia README.txt=$T/readme-next.txt" "Materia.ini=$T/readme-next.txt"
SHA=$(sha256sum $U/Materia-9.9.9-portable.zip | cut -c1-64)
cp $U/Materia-9.9.9-portable.zip $T/Materia-9.9.9-good.zip
python3 -I "$(dirname "$0")/update_server.py" $U 18431 & S1=$!
python3 -I "$(dirname "$0")/update_server.py" $UE 18432 & S2=$!
sleep 1
B1=http://127.0.0.1:18431/; B2=http://127.0.0.1:18432/
printf '[Update]\r\nTokenEnc=00ff\r\n' > $M/Data/update.ini
run --status
check "T26 access token from a private build deleted on start" '[ ! -e $M/Data/update.ini -a -f $M/Data/Materia.ini ]'
V=$(grep -o 'define APP_VERSION L"[0-9.]*"' "$(dirname "$0")/../configurator/ff7r_configurator.cpp" | grep -o '[0-9][0-9.]*')
VMAJ=${V%%.*}; VMIN=$(echo $V | cut -d. -f2)
latest $U $V Materia-$V-portable.zip ""
run --check-update --update-base $B1
check "T26 same version: up to date" '[ $RC -eq 0 ] && grep -q "^update: up to date $V" $T/cli.log'
OLD=$VMAJ.$((VMIN - 1)).99                     # older, but "greater" as text when the minor gains a digit (4.9.99 / 4.10.0)
latest $U $OLD Materia-$OLD-portable.zip ""
run --check-update --update-base $B1
check "T26 older version ($OLD): up to date" 'grep -q "^update: up to date" $T/cli.log'
NEW=$VMAJ.$((VMIN + 1)).0
latest $U $NEW Materia-$NEW-portable.zip $SHA
run --check-update --update-base $B1
check "T26 $NEW is newer than $V" 'grep -q "^update: available $NEW" $T/cli.log'
latest $U $NEW Materia-$NEW-portable.zip ""
run --check-update --update-base $B1
check "T26 a release without a checksum is not offered" '[ $RC -ne 0 ] && grep -q "has no checksum" $T/cli.log && ! grep -q "^update: available" $T/cli.log'
cp $M/Materia.exe $T/Materia-cur.exe
latest $U 9.9.9 Materia-9.9.9-portable.zip ""
run --install-update --update-base $B1
check "T26 ...and not installed" '[ $RC -ne 0 ] && grep -q "has no checksum" $T/cli.log && cmp -s $M/Materia.exe $T/Materia-cur.exe && [ ! -e $M/Materia.old.exe -a ! -e $M/Data/update ]'
latest $U 9.9.9 "" $SHA
run --check-update --update-base $B1
check "T26 no zip named" '[ $RC -ne 0 ] && grep -q "has no portable zip" $T/cli.log'
run --check-update --update-base http://127.0.0.1:18439/
check "T26 offline" '[ $RC -ne 0 ] && grep -q "No connection" $T/cli.log'
run --check-update --update-base $B2
check "T26 nothing published yet" '[ $RC -ne 0 ] && grep -q "No update is published yet" $T/cli.log'
latest $U 9.9.9 Materia-9.9.9-portable.zip 0000000000000000000000000000000000000000000000000000000000000000
cp $M/Materia.exe $T/Materia-cur.exe
run --install-update --update-base $B1
check "T26 bad checksum refused, nothing changed" '[ $RC -ne 0 ] && grep -q "match its checksum" $T/cli.log && cmp -s $M/Materia.exe $T/Materia-cur.exe && [ ! -e $M/Materia.old.exe -a ! -e $M/Data/update ]'
mkdir -p $T/evil; printf x > $T/evil/x
python3 -I - $U/Materia-9.9.9-portable.zip $T/evil/x <<'PY'
import sys, zipfile
z = zipfile.ZipFile(sys.argv[1], "w"); z.write(sys.argv[2], "../evil.txt"); z.write(sys.argv[2], "Materia.exe")
PY
latest $U 9.9.9 Materia-9.9.9-portable.zip $(sha256sum $U/Materia-9.9.9-portable.zip | cut -c1-64)
run --install-update --update-base $B1
check "T26 unsafe zip refused" '[ $RC -ne 0 ] && grep -q "unsafe file name" $T/cli.log && [ ! -e $T/evil.txt -a ! -e $M/../evil.txt ] && cmp -s $M/Materia.exe $T/Materia-cur.exe'
cp $T/Materia-9.9.9-good.zip $U/Materia-9.9.9-portable.zip
# GitHub's hourly limit: the API side says 403 or 429, so the plain address gives the file and the API is asked once
latest $U 9.9.9 Materia-9.9.9-portable.zip $SHA
asked() { grep -c "^$1" $U/requests.log; }
: > $U/requests.log; run --check-update --update-base $B1
check "T26 API works: the plain address isn't asked" '[ $RC -eq 0 ] && [ $(asked /latest.json) -eq 1 -a $(asked /plain/) -eq 0 ]'
for code in 403 429; do
    echo $code > $U/limited; : > $U/requests.log
    run --check-update --update-base $B1
    check "T26 API limited ($code): found at the plain address, API asked once" '[ $RC -eq 0 ] && grep -q "^update: available 9.9.9" $T/cli.log && [ $(asked /latest.json) -eq 1 -a $(asked /plain/latest.json) -eq 1 ]'
done
for plain in 429 0; do                                  # 0: the plain address gives no answer
    echo $plain > $U/limited-plain
    run --check-update --update-base $B1
    check "T26 API limited, plain address too ($plain): says so" '[ $RC -ne 0 ] && grep -q "GitHub is limiting requests" $T/cli.log'
done
rm -f $U/limited-plain
latest $U 9.9.9 Materia-9.9.9-portable.zip 0000000000000000000000000000000000000000000000000000000000000000
run --install-update --update-base $B1
check "T26 API limited: a zip with a bad checksum is refused" '[ $RC -ne 0 ] && grep -q "match its checksum" $T/cli.log && cmp -s $M/Materia.exe $T/Materia-cur.exe'
latest $U 9.9.9 Materia-9.9.9-portable.zip $SHA; rm $U/Materia-9.9.9-portable.zip
for api in limited working; do
    [ $api = working ] && rm -f $U/limited
    run --install-update --update-base $B1
    check "T26 zip replaced by a newer publish (API $api): check again in 5 minutes" '[ $RC -ne 0 ] && grep -q "again in 5 minutes" $T/cli.log && cmp -s $M/Materia.exe $T/Materia-cur.exe && [ ! -e $M/Materia.old.exe -a ! -e $M/Data/update ]'
done
cp $T/Materia-9.9.9-good.zip $U/Materia-9.9.9-portable.zip
echo 403 > $U/limited; : > $U/requests.log             # the install below runs at the limit, from the plain address
INI_BEFORE=$(md5sum < $M/Data/Materia.ini); printf keep > $MD/Luma/keep.txt
latest $U 9.9.9 Materia-9.9.9-portable.zip $SHA
run --install-update --update-base $B1
check "T26 install started the new copy" '[ $RC -eq 0 ] && grep -q "^install-update: OK, started 9.9.9" $T/cli.log'
check "T26 API limited: check and zip came from the plain address" '[ $(asked /plain/latest.json) -eq 1 -a $(asked /plain/Materia-9.9.9-portable.zip) -eq 1 -a $(asked /cdn/) -eq 0 ]'
for i in $(seq 1 60); do [ ! -e $M/Materia.old.exe ] && grep -q "^updated:" $M/materia_cli.log 2>/dev/null && break; sleep 1; done
tr -d '\r' < $M/materia_cli.log > $T/cli.log
check "T26 new version in place, old one gone" 'cmp -s $M/Materia.exe $T/Materia-next.exe && [ ! -e $M/Materia.old.exe -a ! -e $M/Data/update ]'
check "T26 new copy confirms the version" 'grep -q "^updated: Updated to 9.9.9." $T/cli.log'
check "T26 other files replaced, settings and Mods kept" '[ "$(cat "$M/Materia README.txt")" = "readme 9.9.9" ] && [ "$(md5sum < $M/Data/Materia.ini)" = "$INI_BEFORE" ] && [ -f $MD/Luma/keep.txt ]'
check "T26 settings backed up" '[ -f $M/Data/settings.pre-update.Materia.ini ]'
kill $S1 $S2 2>/dev/null; wait $S1 $S2 2>/dev/null
cp $T/Materia-cur.exe $M/Materia.exe; rm -f $MD/Luma/keep.txt; rm -rf $M/Data/settings.pre-update.*
fi

echo "== T27 moving from 4.3-4.7: shared settings in %LOCALAPPDATA%"
M5="$T/Materia old shared"; mkdir -p "$M5"; cp $M/Materia.exe $M/version.dll "$M5/"
printf '[Materia]\r\nSettings=Shared\r\n' > "$M5/Materia.ini"
printf '[Materia]\r\nGame=%s\r\nMods=%s\r\n[Approved]\r\nabc123=Luma\r\n' "$G2W\\" "$("$WINE" winepath -w "$LIB2" | tr -d '\r')\\" > $T/shared/Materia.ini
m5(){ ( cd "$M5" && timeout 120 "$WINE" "$M5/Materia.exe" --docs "$DW" "$@" ); RC=$?; tr -d '\r' < "$M5/materia_cli.log" > $T/cli.log; }
m5 --migrate-shared --status
check "T27 shared settings moved into Data" '[ $RC -eq 0 ] && tr -d "\r" < "$M5/Data/Materia.ini" | grep -q "^abc123=Luma" && grep -q "^Mods folder: .*Mod Library" $T/cli.log'
check "T27 old files gone" '[ ! -e $T/shared/Materia.ini -a ! -e "$M5/Materia.ini" ]'

echo "== T28 full uninstall: keep settings, delete everything"
G4=$T/game4/End/Binaries/Win64; mkdir -p $G4; cp $G2/ff7remake_.exe $G4/; G4W="$("$WINE" winepath -w $G4 | tr -d '\r')"
M6="$T/Materia keep"; mkdir -p "$M6"; cp $M/Materia.exe $M/version.dll "$M6/"; printf r > "$M6/Materia README.txt"; cp "$ROOT/LICENSE" "$M6/LICENSE.txt"
SC6="$T/copy6"; export MATERIA_SETTINGS_COPY="$("$WINE" winepath -w "$SC6" | tr -d '\r')"
m6(){ ( cd "$M6" && timeout 120 "$WINE" "$M6/Materia.exe" --docs "$DW" "$@" ); RC=$?; tr -d '\r' < "$M6/materia_cli.log" > $T/cli.log; }
m6 --dir "$G4W" --apply --stack DX11 --save-preset "Keep me"
printf '[Materia]\r\nGame=x\r\n' > $T/shared/Materia.ini
m6 --dir "$G4W" --uninstall keep
check "T28 keep: game cleaned" '[ $RC -eq 0 ] && grep -q "^full-uninstall: OK" $T/cli.log && [ ! -e $G4/ff7r_loader.ini -a ! -e $G4/xinput1_3.dll ]'
check "T28 keep: settings saved outside" 'grep -q "Keep me" "$SC6/Materia.ini" && [ -f "$SC6/ff7r_loader.ini" ]'
check "T28 keep: own files and old shared settings gone" '[ ! -e "$M6/Data" -a ! -e "$M6/version.dll" -a ! -e "$M6/Materia README.txt" -a ! -e "$M6/LICENSE.txt" -a ! -e "$M6/Mods" -a ! -e $T/shared/Materia.ini ]'
M7="$T/Materia delete"; mkdir -p "$M7"; cp $M/Materia.exe $M/version.dll "$M7/"; printf keep > "$T/unrelated.txt"; printf 'MIT License' > "$M7/LICENSE.txt"
PM="$T/Picked mods"; mkdir -p "$PM/Holiday" "$PM/empty" "$PM/Async"; printf photo > "$PM/Holiday/a.jpg"; printf tax > "$PM/tax.pdf"; PMW="$("$WINE" winepath -w "$PM" | tr -d '\r')"
m7(){ ( cd "$M7" && timeout 120 "$WINE" "$M7/Materia.exe" --docs "$DW" "$@" ); RC=$?; tr -d '\r' < "$M7/materia_cli.log" > $T/cli.log; }
m7 --restore-from "$MATERIA_SETTINGS_COPY" --apply --stack DX11
check "T28 a new copy restores the kept settings" '[ $RC -eq 0 ] && grep -q "Keep me" "$M7/Data/Materia.ini" && [ -f $G4/ff7r_loader.ini ]'
m7 --mods-dir "$PMW" --status
check "T28 picked Mods folder in use" '[ -d "$PM/Luma" -a -d "$PM/Async" ]'
m7 --uninstall delete
check "T28 picked Mods folder: the empty mod folders go, everything else stays" '[ $RC -eq 0 -a ! -e "$PM/Luma" -a ! -e "$PM/Async" -a "$(cat "$PM/Holiday/a.jpg")" = photo -a "$(cat "$PM/tax.pdf")" = tax -a -d "$PM/empty" ]'
check "T28 another program's LICENSE.txt stays" '[ -f "$M7/LICENSE.txt" ]'
check "T28 delete: settings copy removed too" '[ $RC -eq 0 ] && [ ! -e "$SC6/Materia.ini" -a ! -e "$SC6" -a ! -e "$M7/Data" -a ! -e $G4/ff7r_loader.ini ]'
check "T28 delete: only Materia's own files" '[ -f "$T/unrelated.txt" ]'
for i in $(seq 1 15); do [ ! -e "$M7/Materia.exe" ] && break; sleep 1; done
if [ -e "$M7/Materia.exe" ]; then echo "NOTE T28 exe self-delete not seen under Wine (cmd/ping)"; fi
unset MATERIA_SETTINGS_COPY

# A fresh Materia copy and game folder for the scenarios below: fresh <name> sets MX, GX, GXW and mx().
fresh(){ MX="$T/$1/Materia"; GX="$T/$1/game/End/Binaries/Win64"; mkdir -p "$MX" "$GX"; cp $M/Materia.exe $M/version.dll "$MX/"; cp $G2/ff7remake_.exe "$GX/"
         GXW="$("$WINE" winepath -w "$GX" | tr -d '\r')"; }
mx(){ ( cd "$MX" && timeout 120 "$WINE" "$MX/Materia.exe" --dir "$GXW" --docs "$DW" "$@" ); RC=$?; tr -d '\r' < "$MX/materia_cli.log" > $T/cli.log; }
inisec(){ tr -d '\r' < "$1" | awk -v s="[$2]" '$0==s{p=1;next} /^\[/{p=0} p'; }      # inisec <file> <section>: its lines

echo "== T31 a download that changed after Install is not installed until it is trusted again"
fresh t31; mx --apply
L="$MX/Mods/Luma"; luma3 "$L"
mx --mod-install Luma --allow-unverified --stack DX11
sleep 1; printf CHANGEDDXGI > "$L/dxgi.dll"
mx --apply --stack DX11
check "T31 Apply keeps the installed file and says why" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMADXGI ] && grep -q "Not updated yet (unverified files): Luma" $T/cli.log && [ -f "$GX/Luma/Bin/DXC/dxcompiler.dll" ]'
mx --status
check "T31 still listed as enabled, files unverified" 'grep -q "^Luma: Unverified: dxgi.dll.* | Enabled" $T/cli.log'
mx --apply --stack DX11 --allow-unverified
check "T31 trusted: the new file goes in" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = CHANGEDDXGI ] && ! grep -q "unverified files" $T/cli.log'
mx --apply --stack DX11
check "T31 not asked again for the same file" '[ "$(cat "$GX/dxgi.dll")" = CHANGEDDXGI ] && ! grep -q "unverified files" $T/cli.log'
fresh t31b; mx --apply
printf RSDXGI > "$MX/Mods/ReShade/dxgi.dll"; printf reno > "$MX/Mods/RenoDX/renodx-ff7remake.addon64"
mx --mod-install RenoDX --allow-unverified --stack DX12
check "T31 ReShade is not borrowed from a download nobody checked" '[ $RC -eq 0 -a ! -e "$GX/dxgi.dll" -a -f "$GX/renodx-ff7remake.addon64" ] && grep -q "Not updated yet (unverified files): ReShade" $T/cli.log'
mx --apply --stack DX12 --allow-unverified
check "T31 trusted: borrowed" '[ "$(cat "$GX/dxgi.dll")" = RSDXGI ]'
mx --status
check "T31 the borrowed file is trusted, the ReShade row stays off" 'grep -q "^ReShade: Trusted by you.* | In the game, for RenoDX" $T/cli.log'
sleep 1; printf NEWERDXGI > "$MX/Mods/ReShade/dxgi.dll"
mx --apply --stack DX12
check "T31 the borrowed copy changes later: the installed ReShade stays for RenoDX" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = RSDXGI -a -f "$GX/renodx-ff7remake.addon64" ] && grep -q "Not updated yet (unverified files): ReShade" $T/cli.log && ! grep -q "needs ReShade" $T/cli.log'

echo "== T33 a held download leaves every other mod, and its own installed build, as they are"
fresh t33; mx --apply
L="$MX/Mods/Luma"; luma3 "$L"; printf RSDXGI > "$MX/Mods/ReShade/dxgi.dll"
mx --mod-install Luma --allow-unverified --stack DX11; mx --mod-install ReShade --allow-unverified --stack DX11
check "T33 set up: Luma in front, ReShade beside it" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMADXGI -a "$(cat "$GX/ReShade64.dll")" = RSDXGI ]'
sleep 1; printf DXC2 > "$L/Luma/Bin/DXC/dxcompiler.dll"; printf hlsl2 > "$L/Luma/Shaders/b.hlsl"
mx --apply --stack DX11
check "T33 Luma held: its installed build and the ReShade beside it stay" '[ $RC -eq 0 -a "$(cat "$GX/Luma/Bin/DXC/dxcompiler.dll")" = DXC -a ! -e "$GX/Luma/Shaders/b.hlsl" -a "$(cat "$GX/ReShade64.dll")" = RSDXGI ] && grep -q "Not updated yet (unverified files): Luma" $T/cli.log'
sleep 1; printf RSNEWER > "$MX/Mods/ReShade/dxgi.dll"
mx --apply --stack DX11
check "T33 ReShade held: its installed build stays" '[ $RC -eq 0 -a "$(cat "$GX/ReShade64.dll")" = RSDXGI -a "$(cat "$GX/dxgi.dll")" = LUMADXGI ] && grep -q "Not updated yet (unverified files): .*ReShade" $T/cli.log'
mx --apply --stack DX11 --allow-unverified
check "T33 trusted: both new builds go in" '[ $RC -eq 0 -a "$(cat "$GX/Luma/Bin/DXC/dxcompiler.dll")" = DXC2 -a -f "$GX/Luma/Shaders/b.hlsl" -a "$(cat "$GX/ReShade64.dll")" = RSNEWER ] && ! grep -q "unverified files" $T/cli.log'
mx --mod-remove Luma --stack DX11; mx --mod-remove ReShade --stack DX11
check "T33 removed clean" '[ ! -e "$GX/dxgi.dll" -a ! -e "$GX/ReShade64.dll" -a ! -e "$GX/Luma/Bin/DXC/dxcompiler.dll" -a ! -e "$GX/Luma/Shaders/b.hlsl" ]'

echo "== T32 uninstall never deletes through a folder link (junction or symlink)"
fresh t32; mx --apply
OUT="$T/t32/outside"; mkdir -p "$OUT/sub" "$OUT/empty/deeper"; printf precious > "$OUT/sub/keep.txt"
ln -s "$OUT" "$MX/Data/linked"; ln -s "$OUT/empty" "$MX/Mods/NVIDIA/linked"
export MATERIA_SETTINGS_COPY="$("$WINE" winepath -w "$T/t32/copy" | tr -d '\r')"
mx --uninstall delete
# Windows removes the link itself; Wine can't remove a symlink that way, so there the link (and the folder holding it) stays.
check "T32 uninstalled: no file of Materia's left" '[ $RC -eq 0 ] && grep -q "^full-uninstall: OK" $T/cli.log && [ -z "$(find "$MX/Data" "$MX/Mods" -type f 2>/dev/null)" -a ! -e "$MX/Mods/Luma" -a ! -e "$GX/materia" ]'
check "T32 files behind the links are untouched" '[ "$(cat "$OUT/sub/keep.txt")" = precious -a -d "$OUT/empty/deeper" ]'
unset MATERIA_SETTINGS_COPY

echo "== T34 a run that stops in the middle of an install loses no original file"
fresh t34; mx --apply
printf ORIGINAL > "$GX/dxgi.dll"
L="$MX/Mods/Luma"; luma3 "$L"
export MATERIA_TEST_STOP=after-backup                                    # ends the run right after the original is moved aside
mx --mod-install Luma --allow-unverified --stack DX11
unset MATERIA_TEST_STOP
check "T34 stopped half way: the original is on record" '[ $RC -eq 99 -a ! -e "$GX/dxgi.dll" ] && tr -d "\r" < "$GX/materia/installed.txt" | grep -q "^B.G.dxgi.dll" && [ ! -e "$GX/materia/installed.txt.tmp" ]'
mx --apply --stack DX11
check "T34 the next Apply finishes the install" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMADXGI -a -f "$GX/Luma/Bin/DXC/dxcompiler.dll" ]'
mx --mod-remove Luma --stack DX11
check "T34 Disable puts the original back" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = ORIGINAL ] && [ -z "$(find "$GX/materia/backup" -type f 2>/dev/null)" ]'
mkdir -p "$GX/Luma/Bin/DXC"; printf ORIGINAL2 > "$GX/Luma/Bin/DXC/dxcompiler.dll"
export MATERIA_TEST_STOP=after-backup; mx --mod-install Luma --stack DX11; unset MATERIA_TEST_STOP
mx --mod-remove Luma --stack DX11
check "T34 stopped, then the mod turned off: the original still goes back" '[ "$(cat "$GX/dxgi.dll")" = ORIGINAL -a "$(cat "$GX/Luma/Bin/DXC/dxcompiler.dll")" = ORIGINAL2 ]'

echo "== T35 settings of a ReShade the user had before Materia come back on Disable and on Uninstall"
fresh t35; mx --apply
printf '[GENERAL]\r\nPresetPath=.\\Mine.ini\r\n[INPUT]\r\nKeyOverlay=36,0,0,0\r\n' > "$GX/ReShade.ini"; cp "$GX/ReShade.ini" $T/own-reshade.ini
printf MYPRESET > "$GX/ReShadePreset.ini"; printf OWNDXGI > "$GX/dxgi.dll"
L="$MX/Mods/Luma"; luma3 "$L"; printf RSDXGI > "$MX/Mods/ReShade/dxgi.dll"
mx --mod-install Luma --allow-unverified --stack DX11; mx --mod-install ReShade --allow-unverified --stack DX11
check "T35 the ReShade beside Luma starts from the user's settings" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMADXGI -a "$(cat "$GX/ReShade64.dll")" = RSDXGI ] && grep -q "KeyOverlay=36,0,0,0" "$GX/ReShade.ini"'
printf '\r\n[Test]\r\nChangedWhileMateria=1\r\n' >> "$GX/ReShade.ini"
mx --apply --stack DX12
check "T35 other mode without ReShade: the user's ReShade and settings are back" 'cmp -s "$GX/ReShade.ini" $T/own-reshade.ini && [ "$(cat "$GX/ReShadePreset.ini")" = MYPRESET -a "$(cat "$GX/dxgi.dll")" = OWNDXGI -a ! -e "$GX/ReShade64.dll" ]'
mx --apply --stack DX11
check "T35 back to DX11: Materia's profile again" 'grep -q "ChangedWhileMateria=1" "$GX/ReShade.ini" && [ "$(cat "$GX/dxgi.dll")" = LUMADXGI -a "$(cat "$GX/ReShade64.dll")" = RSDXGI ]'
export MATERIA_SETTINGS_COPY="$("$WINE" winepath -w "$T/t35/copy" | tr -d '\r')"
mx --uninstall delete
check "T35 Uninstall: the user's ReShade settings are back, untouched" '[ $RC -eq 0 ] && cmp -s "$GX/ReShade.ini" $T/own-reshade.ini && [ "$(cat "$GX/ReShadePreset.ini")" = MYPRESET -a "$(cat "$GX/dxgi.dll")" = OWNDXGI -a ! -e "$GX/ReShade64.dll" -a ! -e "$GX/materia" ]'
unset MATERIA_SETTINGS_COPY

echo "== T37 after a game update: the loader's last log becomes a short note, Apply is the retry"
fresh t37; python3 "$(dirname "$0")/set_pe_stamp.py" "$GX/ff7remake_.exe" 0x70000001; mx --apply
LV="$(grep -ao 'FF7R Loader v[0-9.]*' $M/version.dll | head -1)"
# llog <loader line> <stamp> <build> <off> <fallback> <held> <safe>: what the loader leaves behind
llog(){ printf '[00:00:00] %s (xinput1_3.dll) | FINAL FANTASY VII REMAKE | TimeDateStamp 0x%s (unlisted build) | base 0x140000000\r\n[00:00:01] summary: build=%s off=%s fallback=%s held=%s safe=%s\r\n' "$@" > "$GX/ff7r_loader.log"; }
lnote(){ mx --status; grep '^loader note:' $T/cli.log; }
rm -f "$GX/ff7r_loader.log"
check "T37 no log: no note" 'lnote | grep -qx "loader note: none"'
check "T37 backup patterns are off unless chosen" 'inisec "$GX/ff7r_loader.ini" Advanced | grep -qx "Fallbacks=0"'
llog "$LV" 70000001 unlisted 0 3 0 0
check "T37 unknown game build, every feature found: no note" 'lnote | grep -qx "loader note: none"'
llog "$LV" 70000001 unlisted 2 1 0 0
check "T37 features off: the note counts them and names the fix" 'lnote | grep -qx "loader note: Materia doesn.t know this game version (game update?): 2 loader features are off. Check for updates (About)."'
llog "$LV" 70000001 unlisted 1 0 2 0
check "T37 one feature off that backup patterns have: the note names the setting" 'lnote | grep -q ": 1 loader feature is off. Check for updates (About), or try After a game update (Fixes).$"'
llog "$LV" 70000001 listed 1 0 0 0
check "T37 a tested build: no note" 'lnote | grep -qx "loader note: none"'
llog "$LV" 698BA49C unlisted 2 1 0 0
check "T37 log from another game build: no note" 'lnote | grep -qx "loader note: none"'
llog "FF7R Loader v0.1" 70000001 unlisted 2 1 0 0
check "T37 log from another loader: no note" 'lnote | grep -qx "loader note: none"'
llog "$LV" 70000001 unlisted 0 0 0 1; printf 'build=70000001 loader=%s phase=safe tries=1\r\n' "${LV#FF7R Loader v}" > "$GX/ff7r_loader.state"
check "T37 safe mode: the note says so" 'lnote | grep -q "^loader note: The game failed to start with the loader (game update?), so the loader.s features are off"'
mx --apply
check "T37 Apply ends safe mode and says so" '[ $RC -eq 0 -a ! -e "$GX/ff7r_loader.state" ] && grep -q "tries its features again at the next game start" $T/cli.log'
check "T37 after Apply: no note until the next game start" 'lnote | grep -qx "loader note: none"'
printf 'build=70000001 loader=%s phase=ok tries=1\r\n' "${LV#FF7R Loader v}" > "$GX/ff7r_loader.state"
mx --apply
check "T37 Apply keeps a game version the loader has marked good" '[ $RC -eq 0 -a -f "$GX/ff7r_loader.state" ] && ! grep -q "tries its features again" $T/cli.log'
mx --apply --set Fallbacks=1
check "T37 the experimental setting reaches the loader" '[ $RC -eq 0 ] && inisec "$GX/ff7r_loader.ini" Advanced | grep -qx "Fallbacks=1"'

gmode(){ tr -d '\r' < "$GX/ff7r_loader.ini" | awk -F= '/^\[Stack\]/{s=1;next} /^\[/{s=0} s&&$1=="Mode"{print $2}'; }
gowned(){ tr -d '\r' < "$GX/materia/installed.txt" | OW="G\\$1" awk -F'\t' '$1=="F"&&$3==ENVIRON["OW"]{print $2}'; }
echo "== T38 Luma 3.x (Nexus): standalone, no ReShade, own folders; optional DX12 renderer"
fresh t38; mx --apply
L="$MX/Mods/Luma"; mkdir -p "$L/Luma/Bin/DXC" "$L/Luma/Bin/DLSS" "$L/Luma/Shaders"
printf LUMA3DXGI > "$L/dxgi.dll"; printf DXC > "$L/Luma/Bin/DXC/dxcompiler.dll"; printf DXIL > "$L/Luma/Bin/DXC/dxil.dll"
printf DLSS3 > "$L/Luma/Bin/DLSS/nvngx_dlss.dll"; printf hlsl > "$L/Luma/Shaders/a.hlsl"
mx --status
check "T38 recognized as Luma, not another mod" 'grep -q "^Luma: Unverified: " $T/cli.log && ! grep -q "^Luma: Wrong folder" $T/cli.log'
mx --mod-install Luma --allow-unverified --stack DX11
check "T38 its own dxgi.dll and Luma\\Bin files in place" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMA3DXGI -a "$(cat "$GX/Luma/Bin/DXC/dxcompiler.dll")" = DXC -a -f "$GX/Luma/Shaders/a.hlsl" ]'
check "T38 listed as Luma's, no ReShade profile" '[ "$(gowned dxgi.dll)" = Luma ] && ! tr -d "\r" < $GX/materia/installed.txt | grep -q "^R"'
mx --apply --stack DX11
check "T38 before Luma's first run, Apply starts Luma's own settings file with Materia's DLSS model" '[ "$(tr -d "\r" < "$GX/Luma/Luma.toml" | grep -c "^DlssPreset = \"K\"$")" = 1 ]'
check "T38 Apply writes no ReShade.ini for it, mode DX11" '[ $RC -eq 0 -a ! -e "$GX/ReShade.ini" -a "$(gmode)" = DX11 ]'
printf '[Luma.SuperResolution]\nProvider = "Auto"\nDlssPreset = "K"\n\n[Game.PostProcessing]\nFXBloom = 25\nFXRCAS = 33\n' > "$GX/Luma/Luma.toml"   # as Luma writes it
mx --apply --stack DX11 --set Bloom=1 --set Vignette=1 --set MotionBlur=2 --set DLSSPreset=3
lt(){ tr -d '\r' < "$GX/Luma/Luma.toml" | grep -c "^$1\$"; }
check "T38 Materia's settings win over Luma 3.x: cvars written, Luma.toml set, its other keys kept" '[ $RC -eq 0 ] && grep -q "r.BloomQuality 0" $GX/ff7_cvars_dx11.txt && grep -q "ShowFlag.Vignette 0" $GX/ff7_cvars_dx11.txt && [ "$(lt "FXBloom = 0")" = 1 -a "$(lt "FXVignette = 0")" = 1 -a "$(lt "DlssPreset = \"M\"")" = 1 -a "$(lt "FXRCAS = 33")" = 1 -a "$(lt "Provider = \"Auto\"")" = 1 -a ! -e "$GX/ReShade.ini" ]'
mx --apply --stack DX11 --set Bloom=0 --set Vignette=0 --set DLSSPreset=0
check "T38 Game default and DLL default: Luma's own defaults again" '[ $RC -eq 0 ] && ! grep -q "FXBloom\|FXVignette\|DlssPreset" "$GX/Luma/Luma.toml" && [ "$(lt "FXRCAS = 33")" = 1 ]'
rm -f "$GX/Luma/Luma.toml"
mx --apply --stack DX12 --set Bloom=1 --set Vignette=1
check "T38 DX12 mode: Materia's Bloom and Vignette written there too" '[ $RC -eq 0 ] && grep -q "r.BloomQuality 0" $GX/ff7_cvars_dx12.txt && grep -q "ShowFlag.Vignette 0" $GX/ff7_cvars_dx12.txt'
mx --apply --stack DX11 --set Bloom=0 --set Vignette=0 --set MotionBlur=0 --set DLSSPreset=1
printf RSDXGI > "$MX/Mods/ReShade/dxgi.dll"
mx --mod-install ReShade --allow-unverified --stack DX11
check "T38 a ReShade copy goes beside Luma as ReShade64.dll" '[ "$(cat "$GX/ReShade64.dll")" = RSDXGI -a "$(cat "$GX/dxgi.dll")" = LUMA3DXGI ]'
mx --mod-remove ReShade --stack DX11
check "T38 ReShade disabled: Luma stays" '[ ! -e "$GX/ReShade64.dll" -a "$(cat "$GX/dxgi.dll")" = LUMA3DXGI ]'
mx --apply --stack LumaDX12
check "T38 DX12 + Luma: the loader starts DX12, Luma is in and the Luma settings apply there" '[ $RC -eq 0 ] && [ "$(gmode)" = DX12 ] && grep -q "r.DynamicRes.MinScreenPercentage 67" $GX/ff7_cvars_dx12.txt && [ "$(cat "$GX/dxgi.dll")" = LUMA3DXGI ]'
mx --apply --stack DX11
check "T38 DX11 + Luma again: back to DX11 and the DX12 file is the plain one" '[ "$(gmode)" = DX11 ] && ! grep -q "r.DynamicRes.MinScreenPercentage 67" $GX/ff7_cvars_dx12.txt'
printf 'FXRCAS = 33\n' >> "$GX/Luma/Luma.toml"                      # Luma ran and wrote its settings
mx --mod-remove Luma --stack DX11
check "T38 Luma out: its files are gone, its settings wait" '[ ! -e "$GX/dxgi.dll" -a "$(ls "$GX/Luma")" = Luma.toml ]'
mx --uninstall-game
check "T38 uninstall with Luma already out: its settings go too" '[ $RC -eq 0 -a ! -e "$GX/Luma" ]'

echo "== T39 the old, ReShade-based Luma: shown as old, never installed; a copy an older Materia installed comes out on Apply"
fresh t39; mx --apply
L="$MX/Mods/Luma"; printf luma > "$L/Luma-Final Fantasy VII Remake.addon"; printf OLDDXGI > "$L/dxgi.dll"
printf OLDDXGI > "$GX/dxgi.dll"; printf luma > "$GX/Luma-Final Fantasy VII Remake.addon"
G="$GX" record Luma 'G\dxgi.dll' "$GX/dxgi.dll"; G="$GX" record Luma 'G\Luma-Final Fantasy VII Remake.addon' "$GX/Luma-Final Fantasy VII Remake.addon"
iniput "$GX/ff7r_loader.ini" Mods Luma 1
mx --status --stack DX11
check "T39 its row says it is the old Luma" 'grep -q "^Luma: Old Luma: get Luma 3.x | Apply removes it" $T/cli.log'
mx --apply --stack LumaDX12 --allow-unverified
check "T39 Apply takes the old copy out and installs nothing of it" '[ $RC -eq 0 -a ! -e "$GX/dxgi.dll" -a ! -e "$GX/Luma-Final Fantasy VII Remake.addon" ] && ! tr -d "\r" < $GX/materia/installed.txt | grep -q "Luma"'
check "T39 says where to get Luma 3.x" 'grep -q "old, ReShade-based Luma" $T/cli.log'
mx --mod-install Luma --allow-unverified --stack DX11
check "T39 Enable never installs it" '[ ! -e "$GX/dxgi.dll" -a ! -e "$GX/Luma-Final Fantasy VII Remake.addon" ]'

echo "== T40 Luma 3.x moved up into the Mods folder: its Luma folder became Mods\\Luma, dxgi.dll lies loose in Mods"
fresh t40; mx --apply
L="$MX/Mods/Luma"; mkdir -p "$L/Bin/DXC" "$L/Bin/DLSS" "$L/Bin/Streamline" "$L/Shaders"
printf DXC > "$L/Bin/DXC/dxcompiler.dll"; printf SLI > "$L/Bin/Streamline/sl.interposer.dll"; printf hlsl > "$L/Shaders/a.hlsl"
cp $B/fixtures/ngx/nvngx_dlss_310.5.dll "$L/Bin/DLSS/nvngx_dlss.dll"; printf LUMA3DXGI > "$MX/Mods/dxgi.dll"
mx --status
check "T40 not taken for Streamline or DLSS files" '! grep "^Luma:" $T/cli.log | grep -q "Wrong folder"'
check "T40 says dxgi.dll is loose in Mods" 'grep -q "^Luma: dxgi.dll is loose in Mods" $T/cli.log'
mx --mod-install Luma --allow-unverified --stack DX11
check "T40 Install moves dxgi.dll in and installs Luma" '[ $RC -eq 0 -a -f "$L/dxgi.dll" -a ! -e "$MX/Mods/dxgi.dll" -a "$(cat "$GX/dxgi.dll")" = LUMA3DXGI ]'
check "T40 the Luma folder goes to <game>\\Luma" '[ "$(cat "$GX/Luma/Bin/DXC/dxcompiler.dll")" = DXC -a -f "$GX/Luma/Shaders/a.hlsl" -a ! -e "$GX/Bin" -a ! -e "$GX/Shaders" ]'
printf SLX > "$MX/Mods/NVIDIA/sl.interposer.dll"; cp $B/fixtures/ngx/nvngx_dlss_310.6.dll "$MX/Mods/NVIDIA/nvngx_dlss.dll"
mx --mod-install NVIDIA --allow-unverified --stack DX11
check "T40 a newer DLSS goes where Luma 3.x loads it; Streamline stays out" '[ $RC -eq 0 ] && cmp -s "$GX/Luma/Bin/DLSS/nvngx_dlss.dll" $B/fixtures/ngx/nvngx_dlss_310.6.dll && [ ! -e "$GX/nvngx_dlss.dll" -a ! -e "$GX/sl.interposer.dll" ]'
mx --status --stack DX11
check "T40 the NVIDIA files row says Enabled" 'grep "^NVIDIA:" $T/cli.log | grep -q "| Enabled$"'
cp $B/fixtures/ngx/nvngx_dlss_310.5.dll "$MX/Mods/NVIDIA/nvngx_dlss.dll"; cp $B/fixtures/ngx/nvngx_dlss_310.6.dll "$L/Bin/DLSS/nvngx_dlss.dll"
mx --apply --stack DX11 --allow-unverified
check "T40 an older DLSS never replaces Luma's" 'cmp -s "$GX/Luma/Bin/DLSS/nvngx_dlss.dll" $B/fixtures/ngx/nvngx_dlss_310.6.dll'

echo "== T41 a mod's download in another mod's folder: Install moves it to its own"
fresh t41; mx --apply
luma3 "$MX/Mods/Async"
mx --mod-install Async --stack DX12
check "T41 moved to Mods\\Luma, Async still empty" '[ $RC -eq 0 -a -f "$MX/Mods/Luma/dxgi.dll" -a -z "$(ls "$MX/Mods/Async")" ] && grep -q "Luma files moved to Mods.Luma" $T/cli.log'
luma3 "$MX/Mods/Async"
mx --mod-install Async --stack DX12
check "T41 never over a download already there" '[ $RC -ne 0 -a -f "$MX/Mods/Async/dxgi.dll" ] && grep -q "holds Luma files" $T/cli.log'

echo "== T42 Add download: archives, a zip inside an exe, single files and folders go to their mod's folder"
SYS="$("$WINE" winepath -u 'C:\windows\system32' 2>/dev/null | tr -d '\r')"
cp $B/tar_stub.exe "$SYS/tar.exe"
fresh t42; mx --apply
DL=$T/t42/dl; W="$DL/Luma-Final_Fantasy_VII_Remake 1974 3.1"; mkdir -p "$W/Luma/Bin/DXC" "$W/Luma/Shaders"
printf LUMA3DXGI > "$W/dxgi.dll"; printf DXC > "$W/Luma/Bin/DXC/dxcompiler.dll"; printf hlsl > "$W/Luma/Shaders/a.hlsl"
printf old > "$MX/Mods/Luma/old.addon"
( cd "$W" && zip -q -0 -r "$DL/luma3.zip" . )
dw(){ "$WINE" winepath -w "$1" | tr -d '\r'; }
mx --add "$(dw "$DL/luma3.zip")" --status
check "T42 zip: Luma, in Mods\\Luma, ready" '[ $RC -eq 0 -a -f "$MX/Mods/Luma/dxgi.dll" ] && grep -q "^add luma3.zip: OK Luma" $T/cli.log && grep -q "^Luma: Unverified" $T/cli.log'
check "T42 only the newest download kept: the old one out of Mods, no copy left behind" '[ ! -e "$MX/Mods/Luma/old.addon" -a ! -e "$MX/Mods/_adding" -a ! -e "$MX/Mods/_replaced" ] && grep -q "old files are in the Recycle Bin" $T/cli.log'
mx --add "$(dw "$W")"
check "T42 folder: copied, the download stays where it was" '[ $RC -eq 0 -a -f "$W/dxgi.dll" -a -f "$MX/Mods/Luma/dxgi.dll" -a -f "$MX/Mods/Luma/Luma/Bin/DXC/dxcompiler.dll" ]'
mkdir -p "$DL/rs"; printf RS64 > "$DL/rs/ReShade64.dll"; printf RS32 > "$DL/rs/ReShade32.dll"
( cd "$DL/rs" && zip -q -0 "$DL/rs.zip" ReShade64.dll ReShade32.dll ); { printf 'MZ setup code '; cat "$DL/rs.zip"; } > "$DL/ReShade_Setup_6.9.1_Addon.exe"
mx --add "$(dw "$DL/ReShade_Setup_6.9.1_Addon.exe")"
check "T42 ReShade's setup: ReShade64.dll taken out of it" '[ $RC -eq 0 -a "$(cat "$MX/Mods/ReShade/ReShade64.dll")" = RS64 ]'
printf reno > "$DL/renodx-ff7remake.addon64"
mx --add "$(dw "$DL/renodx-ff7remake.addon64")"
check "T42 a one-file mod" '[ $RC -eq 0 -a -f "$MX/Mods/RenoDX/renodx-ff7remake.addon64" -a -f "$DL/renodx-ff7remake.addon64" ]'
printf FIX > "$MX/Mods/FF7RemakeFix_1.0.asi"
mx --add "$(dw "$MX/Mods/FF7RemakeFix_1.0.asi")"
check "T42 a file loose in Mods is moved, not copied" '[ $RC -eq 0 -a -f "$MX/Mods/FF7RemakeFix/FF7RemakeFix_1.0.asi" -a ! -e "$MX/Mods/FF7RemakeFix_1.0.asi" ]'
printf hello > "$DL/notes.txt"; ( cd "$DL" && zip -q -0 "$DL/other.zip" notes.txt )
mx --add "$(dw "$DL/other.zip")"
check "T42 not a mod: says so, nothing left behind" '[ $RC -ne 0 -a ! -e "$MX/Mods/_adding" ] && grep -q "isn.t a mod Materia knows" $T/cli.log'
printf x > "$DL/broken.7z"
mx --add "$(dw "$DL/broken.7z")"
check "T42 an archive Windows can't open: extract it yourself" '[ $RC -ne 0 ] && grep -q "Windows couldn.t open broken.7z" $T/cli.log'
rm -f "$SYS/tar.exe"

echo "== T43 an older audited build: the newer one and where it is"
if [ -f "$B/fixtures/luma-github.addon" -a -f "$B/fixtures/luma-github-dxgi.dll" ]; then
    fresh t43; mx --apply
    cp "$B/fixtures/luma-github.addon" "$MX/Mods/Luma/Luma-Final Fantasy VII Remake.addon"; cp "$B/fixtures/luma-github-dxgi.dll" "$MX/Mods/Luma/dxgi.dll"
    mx --status
    check "T43 GitHub Luma (the old line): get Luma 3.x" 'grep -q "^Luma: Old Luma: get Luma 3.x" $T/cli.log'
else echo "NOT RUN T43 needs fixtures/luma-github.addon and luma-github-dxgi.dll (Luma GitHub 2026-11-16, not shipped)"; fi
if [ -f "$B/fixtures/luma31-dxgi.dll" -a -f "$B/fixtures/luma31-dxcompiler.dll" ]; then
    fresh t43b; mx --apply
    mkdir -p "$MX/Mods/Luma/Luma/Bin/DXC"
    cp "$B/fixtures/luma31-dxgi.dll" "$MX/Mods/Luma/dxgi.dll"; cp "$B/fixtures/luma31-dxcompiler.dll" "$MX/Mods/Luma/Luma/Bin/DXC/dxcompiler.dll"
    mx --status
    check "T43 Luma 3.1 itself: its build, never \"Newer\" (DXC's \"Microsoft\" is not Luma's build)" 'grep -q "^Luma: Verified (3.1, Nexus 2026-12-13)" $T/cli.log'
else echo "NOT RUN T43 Luma 3.1 needs fixtures/luma31-dxgi.dll and luma31-dxcompiler.dll (from the Nexus 1974 3.1 zip, not shipped)"; fi

echo "== T44 Materia's own in-game menu: off by default, DX11 and DX12, its key reaches the loader"
run --apply --preset recommended --stack DX11
check "T44 off by default, key End" '[ $RC -eq 0 -a "$(iniget Features OwnMenu)" = 0 -a "$(iniget Features OwnMenuKey)" = End -a "$(iniget Configurator OwnMenu)" = Off ]'
run --apply --stack DX11 --set OwnMenu=1 --set OwnMenuKey=2
check "T44 On with Page Down" '[ $RC -eq 0 -a "$(iniget Features OwnMenu)" = 1 -a "$(iniget Features OwnMenuKey)" = PageDown -a "$(iniget Configurator OwnMenu)" = "On (experimental)" ]'
run --apply --stack DX11 --key KeyDown=PageDown
check "T44 the menu's key can't also be an FOV key" '[ $RC -ne 0 ] && grep -q "Menu key: PageDown is also an FOV key" $T/cli.log && [ "$(iniget FOV KeyDown)" != PageDown ]'
run --apply --stack DX12 --set OwnMenu=1 --set OwnMenuKey=2
check "T44 DX12 too: the loader gets the menu and its key" '[ $RC -eq 0 -a "$(iniget Features OwnMenu)" = 1 -a "$(iniget Features OwnMenuKey)" = PageDown ]'
run --apply --preset recommended --stack DX11

echo "== T45 Streamline and DLSS-NR an older Materia installed: NVIDIA files takes over what it still has, the rest comes out"
fresh t45; mx --apply
printf SLX > "$GX/sl.interposer.dll"; printf NRX > "$GX/nvngx_dlssnr.dll"
G="$GX" record Streamline 'G\sl.interposer.dll' "$GX/sl.interposer.dll"; G="$GX" record DLSS-NR 'G\nvngx_dlssnr.dll' "$GX/nvngx_dlssnr.dll"
iniput "$GX/ff7r_loader.ini" Mods Streamline 1; iniput "$GX/ff7r_loader.ini" Mods DLSS-NR 1
mkdir -p "$MX/Mods/Streamline"; printf SLX > "$MX/Mods/Streamline/sl.interposer.dll"; printf reno > "$MX/Mods/RenoDX/renodx-ff7remake.addon64"
mx --mod-install RenoDX --allow-unverified --stack DX12
check "T45 the Streamline download moved into NVIDIA files" '[ -f "$MX/Mods/NVIDIA/Streamline/sl.interposer.dll" -a ! -e "$MX/Mods/Streamline" ]'
check "T45 the same Streamline stays in the game as NVIDIA files; the emptied DLSS-NR comes out" '[ $RC -eq 0 -a "$(cat "$GX/sl.interposer.dll")" = SLX -a ! -e "$GX/nvngx_dlssnr.dll" ] && tr -d "\r" < "$GX/materia/installed.txt" | grep -q "^F.NVIDIA.G.sl.interposer.dll" && ! tr -d "\r" < "$GX/materia/installed.txt" | grep -q "Streamline\|DLSS-NR"'
check "T45 NVIDIA files on, the old keys gone" '[ "$(G="$GX" iniget Mods NVIDIA)" = 1 -a -z "$(G="$GX" iniget Mods Streamline)" -a -z "$(G="$GX" iniget Mods DLSS-NR)" ]'

echo "== T46 Quick setup: enables the mods that are ready, lists the download pages of the rest"
fresh t46; mx --apply
luma3 "$MX/Mods/Luma"; printf FIX > "$MX/Mods/FF7RemakeFix/FF7RemakeFix.asi"
mx --quick-setup --allow-unverified --stack DX11
check "T46 DX11: Luma is ready, so it is enabled and in the game" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMADXGI ] && grep -q "^quick-setup: OK: Enabled: Luma\." $T/cli.log && ! grep -q "^quick setup: open" $T/cli.log'
check "T46 an optional mod that is downloaded stays off" '[ ! -e "$GX/FF7RemakeFix.asi" ] && ! grep "^quick-setup:" $T/cli.log | grep -q FF7RemakeFix'
mx --quick-setup --stack DX11
check "T46 DX11 again: nothing missing" 'grep -q "^quick-setup: OK: DX11 + Luma: nothing missing" $T/cli.log'
mx --quick-setup --stack DX12
check "T46 DX12: Async is missing, its download page is opened" 'grep -q "^quick setup: open https://www.nexusmods.com/finalfantasy7remake/mods/2130" $T/cli.log && grep -q "Still needed: Async Shader Compile" $T/cli.log && [ "$(grep -c "^quick setup: open" $T/cli.log)" = 1 ]'
printf reno > "$MX/Mods/RenoDX/renodx-ff7remake.addon64"; mx --mod-install RenoDX --allow-unverified --stack DX12
mx --quick-setup --stack DX12
check "T46 DX12 with RenoDX on: ReShade's page too" 'grep -q "^quick setup: open https://reshade.me" $T/cli.log && grep -q "^quick setup: open .*mods/2130" $T/cli.log'
printf RSDXGI > "$MX/Mods/ReShade/dxgi.dll"
mx --quick-setup --allow-unverified --stack DX12
check "T46 a ReShade download RenoDX needs is enabled" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = RSDXGI ] && grep -q "^quick-setup: OK: Enabled: ReShade" $T/cli.log'

echo "== T47 Materia without its mod downloads: Luma and RenoDX stay, and so does what they load"
fresh t47; mx --apply
luma3 "$MX/Mods/Luma"; cp $B/fixtures/ngx/nvngx_dlss_310.5.dll "$MX/Mods/Luma/Luma/Bin/DLSS/nvngx_dlss.dll"
cp $B/fixtures/ngx/nvngx_dlss_310.6.dll "$MX/Mods/NVIDIA/nvngx_dlss.dll"; printf RSDXGI > "$MX/Mods/ReShade/dxgi.dll"; printf SLX > "$MX/Mods/NVIDIA/sl.interposer.dll"
printf reno > "$MX/Mods/RenoDX/renodx-ff7remake.addon64"
for m in Luma NVIDIA ReShade; do mx --mod-install $m --allow-unverified --stack DX11; done
mx --status --stack DX11
check "T47 the report names the DLSS Luma loads and where it is from" 'grep -q "^DLSS in the game: SR 310.6.*(NVIDIA)" $T/cli.log'
mv "$MX/Mods" "$MX/Mods-away"
mx --apply --stack DX11
check "T47 DX11: Luma, its newer DLSS and ReShade stay" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMADXGI -a "$(cat "$GX/ReShade64.dll")" = RSDXGI ] && cmp -s "$GX/Luma/Bin/DLSS/nvngx_dlss.dll" $B/fixtures/ngx/nvngx_dlss_310.6.dll'
check "T47 the note names all three" 'grep "Still in the game, though missing" $T/cli.log | grep "Luma" | grep "NVIDIA files" | grep -q "ReShade"'
rm -rf "$MX/Mods"; mv "$MX/Mods-away" "$MX/Mods"
mx --mod-install RenoDX --allow-unverified --stack DX12
check "T47 DX12 set up" '[ "$(cat "$GX/dxgi.dll")" = RSDXGI -a "$(cat "$GX/sl.interposer.dll")" = SLX -a -f "$GX/renodx-ff7remake.addon64" ]'
mv "$MX/Mods" "$MX/Mods-away"
mx --apply --stack DX12
check "T47 DX12: RenoDX, ReShade and NVIDIA files stay" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = RSDXGI -a "$(cat "$GX/sl.interposer.dll")" = SLX -a -f "$GX/renodx-ff7remake.addon64" ] && ! grep -q "RenoDX needs ReShade" $T/cli.log'
mx --mod-remove RenoDX --stack DX12
check "T47 RenoDX turned off: what only it loads comes out too" '[ ! -e "$GX/renodx-ff7remake.addon64" -a ! -e "$GX/dxgi.dll" -a ! -e "$GX/sl.interposer.dll" ]'
rm -rf "$MX/Mods"; mv "$MX/Mods-away" "$MX/Mods"

echo "== T48 a mod file replaced by hand is set aside, not deleted, when the mod's new version goes in"
fresh t48; mx --apply; luma3 "$MX/Mods/Luma"; mx --mod-install Luma --allow-unverified --stack DX11
printf MINE > "$GX/dxgi.dll"; printf NEWDXGI > "$MX/Mods/Luma/dxgi.dll"
mx --mod-install Luma --allow-unverified --stack DX11
check "T48 the new version is in, the user's file in set-aside" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = NEWDXGI -a "$(cat "$GX/materia/set-aside/G/dxgi.dll")" = MINE ]'

echo "== T49 newer DLSS files nobody checked: Luma's own DLSS goes in meanwhile"
fresh t49; mx --apply; luma3 "$MX/Mods/Luma"
cp $B/fixtures/ngx/nvngx_dlss_310.5.dll "$MX/Mods/Luma/Luma/Bin/DLSS/nvngx_dlss.dll"; cp $B/fixtures/ngx/nvngx_dlss_310.6.dll "$MX/Mods/NVIDIA/nvngx_dlss.dll"
iniput "$GX/ff7r_loader.ini" Mods NVIDIA 1
mx --mod-install Luma --allow-unverified --stack DX11
check "T49 Luma has its own DLSS, and the note says NVIDIA files wait" '[ $RC -eq 0 ] && cmp -s "$GX/Luma/Bin/DLSS/nvngx_dlss.dll" $B/fixtures/ngx/nvngx_dlss_310.5.dll && grep -q "Not updated yet (unverified files): NVIDIA files" $T/cli.log'
mx --apply --allow-unverified --stack DX11
check "T49 trusted: the newer one takes its place" 'cmp -s "$GX/Luma/Bin/DLSS/nvngx_dlss.dll" $B/fixtures/ngx/nvngx_dlss_310.6.dll'

echo "== T50 a DLSS folder that is Mods\\DLSS stays where it is"
fresh t50; mkdir -p "$MX/Mods/DLSS/SR"; cp $B/fixtures/ngx/nvngx_dlss_310.6.dll "$MX/Mods/DLSS/SR/nvngx_dlss.dll"
mkdir -p "$MX/Data"; iniput "$MX/Data/Materia.ini" Materia DLSS "$(dw "$MX/Mods/DLSS")\\"
mx --status
check "T50 not moved into NVIDIA files, still the DLSS folder" '[ -f "$MX/Mods/DLSS/SR/nvngx_dlss.dll" -a ! -e "$MX/Mods/NVIDIA/DLSS" ] && grep -q "^DLSS folder: .*Mods.DLSS" $T/cli.log'

echo "== T51 Install: a download left by an interrupted run goes to the Recycle Bin; a folder that isn't one download is refused uncopied"
fresh t51; mx --apply; mkdir -p "$MX/Mods/_adding/Luma" "$T/t51/dl/pics"; LEFT=left-$$.dat; printf left > "$MX/Mods/_adding/Luma/$LEFT"
printf reno > "$T/t51/dl/renodx-ff7remake.addon64"; printf pic > "$T/t51/dl/pics/a.png"
mx --add "$(dw "$T/t51/dl/renodx-ff7remake.addon64")"
check "T51 added, and the old leftover is recoverable" '[ $RC -eq 0 -a -f "$MX/Mods/RenoDX/renodx-ff7remake.addon64" -a ! -e "$MX/Mods/_adding" ] && [ -n "$(find "${XDG_DATA_HOME:-$HOME/.local/share}/Trash/files" -name "$LEFT" 2>/dev/null)" ]'
mx --add "$(dw "$MX")"
check "T51 a folder that holds the Mods folder is refused" '[ $RC -ne 0 -a ! -e "$MX/Mods/_adding" ] && grep -q "holds more than one mod.s download" $T/cli.log'
mx --add "$(dw "$T/t51/dl/pics")"
check "T51 a folder with no mod is refused" '[ $RC -ne 0 -a ! -e "$MX/Mods/_adding" ] && grep -q "isn.t a mod Materia knows" $T/cli.log'

echo "== T52 Luma.toml: kept through Restore vanilla, removed by Uninstall"
fresh t52; mx --apply; luma3 "$MX/Mods/Luma"; mx --mod-install Luma --allow-unverified --stack DX11
printf '[Luma.Display]\nPaperWhite = 250\n' > "$GX/Luma/Luma.toml"; printf log > "$GX/Luma/Luma.log"
mx --restore-vanilla
check "T52 vanilla: Luma is out, its settings wait" '[ $RC -eq 0 -a ! -e "$GX/dxgi.dll" -a "$(ls "$GX/Luma" | tr "\n" " ")" = "Luma.log Luma.toml " ] && grep -q "PaperWhite = 250" "$GX/Luma/Luma.toml"'
mx --apply --stack DX11
check "T52 Apply: Luma is back with the user's settings" '[ "$(cat "$GX/dxgi.dll")" = LUMADXGI ] && grep -q "PaperWhite = 250" "$GX/Luma/Luma.toml"'
printf log > "$GX/Luma/Luma.log"; mx --uninstall-game
check "T52 Uninstall leaves nothing of Luma" '[ $RC -eq 0 -a ! -e "$GX/Luma" -a ! -e "$GX/dxgi.dll" ]'

echo "== T53 names outside the PC's code page: a preset and a Mods folder in Japanese"
fresh t53; export LC_ALL=C.UTF-8
mx --apply --set Bloom=1 --save-preset 'クラウド'
check "T53 preset saved under its name" '[ $RC -eq 0 ] && grep -q "^save-preset: OK" $T/cli.log && python3 -I -c "import sys; sys.exit(\"Name=クラウド\" not in open(sys.argv[1], encoding=\"utf-16\").read())" "$MX/Data/Materia.ini"'
mx --apply --preset 'クラウド'
check "T53 and found by it" '[ $RC -eq 0 ] && ! grep -q "unknown preset" $T/cli.log'
mkdir -p "$T/t53/モッド/Luma"; luma3 "$T/t53/モッド/Luma"
mx --mods-dir "$(dw "$T/t53/モッド")" --status; mx --status
check "T53 the Mods folder is remembered" 'grep -q "^Mods folder: .*モッド" $T/cli.log && grep -q "^Luma: Unverified" $T/cli.log'
unset LC_ALL

echo "== T54 Engine.ini that can't be read is left alone"
fresh t54; mx --apply --stack DX12
truncate -s 300M "$E"                                                       # past the size Materia reads: any read error looks the same
mx --apply --stack DX12
check "T54 Apply says so and doesn't write it" '[ $RC -ne 0 -a "$(stat -c %s "$E")" = 314572800 ] && grep -q "Could not read .*Engine.ini" $T/cli.log'
rm -f "$E"

echo "== T55 Quick setup installs a needed mod that was on before its download came"
fresh t55; mx --apply; iniput "$GX/ff7r_loader.ini" Mods Luma 1; mx --apply --stack DX11
luma3 "$MX/Mods/Luma"; mx --quick-setup --allow-unverified --stack DX11
check "T55 Luma goes in" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMADXGI ] && grep -q "^quick-setup: OK: Enabled: Luma" $T/cli.log'

echo "== T56 check at startup: once a day, silent offline, off means off"
fresh t56; mx --apply; UP=$T/upd56; mkdir -p $UP
printf '{"version":"9.9.9","notes":"n","zip":"Materia-9.9.9-portable.zip","sha256":"%064d"}' 0 > $UP/latest.json
python3 -I "$(dirname "$0")/update_server.py" $UP 18433 & S3=$!; sleep 1
last(){ tr -d '\r' < "$MX/Data/Materia.ini" | sed -n 's/^LastCheck=//p'; }
auto(){ mx --auto-check --update-base "http://127.0.0.1:${1:-18433}/"; }
auto 18439
check "T56 offline: no answer, not counted" 'grep -q "^auto-check: no answer" $T/cli.log && [ -z "$(last)" ]'
auto; check "T56 first time: asks and remembers when" 'grep -q "^auto-check: available 9.9.9" $T/cli.log && [ "$(( $(date +%s) - $(last) ))" -lt 60 ]'
auto; check "T56 the same day: doesn't ask" 'grep -q "^auto-check: not due" $T/cli.log'
for v in "25 hours ago=$(( $(date +%s) - 90000 ))" "a date in the future=$(( $(date +%s) + 90000 ))" "an unreadable date=soon"; do
    sed -i "s/^LastCheck=.*/LastCheck=${v#*=}\r/" "$MX/Data/Materia.ini"; auto
    check "T56 ${v%%=*}: asks again" 'grep -q "^auto-check: available" $T/cli.log'
done
sed -i "s/^LastCheck=.*/AutoCheck=0\r/" "$MX/Data/Materia.ini"; auto
check "T56 switched off: doesn't ask" 'grep -q "^auto-check: off" $T/cli.log && [ -z "$(last)" ]'
newest(){ tr -d '\r' < "$MX/Data/Materia.ini" | sed -n 's/^Newest=//p'; }
sed -i "/^AutoCheck=/d" "$MX/Data/Materia.ini"; auto
check "T56 the version found is remembered for later starts" '[ "$(newest)" = 9.9.9 ]'
mv $UP/latest.json $UP/away.json; sed -i "s/^LastCheck=.*/LastCheck=1000\r/" "$MX/Data/Materia.ini"; auto
check "T56 an error from GitHub counts as asked, and the version found stays" 'grep -q "^auto-check: error" $T/cli.log && [ "$(last)" -gt 1000 -a "$(newest)" = 9.9.9 ]'
sed 's/9\.9\.9/4.0.0/g' $UP/away.json > $UP/latest.json; sed -i "s/^LastCheck=.*/LastCheck=1000\r/" "$MX/Data/Materia.ini"; auto
check "T56 up to date: nothing left to announce" 'grep -q "^auto-check: up to date" $T/cli.log && [ -z "$(newest)" ]'
mv $UP/away.json $UP/latest.json; echo 403 > $UP/limited; : > $UP/requests.log
sed -i "s/^LastCheck=.*/LastCheck=1000\r/" "$MX/Data/Materia.ini"; auto
check "T56 at GitHub's hourly limit: found at the plain address, each asked once" 'grep -q "^auto-check: available 9.9.9" $T/cli.log && [ "$(cat $UP/requests.log)" = "$(printf "/latest.json\n/plain/latest.json")" -a "$(newest)" = 9.9.9 ]'
check "T56 nothing downloaded" '[ ! -e "$MX/Data/update" ]'
kill $S3 2>/dev/null; wait $S3 2>/dev/null

echo "== T57 big files are read once: Data/checked.txt remembers them until they change"
fresh t57; mx --apply; mkdir -p "$MX/Mods/NVIDIA"; BIG="$MX/Mods/NVIDIA/nvngx_dlss.dll"; K="$MX/Data/checked.txt"
sha(){ grep -i 'nvngx_dlss.dll' "$K" | cut -f3; }
head -c 2000000 /dev/zero > "$BIG"; touch -d '2026-01-02 03:04:05' "$BIG"; mx --status
check "T57 remembered with its SHA-256" '[ "$(sha)" = "$(sha256sum "$BIG" | cut -d" " -f1)" ]'
check "T57 no signature: asked again next time, never remembered as unsigned" '[ "$(grep -i nvngx_dlss.dll "$K" | cut -f4)" = -1 ]'
F=$(printf 'f%.0s' $(seq 64)); sed -i "s/$(sha)/$F/" "$K"; touch -d '2026-01-01' "$K"; O=$(stat -c %Y "$K"); mx --status
check "T57 same file: not read again, nothing rewritten" '[ "$(sha)" = $F -a "$(stat -c %Y "$K")" = $O ]'
head -c 2000000 /dev/zero | tr "\0" x > "$BIG"; mx --status
check "T57 changed file: read again" '[ "$(sha)" = "$(sha256sum "$BIG" | cut -d" " -f1)" ]'
printf 'junk\n\t\t\t\t\n1\t2\tabc\t1\tx\n' > "$K"; mx --status
check "T57 a damaged list is ignored" '[ $RC -eq 0 -a "$(sha)" = "$(sha256sum "$BIG" | cut -d" " -f1)" ]'
rm "$BIG"; head -c 1500000 /dev/zero > "$MX/Mods/NVIDIA/nvngx_dlssg.dll"; mx --status
check "T57 a deleted file is forgotten" '[ -z "$(sha)" ] && grep -qi nvngx_dlssg "$K"'

echo "== T58 Install: NVIDIA downloads sit side by side; only what a newer one replaces goes"
fresh t58; mx --apply; N="$MX/Mods/NVIDIA"; DL=$T/t58/dl; X=$B/fixtures/ngx; mkdir -p "$DL/sdk-1/bin" "$DL/sdk-2/bin" "$DL/old"
cp $X/nvngx_dlss_2.13.dll "$DL/sdk-1/bin/sl.interposer.dll"; cp $X/nvngx_dlss_310.5.dll "$DL/sdk-1/bin/nvngx_dlss.dll"; printf h > "$DL/sdk-1/sl.h"
cp $X/nvngx_dlss_2.14.dll "$DL/sdk-2/bin/sl.interposer.dll"; cp $X/nvngx_dlss_310.5.dll "$DL/sdk-2/bin/nvngx_dlss.dll"
cp $X/nvngx_dlss_310.6.dll "$DL/nvngx_dlssnr.dll"; cp $X/nvngx_dlss_310.6.dll "$DL/nvngx_dlss.dll"; cp $X/nvngx_dlss_310.5.dll "$DL/old/nvngx_dlssnr.dll"
mx --add "$(dw "$DL/sdk-1")"; mx --add "$(dw "$DL/nvngx_dlssnr.dll")"
check "T58 the SDK stays when another NVIDIA file comes" '[ $RC -eq 0 -a -f "$N/sdk-1/bin/sl.interposer.dll" -a -f "$N/nvngx_dlssnr/nvngx_dlssnr.dll" ] && ! grep -q "Recycle Bin" $T/cli.log'
mx --add "$(dw "$DL/nvngx_dlss.dll")"
check "T58 a newer DLSS takes only the SDK's older DLSS out" '[ $RC -eq 0 -a -f "$N/nvngx_dlss/nvngx_dlss.dll" -a ! -e "$N/sdk-1/bin/nvngx_dlss.dll" -a -f "$N/sdk-1/bin/sl.interposer.dll" ] && grep -q "Recycle Bin" $T/cli.log'
mx --add "$(dw "$DL/sdk-2")"
check "T58 a newer SDK replaces the old one whole, the newer DLSS stays" '[ $RC -eq 0 -a ! -e "$N/sdk-1" -a -f "$N/sdk-2/bin/sl.interposer.dll" -a -f "$N/nvngx_dlss/nvngx_dlss.dll" -a ! -e "$MX/Mods/_adding" ]'
mx --add "$(dw "$DL/old/nvngx_dlssnr.dll")"
check "T58 an older copy never pushes out a newer one" '[ $RC -eq 0 ] && cmp -s "$N/nvngx_dlssnr/nvngx_dlssnr.dll" "$DL/nvngx_dlssnr.dll"'
printf reno > "$MX/Mods/RenoDX/renodx-ff7remake.addon64"; mx --mod-install RenoDX --allow-unverified --stack DX12; mx --mod-install NVIDIA --allow-unverified --stack DX12
check "T58 the game gets all of them, each in its newest version" '[ $RC -eq 0 ] && cmp -s "$GX/nvngx_dlss.dll" $X/nvngx_dlss_310.6.dll && cmp -s "$GX/nvngx_dlssnr.dll" $X/nvngx_dlss_310.6.dll && cmp -s "$GX/sl.interposer.dll" $X/nvngx_dlss_2.14.dll'

echo "== T59 NVIDIA downloads under their own folder names are all read"
fresh t59; mx --apply; printf reno > "$MX/Mods/RenoDX/renodx-ff7remake.addon64"; mkdir -p "$MX/Mods/streamline-sdk-v2.14/bin" "$MX/Mods/dlssnr-310.6"
cp $X/nvngx_dlss_2.14.dll "$MX/Mods/streamline-sdk-v2.14/bin/sl.interposer.dll"; cp $X/nvngx_dlss_310.6.dll "$MX/Mods/dlssnr-310.6/nvngx_dlssnr.dll"
mx --mod-install RenoDX --allow-unverified --stack DX12; mx --mod-install NVIDIA --allow-unverified --stack DX12
check "T59 both are in the game" '[ $RC -eq 0 -a -f "$GX/sl.interposer.dll" -a -f "$GX/nvngx_dlssnr.dll" ]'
cp $X/nvngx_dlss_310.6.dll "$MX/Mods/NVIDIA/nvngx_dlss.dll"; mx --apply --allow-unverified --stack DX12
check "T59 still there once Mods/NVIDIA has files too" '[ $RC -eq 0 -a -f "$GX/sl.interposer.dll" -a -f "$GX/nvngx_dlssnr.dll" -a -f "$GX/nvngx_dlss.dll" ]'
mkdir -p "$T/t59/other/Streamline"; cp $X/nvngx_dlss_2.14.dll "$T/t59/other/Streamline/sl.interposer.dll"
mx --mods-dir "$(dw "$T/t59/other")" --status
check "T59 a Mods folder picked later: its old rows join NVIDIA files too" '[ -f "$T/t59/other/NVIDIA/Streamline/sl.interposer.dll" ]'

echo "== T60 DX12 + Luma, a graphics mode of its own"
fresh t60; mx --apply; luma3 "$MX/Mods/Luma"; mx --mod-install Luma --allow-unverified --stack LumaDX12
check "T60 Enable in that mode: Luma is in" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMADXGI ]'
mx --apply --stack LumaDX12
check "T60 Apply: DX12, the mode saved, the settings DX11 + Luma has" '[ $RC -eq 0 -a "$(gmode)" = DX12 -a "$(G="$GX" iniget Configurator Stack)" = LumaDX12 ] && cmp -s <(grep -v "^#\|^;" "$GX/ff7_cvars_dx12.txt") <(grep -v "^#\|^;" "$GX/ff7_cvars_dx11.txt")'
check "T60 DX12's own startup settings too" 'grep -q "r.D3D12.UseAllowTearing=1" "$E"'
printf RSDXGI > "$MX/Mods/ReShade/dxgi.dll"; mx --mod-install ReShade --allow-unverified --stack DX11; printf '[LUMASET]\r\n' > "$GX/ReShade.ini"
mx --apply --stack LumaDX12
check "T60 the ReShade beside Luma keeps its settings between the two Luma modes" '[ "$(cat "$GX/ReShade64.dll")" = RSDXGI ] && grep -q LUMASET "$GX/ReShade.ini"'
mx --mod-remove Luma --stack LumaDX12
check "T60 Luma disabled: out, the mode stays and the status says it is needed" '[ $RC -eq 0 -a "$(gmode)" = DX12 -a ! -e "$GX/dxgi.dll" ] && mx --status --stack LumaDX12 && grep -q "^Luma: .*Needed for this mode" $T/cli.log'
mx --apply --stack DX12
check "T60 DX12 + Async: the DX12 file has its own settings again" '! cmp -s <(grep -v "^#\|^;" "$GX/ff7_cvars_dx12.txt") <(grep -v "^#\|^;" "$GX/ff7_cvars_dx11.txt")'

echo "== T61 Install: the same version, a newer and an older one are told apart, and only the files the game uses are kept"
fresh t61; mx --apply; X=$B/fixtures/ngx; DL=$T/t61/dl; mkdir -p "$DL/a" "$DL/b" "$DL/c"
for d in a b c; do for f in ReShade32.dll ReShade32.json ReShade64.json ReShade32_XR.json ReShade64_XR.json; do printf $f > "$DL/$d/$f"; done; done
cp $X/nvngx_dlss_2.13.dll "$DL/a/ReShade64.dll"; cp $X/nvngx_dlss_2.14.dll "$DL/b/ReShade64.dll"; { cat $X/nvngx_dlss_2.14.dll; printf x; } > "$DL/c/ReShade64.dll"
compared(){ grep -q "^add compared: $1" $T/cli.log; }
mx --add "$(dw "$DL/a")"
check "T61 the first ReShade: only ReShade64.dll kept, the download untouched" '[ $RC -eq 0 -a "$(ls -A "$MX/Mods/ReShade")" = ReShade64.dll -a $(ls "$DL/a" | wc -l) -eq 6 ] && compared new'
mx --add "$(dw "$DL/a")"; check "T61 the same files again" '[ $RC -eq 0 ] && compared "same files"'
mx --add "$(dw "$DL/b")"; check "T61 a newer version" '[ $RC -eq 0 ] && compared newer && cmp -s "$MX/Mods/ReShade/ReShade64.dll" "$DL/b/ReShade64.dll"'
mx --add "$(dw "$DL/c")"; check "T61 the same version, other files" '[ $RC -eq 0 ] && compared "same version"'
mx --add "$(dw "$DL/a")"; check "T61 an older version" '[ $RC -eq 0 ] && compared older'
mx --mod-install ReShade --allow-unverified --stack DX12; printf reno > "$MX/Mods/RenoDX/renodx-ff7remake.addon64"; mx --mod-install RenoDX --allow-unverified --stack DX12
check "T61 none of ReShade's other files in the game" '[ $RC -eq 0 -a -f "$GX/dxgi.dll" ] && ! ls "$GX" | grep -q "ReShade.*json\|ReShade32"'
mkdir -p "$DL/l"; luma3 "$DL/l"; mkdir -p "$DL/l/Luma/Licenses/DXP"; printf mit > "$DL/l/Luma/Licenses/Zydis.txt"; printf c > "$DL/l/Luma/Licenses/DXP/copyright"; printf r > "$DL/l/readme.txt"
mx --add "$(dw "$DL/l")"
check "T61 Luma without its license texts and readme" '[ $RC -eq 0 -a -f "$MX/Mods/Luma/dxgi.dll" -a -d "$MX/Mods/Luma/Luma/Bin" -a ! -e "$MX/Mods/Luma/Luma/Licenses" -a ! -e "$MX/Mods/Luma/readme.txt" ]'
cp -r "$DL/l/Luma/Licenses" "$MX/Mods/Luma/Luma/"; mx --mod-install Luma --allow-unverified --stack DX11
check "T61 a Luma unzipped by hand: its license texts stay out of the game" '[ $RC -eq 0 -a -f "$GX/dxgi.dll" -a ! -e "$GX/Luma/Licenses" ] && ! grep -q "left out" <(grep "^Luma:" $T/cli.log)'
mkdir -p "$MX/Mods/my download"; cp "$DL/b/ReShade64.dll" "$DL/b/ReShade64.json" "$MX/Mods/my download/"
mx --add "$(dw "$MX/Mods/my download")"
check "T61 a download already in the Mods folder: moved, its other files to the Recycle Bin" '[ $RC -eq 0 -a ! -e "$MX/Mods/my download" -a "$(ls -A "$MX/Mods/ReShade")" = ReShade64.dll -a ! -e "$MX/Mods/_adding" ]'
mkdir -p "$DL/n/bin/x64" "$DL/n/include"; cp $X/nvngx_dlss_2.14.dll "$DL/n/bin/x64/sl.interposer.dll"; cp $X/nvngx_dlss_310.6.dll "$DL/n/bin/x64/nvngx_dlss.dll"; cp $X/nvngx_dlss_310.6.dll "$DL/n/bin/x64/nvngx_dlssd.dll"
printf h > "$DL/n/include/sl.h"; printf b > "$DL/n/build.bat"; printf e > "$DL/n/bin/x64/ngx_update.exe"
mx --add "$(dw "$DL/n")"
check "T61 an SDK: only the DLLs the game can use" '[ $RC -eq 0 -a "$(cd "$MX/Mods/NVIDIA" && find . -type f | sort | tr "\n" " ")" = "./n/bin/x64/nvngx_dlss.dll ./n/bin/x64/sl.interposer.dll " ]'
mx --add "$(dw "$DL/n")"; check "T61 the same SDK again" '[ $RC -eq 0 ] && compared "same files"'

echo "== T62 Materia's list in the game folder can't lead it to files outside the game's folders"
fresh t62; mx --apply; IL="$GX/materia/installed.txt"
printf precious > "$T/t62/precious.txt"; printf kept > "$T/t62/kept.txt"; printf mine > "$GX/ReShade.ini"
UPS='..\\..\\..\\..'
{ printf 'F\tLuma\tG\\'"$UPS"'\\precious.txt\t%s\r\n' "$(printf precious | sha256sum | cut -c1-64)"; printf 'F\tLuma\tG\\'"$UPS"'\\kept.txt\t00\r\n'
  printf 'F\t'"$UPS"'\tG\\a.dll\t00\r\nF\tLuma\tG\t00\r\nF\tLuma\t\t00\r\nF\tLuma\tX\\b.dll\t00\r\nB\tG\\back.txt\t'"$UPS"'\\..\\kept.txt\r\nB\tP\r\nB\t\tbackup\\x\r\nR\t'"$UPS"'\\..\\rs\r\n'; } >> "$IL"
mx --apply; check "T62 Apply still works" '[ $RC -eq 0 ] && grep -q "xinput1_3.dll" "$IL"'
check "T62 the lines that lead elsewhere are gone from the list" '! grep -q "\.\.\|b.dll" "$IL"'
mx --uninstall-game; check "T62 files outside the game are untouched after Uninstall" '[ $RC -eq 0 -a "$(cat "$T/t62/precious.txt")" = precious -a "$(cat "$T/t62/kept.txt")" = kept -a ! -e "$T/t62/rs" -a "$(cat "$GX/ReShade.ini")" = mine ]'

echo "== T63 a list that can't be read is never replaced: it knows where the game's originals are"
fresh t63; mx --apply; IL="$GX/materia/installed.txt"; truncate -s 300M "$IL"
mx --apply; check "T63 Apply says so" '[ $RC -ne 0 -a "$(stat -c %s "$IL")" = 314572800 ] && grep -q "Could not read .*installed.txt" $T/cli.log'
rm -f "$IL"

echo "== T64 another portable program in Materia's folder keeps its Data folder and files"
fresh t64; mx --apply; mkdir -p "$MX/Data/update" "$MX/Data/saves"; mkdir -p "$MX/Data/update/"{old,new}; printf new | tee "$MX/Data/update/new.exe" "$MX/Data/update/old/a.exe" > "$MX/Data/update/new/a.exe"; printf '[Update]\r\nChannel=Stable\r\n' > "$MX/Data/update.ini"
printf s > "$MX/Data/settings.ini"; printf s > "$MX/Data/saves/1.sav"; printf theirs > "$MX/version.dll"; printf MIT > "$MX/LICENSE.txt"
mx --status; check "T64 a start leaves its update.ini alone" '[ $RC -eq 0 -a -f "$MX/Data/update.ini" ]'
export MATERIA_SETTINGS_COPY="$(dw "$T/t64/copy")"
mx --uninstall delete
check "T64 Uninstall takes only Materia's files" '[ $RC -eq 0 -a ! -e "$MX/Data/Materia.ini" -a ! -e "$MX/Data/checked.txt" ] && [ "$(cd "$MX/Data" && find . -type f | sort | tr "\n" " ")" = "./saves/1.sav ./settings.ini ./update.ini ./update/new.exe ./update/new/a.exe ./update/old/a.exe " ]'
check "T64 its version.dll and LICENSE.txt too" '[ "$(cat "$MX/version.dll")" = theirs -a "$(cat "$MX/LICENSE.txt")" = MIT ]'
unset MATERIA_SETTINGS_COPY

echo "== T65 an update leaves another program's files alone, and one cut short is put right"
fresh t65; mx --apply; UP=$T/upd65; mkdir -p $UP; printf MIT > "$MX/LICENSE.txt"; printf 'GNU GENERAL PUBLIC LICENSE' > $T/gpl; printf 'readme 9.9.9' > $T/readme-next.txt; printf old > "$MX/Materia README.txt"
mkzip $UP/Materia-9.9.9-portable.zip "Materia.exe=$B/fixtures/update/Materia.exe" "version.dll=$M/version.dll" "Materia README.txt=$T/readme-next.txt" "LICENSE.txt=$T/gpl"
mkzip $UP/Materia-9.9.8-portable.zip "Materia README.txt=$T/readme-next.txt"
python3 -I "$(dirname "$0")/update_server.py" $UP 18434 & S4=$!; sleep 1
upd(){ latest $UP $1 Materia-$1-portable.zip $(sha256sum $UP/Materia-$1-portable.zip | cut -c1-64); mx --install-update --update-base http://127.0.0.1:18434/; }
export MATERIA_TEST_STOP=after-first-move; upd 9.9.9; unset MATERIA_TEST_STOP
check "T65 cut short: Materia.exe is still there and the old one" '[ $RC -eq 99 ] && cmp -s "$MX/Materia.exe" $M/Materia.exe && [ ! -e "$MX/version.dll" -o ! -e "$MX/Materia README.txt" ]'
upd 9.9.8                                                                  # refused: it has no Materia.exe; what was moved out goes back first
check "T65 the files it had moved out are back" '[ $RC -ne 0 ] && cmp -s "$MX/version.dll" $M/version.dll && [ "$(cat "$MX/Materia README.txt")" = old -a ! -e "$MX/Data/update" ]'
export MATERIA_TEST_STOP=before-exe; upd 9.9.9; unset MATERIA_TEST_STOP
check "T65 cut short later: other files are new, Materia.exe is not" '[ $RC -eq 99 -a "$(cat "$MX/Materia README.txt")" = "readme 9.9.9" ] && cmp -s "$MX/Materia.exe" $M/Materia.exe'
mkdir "$MX/x"; mv "$MX/Materia README.txt" "$MX/x/"; mkdir -p "$MX/Materia README.txt/in"; upd 9.9.8    # its place is taken: it can't go back
check "T65 a file that can't go back is kept" '[ $RC -ne 0 ] && grep -q "Could not put back" $T/cli.log && [ "$(cat "$MX/Data/update/old/Materia README.txt")" = old ]'
rm -r "$MX/Materia README.txt"; mv "$MX/x/Materia README.txt" "$MX/"; rmdir "$MX/x"; upd 9.9.8
check "T65 the next try puts the old version's files back" '[ "$(cat "$MX/Materia README.txt")" = old -a ! -e "$MX/Data/update" ]'
printf broken > $T/broken.exe; mkzip $UP/Materia-9.9.7-portable.zip "Materia.exe=$T/broken.exe" "version.dll=$T/broken.exe" "Materia README.txt=$T/readme-next.txt"; upd 9.9.7
check "T65 a new version that doesn't start: the old one is back, whole" '[ $RC -ne 0 ] && grep -q "was put back" $T/cli.log && cmp -s "$MX/Materia.exe" $M/Materia.exe && cmp -s "$MX/version.dll" $M/version.dll && [ "$(cat "$MX/Materia README.txt")" = old -a ! -e "$MX/Materia.old.exe" -a ! -e "$MX/Data/update" ]'
upd 9.9.9
for i in $(seq 1 60); do [ ! -e "$MX/Materia.old.exe" ] && grep -q "^updated:" "$MX/materia_cli.log" 2>/dev/null && break; sleep 1; done
check "T65 updated, the other program's LICENSE.txt is as it was" 'cmp -s "$MX/Materia.exe" $B/fixtures/update/Materia.exe && [ "$(cat "$MX/Materia README.txt")" = "readme 9.9.9" -a "$(cat "$MX/LICENSE.txt")" = MIT ]'
kill $S4 2>/dev/null; wait $S4 2>/dev/null

echo "== T66 Uninstall keeps a mod file you replaced by hand"
fresh t66; mx --apply; luma3 "$MX/Mods/Luma"; mx --mod-install Luma --allow-unverified --stack DX11
printf MYOWN > "$GX/dxgi.dll"; mx --mod-remove Luma --stack DX11; mx --uninstall-game
check "T66 it is in set-aside" '[ $RC -eq 0 -a "$(cat "$GX/materia/set-aside/G/dxgi.dll")" = MYOWN -a ! -e "$GX/materia/keep" ]'

echo "== T67 Uninstall removes only the ff7 files Materia makes, and your own settings files come back"
fresh t67; printf 'r.Mine 1' > "$GX/ff7_cvars_dx12.txt"; printf note > "$GX/ff7_notes.txt"; mkdir -p "$GX/ff7r_save_editor"; printf e > "$GX/ff7r_save_editor/a.txt"
mx --apply; check "T67 your file is kept as .bak" '[ $RC -eq 0 -a "$(cat "$GX/ff7_cvars_dx12.txt.bak")" = "r.Mine 1" ] && grep -q "saved as ff7_cvars_dx12.txt.bak" $T/cli.log'
printf 'r.Mine 2' > "$GX/ff7_cvars_dx12.txt"; mx --apply
check "T67 a second one is kept too" '[ $RC -eq 0 -a "$(cat "$GX/ff7_cvars_dx12.txt.bak")" = "r.Mine 1" -a "$(cat "$GX/ff7_cvars_dx12.txt.bak.2")" = "r.Mine 2" ]'
truncate -s 300M "$GX/ff7_cvars_dx12.txt"; mx --apply
check "T67 one that can't be read is left alone" '[ $RC -ne 0 -a "$(stat -c %s "$GX/ff7_cvars_dx12.txt")" = 314572800 ]'; rm -f "$GX/ff7_cvars_dx12.txt"
mx --apply; mx --uninstall-game
check "T67 Uninstall: your file is back, other programs' files are untouched" '[ $RC -eq 0 -a "$(cat "$GX/ff7_cvars_dx12.txt")" = "r.Mine 1" -a "$(cat "$GX/ff7_notes.txt")" = note -a -f "$GX/ff7r_save_editor/a.txt" -a ! -e "$GX/ff7_cvars_dx11.txt" -a ! -e "$GX/ff7_cvars_user.txt" -a ! -e "$GX/ff7r_loader.ini" ]'

echo "== T68 Engine.ini and the game's options file: never without a backup, never half written"
fresh t68; rm -f "$E" "$E.ff7r-backup"; printf '[Mine]\r\na=1\r\n' > "$E"; cp "$E" $T/engine.mine
ln -s "$T/t68/nowhere/x" "$E.ff7r-backup"; mx --apply --stack DX12
check "T68 no backup possible: left as it is" '[ $RC -ne 0 ] && cmp -s "$E" $T/engine.mine && grep -q "Could not back up .*Engine.ini" $T/cli.log'
rm -f "$E.ff7r-backup"; I1=$(stat -c %i "$E"); ln "$E" $T/engine.hold; mx --apply --stack DX12
check "T68 written beside it, then swapped in" '[ $RC -eq 0 -a "$(stat -c %i "$E")" != $I1 -a ! -e "$E.tmp" ] && cmp -s $T/engine.hold $T/engine.mine && cmp -s "$E.ff7r-backup" $T/engine.mine'
rm -f $T/engine.hold; truncate -s 300M "$E"; mx --uninstall-game
check "T68 Uninstall keeps the backup while Engine.ini can't be put right" '[ $RC -ne 0 -a -f "$E.ff7r-backup" ]'
rm -f "$E" "$E.ff7r-backup"; printf '\376\377\0[\0M\0]\0\r\0\n' > "$E"; cp "$E" $T/engine.be; mx --apply --stack DX12
check "T68 an encoding Materia doesn't know: left as it is" '[ $RC -ne 0 ] && cmp -s "$E" $T/engine.be && grep -q "encoding" $T/cli.log'
mx --uninstall-game; check "T68 Uninstall doesn't need it when nothing in it is Materia's" '[ $RC -eq 0 ] && cmp -s "$E" $T/engine.be'; rm -f "$E" "$E.ff7r-backup"
rm -f "$SV/ff7remakedevice.sav.ff7r-backup"; cp $T/sav.before "$SV/ff7remakedevice.sav"; ln -s "$T/t68/nowhere/x" "$SV/ff7remakedevice.sav.ff7r-backup"; mx --apply --stack DX12 --set GameMenu=1
check "T68 no backup of the options file possible: left as it is" 'cmp -s "$SV/ff7remakedevice.sav" $T/sav.before'; rm -f "$SV/ff7remakedevice.sav.ff7r-backup"

echo "== T69 a settings copy never replaces another copy's settings"
fresh t69; mx --apply; SC9="$T/t69/copy"; mkdir -p "$SC9"; printf '[Preset1]\r\nName=Old one\r\n' > "$SC9/Materia.ini"; printf old > "$SC9/ff7r_loader.ini"
mx --settings-copy "$(dw "$SC9")"
check "T69 Settings copy: the older settings are in a folder of their own" '[ $RC -eq 0 ] && grep -q "Old one" "$SC9/Older settings "*/Materia.ini && [ "$(cat "$SC9/Older settings "*/ff7r_loader.ini)" = old ] && ! grep -q "Old one" "$SC9/Materia.ini"'
SCB="$T/t69/blocked"; mkdir -p "$SCB"; printf '[Preset1]\r\nName=Old one\r\n' > "$SCB/Materia.ini"; printf old > "$SCB/ff7r_loader.ini"
"$WINE" cmd.exe /c "ping -n 15 127.0.0.1 >nul <$(dw "$SCB/Materia.ini")" & HOLD=$!; sleep 2      # a program has the file open
mx --settings-copy "$(dw "$SCB")"; wait $HOLD
check "T69 one that can't all move aside stays whole" '[ $RC -ne 0 -a "$(cat "$SCB/ff7r_loader.ini")" = old -a "$(ls "$SCB" | wc -l)" -eq 2 ] && grep -q "Old one" "$SCB/Materia.ini"'
mx --settings-copy "$(dw "$SC9")"; mx --apply; mx --settings-copy "$(dw "$SC9")"; check "T69 its own copy is just updated" '[ $RC -eq 0 -a $(ls -d "$SC9/Older settings "* | wc -l) -eq 1 ]'
fresh t69b; mx --apply; mkdir -p "$T/t69b/copy"; printf '[Preset1]\r\nName=Old one\r\n' > "$T/t69b/copy/Materia.ini"; export MATERIA_SETTINGS_COPY="$(dw "$T/t69b/copy")"
mx --uninstall keep
check "T69 Uninstall and keep my settings: the older ones stay too" '[ $RC -eq 0 ] && grep -q "Old one" "$T/t69b/copy/Older settings "*/Materia.ini && [ -f "$T/t69b/copy/ff7r_loader.ini" ]'
unset MATERIA_SETTINGS_COPY

echo "== T70 Install: a download that links to another folder is refused, and that folder is untouched"
fresh t70; mx --apply; OUT="$T/t70/outside"; mkdir -p "$OUT"; printf precious > "$OUT/keep.txt"; luma3 "$MX/Mods/dl"; ln -s "$OUT" "$MX/Mods/dl/extra"
mx --add "$(dw "$MX/Mods/dl")"
check "T70 a link inside" '[ $RC -ne 0 -a "$(cat "$OUT/keep.txt")" = precious -a -f "$MX/Mods/dl/dxgi.dll" -a ! -e "$MX/Mods/_adding" ] && grep -q "link to another folder" $T/cli.log'
rm "$MX/Mods/dl/extra"; luma3 "$OUT"; ln -s "$OUT" "$MX/Mods/dl2"; mx --add "$(dw "$MX/Mods/dl2")"
check "T70 the folder is itself a link" '[ $RC -ne 0 -a "$(cat "$OUT/keep.txt")" = precious -a -f "$OUT/dxgi.dll" ]'
mx --add "$(dw "$MX/Mods/dl")"; check "T70 without links it goes in" '[ $RC -eq 0 -a -f "$MX/Mods/Luma/dxgi.dll" ]'

echo; echo "TOTAL FAILURES: $FAIL"
[ $FAIL -eq 0 ]
