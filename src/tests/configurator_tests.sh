#!/bin/bash
# configurator_tests.sh <build dir> -- scenario tests for Materia.exe (command-line mode) under Wine.
# The build dir must hold version.dll, Materia.exe and a copy of the game's ff7remake_.exe. Optional: <build dir>/fixtures/
# d3d12.dll (the audited Async Shader Compile build) for the verified-hash test.
# Builds a portable Materia folder and a fake game folder in <build dir>/cfgtest and checks the Mods folders (file
# identification, checks, wrong folders), per-mod install and removal, backups, graphics modes, ReShade settings per
# mode, SCSKiller's recorder, pak mods, Restore vanilla, Uninstall, moving from FF7R Configurator 3.x, Engine.ini blocks,
# presets and the in-game options file. Needs wine64.
B="$(cd "${1:?usage: configurator_tests.sh <build dir>}" && pwd)"
export WINEDEBUG=-all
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

echo "== T1 first run: no mods"
run --apply
check "T1 rc 0" '[ $RC -eq 0 ]'
check "T1 mode Off" '[ "$(iniget Stack Mode)" = Off ]'
check "T1 Mods folders made" '[ -d $MD/Luma -a -d $MD/Async -a -d $MD/Streamline -a -d $MD/DLSS5 -a -d $MD/DLSS-NR -a ! -e $MD/Movies60 ]'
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
L=$MD/Luma/Luma-Final_Fantasy_VII_Remake; mkdir -p "$L/Luma/Final Fantasy VII Remake"
printf luma > "$L/Luma-Final Fantasy VII Remake.addon"; printf LUMADXGI > $L/dxgi.dll; printf LUMADLSS > $L/nvngx_dlss.dll
printf hlsl > "$L/Luma/Final Fantasy VII Remake/a.hlsl"; printf r > $L/README.txt; printf x > $L/foo.dat; printf MZ > $L/setup.exe
run --status
check "T2 wrapper folder skipped, unverified build" 'grep -q "^Luma: Unverified: " $T/cli.log'
check "T2 unknown and program files reported" 'grep "^Luma:" $T/cli.log | grep -q "left out: foo.dat" && grep "^Luma:" $T/cli.log | grep -q "programs: .*setup.exe"'
cp "$L/Luma-Final Fantasy VII Remake.addon" $L/dxgi.dll $MD/Async/
run --status
check "T2 wrong folder" 'grep -q "^Async: Wrong folder: Luma files" $T/cli.log'
rm $MD/Async/*

echo "== T3 install Luma"
run --mod-install Luma --stack DX11
check "T3 unverified refused without consent" '[ $RC -ne 0 ] && grep -q "unverified files" $T/cli.log && [ ! -e "$G/Luma-Final Fantasy VII Remake.addon" ]'
run --mod-install Luma --allow-unverified --stack DX11
check "T3 rc 0" '[ $RC -eq 0 ]'
check "T3 files in place" '[ "$(cat $G/dxgi.dll)" = LUMADXGI -a -f "$G/Luma-Final Fantasy VII Remake.addon" -a -f "$G/Luma/Final Fantasy VII Remake/a.hlsl" -a "$(cat $G/nvngx_dlss.dll)" = LUMADLSS ]'
check "T3 extras left out" '[ ! -e $G/foo.dat -a ! -e $G/setup.exe -a ! -e $G/README.txt ]'
check "T3 listed as Luma's" '[ "$(owned dxgi.dll)" = Luma -a "$(owned "Luma\\Final Fantasy VII Remake\\a.hlsl")" = Luma ]'
check "T3 enabled" '[ "$(iniget Mods Luma)" = 1 ]'
run --apply --stack DX11
check "T3 apply keeps it" '[ $RC -eq 0 -a "$(iniget Stack Mode)" = DX11 -a -f "$G/Luma-Final Fantasy VII Remake.addon" ]'
check "T3 Engine.ini tearing block removed (DX11)" '! grep -q "UseAllowTearing" "$E"'

echo "== T4 Async: verified hash, mode switch"
if [ -f "$B/fixtures/d3d12.dll" ]; then cp "$B/fixtures/d3d12.dll" $MD/Async/; VER=1; else printf ASYNC > $MD/Async/d3d12.dll; VER=0; fi
printf r > $MD/Async/readme.txt
run --status
check "T4 audited build recognized" '[ $VER -eq 0 ] || grep -q "^Async: Verified (Nexus 2130)" $T/cli.log'
run --mod-install Async --allow-unverified --stack DX11
check "T4 waits for its mode" '[ $RC -eq 0 -a ! -e $G/d3d12.dll ] && grep -q "goes in when you use DX12" $T/cli.log'
run --apply --stack DX12
check "T4 d3d12 in" 'cmp -s $G/d3d12.dll $MD/Async/d3d12.dll'
check "T4 Luma out" '[ ! -e "$G/Luma-Final Fantasy VII Remake.addon" -a ! -e $G/Luma -a ! -e $G/dxgi.dll -a ! -e $G/nvngx_dlss.dll ]'
run --apply --stack DX11
check "T4 back to DX11" '[ ! -e $G/d3d12.dll -a "$(cat $G/dxgi.dll)" = LUMADXGI ]'

echo "== T5 RenoDX: borrowed ReShade, original kept, ReShade settings per mode"
run --apply --stack DX12
printf MYDXGI > $G/dxgi.dll
printf reno > $MD/RenoDX/renodx-ff7remake.addon64
run --mod-install RenoDX --allow-unverified --stack DX12
check "T5 RenoDX in, Luma's ReShade borrowed" '[ -f $G/renodx-ff7remake.addon64 -a "$(cat $G/dxgi.dll)" = LUMADXGI -a "$(owned dxgi.dll)" = RenoDX ]'
check "T5 original dxgi kept" '[ "$(cat $G/materia/backup/G/dxgi.dll)" = MYDXGI ]'
check "T5 Streamline note" 'grep -q "need NVIDIA Streamline" $T/cli.log'
printf 'renoini' > $G/ReShade.ini
run --apply --stack DX11
check "T5 DX12 ReShade settings stored" '[ "$(cat $G/materia/reshade/DX12/ReShade.ini)" = renoini ] && ! grep -q renoini $G/ReShade.ini'
check "T5 dxgi now Luma's" '[ "$(cat $G/dxgi.dll)" = LUMADXGI -a "$(owned dxgi.dll)" = Luma ]'
printf 'lumaini' > $G/ReShade.ini
run --apply --stack DX12
check "T5 settings swap" '[ "$(cat $G/ReShade.ini)" = renoini ] && head -1 $G/materia/reshade/DX11/ReShade.ini | grep -q "^lumaini"'
printf '[renodx-preset1]\r\nFXBloom=50\r\nToneMapType=3\r\n\r\n[renodx-preset2]\r\nFXVignette=50\r\n' > $G/ReShade.ini
run --apply --stack DX12 --set Bloom=1 --set Vignette=1
rx(){ tr -d '\r' < $G/ReShade.ini | grep -c "^$1\$"; }
check "T5 Materia's Bloom and Vignette win over RenoDX's, in every preset" '[ $RC -eq 0 -a "$(rx FXBloom=0)" = 2 -a "$(rx FXVignette=0)" = 2 -a "$(rx ToneMapType=3)" = 1 ]'
run --apply --stack DX12 --set Bloom=0 --set Vignette=0
check "T5 Game default: RenoDX's own default again, its other settings kept" '[ $RC -eq 0 ] && ! grep -q "^FXBloom\|^FXVignette" $G/ReShade.ini && [ "$(rx ToneMapType=3)" = 1 ]'
printf '[GENERAL]\r\nX=1\r\n[INPUT]\r\nKeyScreenshot=0,0,0,0\r\n[SCREENSHOT]\r\nSavePath=.\\shots\r\n' > $G/ReShade.ini
run --apply --stack DX11
check "T5 the player's ReShade keys follow to the other mode, its own settings stay" 'tr -d "\r" < $G/ReShade.ini | grep -qx "KeyScreenshot=0,0,0,0" && tr -d "\r" < $G/ReShade.ini | grep -qx "SavePath=.\\\\shots" && head -1 $G/ReShade.ini | grep -q "^lumaini" && ! grep -q "^X=1" $G/ReShade.ini'
run --apply --stack DX12; printf 'renoini' > $G/ReShade.ini
run --mod-remove RenoDX --stack DX12
check "T5 remove puts the original back" '[ $RC -eq 0 -a "$(cat $G/dxgi.dll)" = MYDXGI -a ! -e $G/renodx-ff7remake.addon64 -a ! -e $G/materia/backup/G/dxgi.dll ]'
check "T5 ReShade settings stored when no ReShade" '[ ! -e $G/ReShade.ini -a "$(cat $G/materia/reshade/DX12/ReShade.ini)" = renoini ]'
rm $G/dxgi.dll

echo "== T6 DLSS 5 for Luma: config edits survive remove and reinstall"
mkdir -p $MD/DLSS5/reshade-shaders/Shaders
printf D5DXGI > $MD/DLSS5/dxgi.dll; printf d5 > $MD/DLSS5/renodx-dlss5.addon64; printf feed > $MD/DLSS5/dlss5-feed.addon64
printf 'enabled=1\r\n' > $MD/DLSS5/dlss5-feed.cfg; printf 'Techniques=X\r\n' > $MD/DLSS5/REMAKE.ini; printf fx > $MD/DLSS5/reshade-shaders/Shaders/a.fx
printf '[GENERAL]\r\nPresetPath=.\\REMAKE.ini\r\n' > $MD/DLSS5/ReShade.ini; printf '' > $MD/DLSS5/ReShadePreset.ini
run --mod-install DLSS5 --allow-unverified --stack DX11
check "T6 rc 0" '[ $RC -eq 0 ]'
check "T6 DLSS 5's ReShade wins" '[ "$(cat $G/dxgi.dll)" = D5DXGI -a "$(owned dxgi.dll)" = DLSS5 -a -f $G/reshade-shaders/Shaders/a.fx -a -f $G/REMAKE.ini ]'
check "T6 DX11 ReShade settings back, preset and depth set" 'grep -q "^lumaini" $G/ReShade.ini && grep -q "PresetPath=.\\\\REMAKE.ini" $G/ReShade.ini && grep -q "RESHADE_DEPTH_INPUT_IS_REVERSED=1" $G/ReShade.ini'
check "T6 nvngx_dlssnr note" 'grep -q "DLSS 5 isn.t ready" $T/cli.log'
printf 'enabled=0\r\n' > $G/dlss5-feed.cfg
run --mod-remove DLSS5 --stack DX11
check "T6 removed, Luma's ReShade back" '[ ! -e $G/renodx-dlss5.addon64 -a ! -e $G/reshade-shaders -a ! -e $G/REMAKE.ini -a "$(cat $G/dxgi.dll)" = LUMADXGI ]'
check "T6 edited cfg kept aside" '[ "$(tr -d "\r" < $G/materia/keep/DLSS5/G/dlss5-feed.cfg)" = enabled=0 ]'
run --mod-install DLSS5 --allow-unverified --stack DX11
check "T6 edited cfg back" '[ "$(tr -d "\r" < $G/dlss5-feed.cfg)" = enabled=0 -a ! -e $G/materia/keep/DLSS5 ]'
run --apply --stack DX11
check "T6 apply keeps the edit" '[ "$(tr -d "\r" < $G/dlss5-feed.cfg)" = enabled=0 ]'

echo "== T7 Streamline: nested folders, newer DLSS wins, removal restores Luma's"
mkdir -p $MD/Streamline/sl-2.13/bin/x64; S=$MD/Streamline/sl-2.13/bin/x64
printf SLI > $S/sl.interposer.dll; printf SLC > $S/sl.common.dll; printf SLDLSS > $S/nvngx_dlss.dll; printf NR > $S/nvngx_dlssnr.dll
run --mod-install Streamline --allow-unverified --stack DX11
check "T7 files in" '[ "$(cat $G/sl.interposer.dll)" = SLI -a "$(cat $G/nvngx_dlss.dll)" = SLDLSS -a -f $G/nvngx_dlssnr.dll ]'
check "T7 no dlssnr note now" '! grep -q "DLSS 5 isn.t ready" $T/cli.log'
run --mod-remove Streamline --stack DX11
check "T7 Luma's DLSS back" '[ "$(cat $G/nvngx_dlss.dll)" = LUMADLSS -a ! -e $G/sl.interposer.dll -a ! -e $G/nvngx_dlssnr.dll ]'

echo "== T7b Streamline SDK layout (bin\\x64 beside include, docs, development) and the DLSS-NR folder"
rm -rf $MD/Streamline/sl-2.13
R=$MD/Streamline/streamline-sdk-v2.14.16; mkdir -p $R/bin/x64/development $R/include $R/docs $R/lib/x64
printf SLI2 > $R/bin/x64/sl.interposer.dll; printf SLC2 > $R/bin/x64/sl.common.dll; printf SLDG > $R/bin/x64/nvngx_dlssg.dll
printf DEVI > $R/bin/x64/development/sl.interposer.dll; printf DEVX > $R/bin/x64/development/sl.extra.dll
printf h > $R/include/sl.h; printf l > $R/lib/x64/sl.interposer.lib; printf d > $R/docs/guide.md; printf lic > $R/license.txt
mkdir -p "$MD/DLSS-NR/compat-fp16-310.9.16"; printf PATCHEDNR > "$MD/DLSS-NR/compat-fp16-310.9.16/nvngx_dlssnr.dll"
run --mod-install Streamline --allow-unverified --stack DX11
check "T7b SDK files flat, release builds only" '[ "$(cat $G/sl.interposer.dll)" = SLI2 -a "$(cat $G/nvngx_dlssg.dll)" = SLDG -a ! -e $G/sl.extra.dll -a ! -e $G/bin -a ! -e $G/sl.h -a ! -e $G/sl.interposer.lib ]'
check "T7b DLSS 5 still needs the runtime" 'grep -q "DLSS 5 isn.t ready" $T/cli.log'
run --mod-install DLSS-NR --allow-unverified --stack DX11
check "T7b DLSS-NR in" '[ "$(cat $G/nvngx_dlssnr.dll)" = PATCHEDNR -a "$(owned nvngx_dlssnr.dll)" = DLSS-NR ] && ! grep -q "DLSS 5 isn.t ready" $T/cli.log'
export MATERIA_TEST_NVDRIVER=61088; run --apply --stack DX11
check "T7b DLSS 5 on an older NVIDIA driver: says which one it needs and which one this PC has" 'grep -q "needs NVIDIA driver 616.64 or newer, and this PC has 610.88" $T/cli.log'
export MATERIA_TEST_NVDRIVER=61664; run --apply --stack DX11; unset MATERIA_TEST_NVDRIVER
check "T7b driver 616.64: no driver note" '! grep -q "needs NVIDIA driver" $T/cli.log'
cp $B/fixtures/ngx/nvngx_dlss_2.13.dll $G/sl.interposer.dll; run --apply --stack DX11
check "T7b Streamline 2.13 in the game: DLSS 5 needs 2.14" 'grep -q "needs NVIDIA Streamline 2.14 or newer" $T/cli.log'
cp $B/fixtures/ngx/nvngx_dlss_2.14.dll $G/sl.interposer.dll; run --apply --stack DX11
check "T7b Streamline 2.14: no note" '! grep -q "Streamline 2.14 or newer" $T/cli.log'
printf SLI2 > $G/sl.interposer.dll
run --mod-remove DLSS-NR --stack DX11
run --mod-remove Streamline --stack DX11
check "T7b both out" '[ ! -e $G/nvngx_dlssnr.dll -a ! -e $G/sl.interposer.dll -a ! -e $G/nvngx_dlssg.dll -a "$(cat $G/nvngx_dlss.dll)" = LUMADLSS ]'

echo "== T7c OptiScaler (Nexus 2255 layout) on Luma: own dxgi.dll, ReShade as plug-in, chosen DLSS-NR, no RenoDX add-on"
O=$MD/OptiScaler/DLSS5-NR-FG/End/Binaries/Win64; mkdir -p $O/OptiScaler/LUTs
printf OPTI > $O/dxgi.dll; printf NR310 > $O/OptiScaler/nvngx_dlssnr.dll; printf XESS > $O/OptiScaler/libxess.dll; printf lut > $O/OptiScaler/LUTs/a.cube
printf '[Upscalers]\r\nDx11Upscaler = auto\r\nDx12Upscaler = xess\r\n\r\n[Plugins]\r\nPath = auto\r\nLoadReShade = auto\r\n' > $O/OptiScaler.ini
printf ENG > $MD/OptiScaler/DLSS5-NR-FG/engine.ini
run --mod-install DLSS-NR --allow-unverified --stack DX11
run --mod-install OptiScaler --allow-unverified --stack DX11
check "T7c OptiScaler is the proxy" '[ "$(cat $G/dxgi.dll)" = OPTI -a "$(owned dxgi.dll)" = OptiScaler -a -f $G/OptiScaler/LUTs/a.cube ]'
check "T7c ReShade loads as plug-in" '[ -f $G/ReShade64.dll ] && [ "$(cat $G/ReShade64.dll)" != OPTI ]'
check "T7c ini: DLSS (DX11 via D3D12), FG 2x, LoadReShade, no update check" 'tr -d "\r" < $G/OptiScaler.ini | grep -qx "CheckForUpdate = false" && tr -d "\r" < $G/OptiScaler.ini | grep -qx "Dx11Upscaler = dlss_12" && tr -d "\r" < $G/OptiScaler.ini | grep -qx "InterpolationCount = 1" && tr -d "\r" < $G/OptiScaler.ini | grep -qx "FGOutput = XeFG" && tr -d "\r" < $G/OptiScaler.ini | grep -qx "Dx12Upscaler = dlss" && tr -d "\r" < $G/OptiScaler.ini | grep -qx "LoadReShade = true"'
check "T7c chosen DLSS-NR in OptiScaler folder" '[ "$(cat $G/OptiScaler/nvngx_dlssnr.dll)" = PATCHEDNR -a "$(cat $G/nvngx_dlssnr.dll)" = PATCHEDNR ]'
check "T7c RenoDX add-on out, engine.ini ignored" '[ ! -e $G/renodx-dlss5.addon64 -a ! -e $G/engine.ini ] && grep -q "OptiScaler already gives DLSS 5" $T/cli.log'
run --mod-remove OptiScaler --stack DX11
check "T7c removed: ReShade back as dxgi.dll" '[ -f $G/dxgi.dll -a ! -e $G/ReShade64.dll -a ! -e $G/OptiScaler.ini -a ! -e $G/OptiScaler ] && [ "$(cat $G/dxgi.dll)" != OPTI ]'
check "T7c RenoDX add-on back" '[ -f $G/renodx-dlss5.addon64 ]'
run --mod-remove DLSS-NR --stack DX11

echo "== T7f OptiScaler 0.10 layout: OptiScaler.dll becomes the dxgi.dll proxy, DLSS 5 (NR) turned on"
rm -rf $MD/OptiScaler/*; O=$MD/OptiScaler/OptiScaler-NR-v0.10.3.3; mkdir -p $O/OptiScaler/D3D12_OptiScaler
printf OPTI10 > $O/OptiScaler.dll; printf XESS > $O/OptiScaler/libxess.dll; printf D3D > $O/OptiScaler/D3D12_OptiScaler/D3D12Core.dll; printf '' > "$O/!! EXTRACT ALL FILES TO GAME FOLDER !!"; printf "@echo off" > $O/setup_windows.bat
printf '[DlssNr]\r\nEnabled=auto\r\nRunBeforeSR=auto\r\n\r\n[Upscalers]\r\nDx11Upscaler=auto\r\n' > $O/OptiScaler.ini
run --mod-install DLSS-NR --allow-unverified --stack DX11
run --mod-install OptiScaler --allow-unverified --stack DX11
check "T7f OptiScaler.dll installed as dxgi.dll" '[ "$(cat $G/dxgi.dll)" = OPTI10 -a "$(owned dxgi.dll)" = OptiScaler -a ! -e $G/OptiScaler.dll -a -f $G/OptiScaler/D3D12_OptiScaler/D3D12Core.dll ]'
check "T7f ini: DLSS 5 (NR) on, before upscaling" 'tr -d "\r" < $G/OptiScaler.ini | awk "/^\\[/{p=0} /^\\[DlssNr\\]/{p=1} p" > $T/nr.txt && grep -qx "Enabled = true" $T/nr.txt && grep -qx "RunBeforeSR = true" $T/nr.txt && tr -d "\r" < $G/OptiScaler.ini | grep -qx "Dx11Upscaler = dlss_12"'
run --mod-remove OptiScaler --stack DX11
run --mod-remove DLSS-NR --stack DX11
check "T7f removed" '[ ! -e $G/OptiScaler.ini -a ! -e $G/OptiScaler ] && [ "$(cat $G/dxgi.dll)" != OPTI10 ]'

echo "== T7d DLSS SDK: release nvngx_dlss.dll wins over Luma's, dev build skipped"
mkdir -p $MD/DLSS/DLSS-310.9/lib/Windows_x86_64/rel $MD/DLSS/DLSS-310.9/lib/Windows_x86_64/dev
printf NEWDLSS > $MD/DLSS/DLSS-310.9/lib/Windows_x86_64/rel/nvngx_dlss.dll; printf DEVDLSS > $MD/DLSS/DLSS-310.9/lib/Windows_x86_64/dev/nvngx_dlss.dll
run --mod-install DLSS --allow-unverified --stack DX11
check "T7d newer DLSS in" '[ "$(cat $G/nvngx_dlss.dll)" = NEWDLSS -a "$(owned nvngx_dlss.dll)" = DLSS ]'
run --mod-remove DLSS --stack DX11
check "T7d Luma's DLSS back" '[ "$(cat $G/nvngx_dlss.dll)" = LUMADLSS ]'

echo "== T7e DLSS updates: several versions, the newest wins everywhere"
FX=$B/fixtures/ngx
if [ -f $FX/nvngx_dlss_310.5.dll ]; then
    rm -rf $MD/DLSS/*; mkdir -p $MD/DLSS/310.5 $MD/DLSS/310.6
    cp $FX/nvngx_dlss_310.5.dll $MD/DLSS/310.5/nvngx_dlss.dll; cp $FX/nvngx_dlss_310.6.dll $MD/DLSS/310.6/nvngx_dlss.dll
    cp $FX/nvngx_dlss_310.5.dll $MD/DLSS/310.5/nvngx_dlssg.dll
    run --mod-install DLSS --allow-unverified --stack DX11
    check "T7e newest SR from the DLSS folder" 'cmp -s $G/nvngx_dlss.dll $FX/nvngx_dlss_310.6.dll && cmp -s $G/nvngx_dlssg.dll $FX/nvngx_dlss_310.5.dll'
    run --status
    check "T7e versions shown" 'grep -q "^DLSS in the game: SR 310.6.0 (DLSS), FG 310.5.0 (DLSS)" $T/cli.log && grep "^DLSS:" $T/cli.log | grep -q "SR 310.6.0"'
    mkdir -p $MD/Streamline/old; printf SLI > $MD/Streamline/old/sl.interposer.dll; cp $FX/nvngx_dlss_310.5.dll $MD/Streamline/old/nvngx_dlss.dll
    run --mod-install Streamline --allow-unverified --stack DX11
    check "T7e older Streamline DLSS doesn't replace it" 'cmp -s $G/nvngx_dlss.dll $FX/nvngx_dlss_310.6.dll && [ "$(owned nvngx_dlss.dll)" = DLSS ]'
    run --mod-remove Streamline --stack DX11; rm -rf $MD/Streamline/old
    run --mod-remove DLSS --stack DX11
    check "T7e removed: Luma's back" '[ "$(cat $G/nvngx_dlss.dll)" = LUMADLSS -a ! -e $G/nvngx_dlssg.dll ]'
else echo "SKIP T7e (no fixtures/ngx)"; fi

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

echo "== T9 pak mod"
mkdir -p $MD/FOVPlus/FOV\ Plus; printf pak > "$MD/FOVPlus/FOV Plus/FOVPlus_P.pak"; printf r > "$MD/FOVPlus/FOV Plus/readme.txt"
run --mod-install FOVPlus --allow-unverified --stack DX12
check "T9 pak in ~mods" '[ "$(cat "$PK/FOVPlus_P.pak")" = pak -a ! -e "$PK/readme.txt" ]'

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
check "T10 apply puts Materia's files back" '[ $RC -eq 0 -a -f $G/xinput1_3.dll -a -f $G/d3d12.dll -a -f "$PK/FOVPlus_P.pak" ] && grep -q "Materia" "$E"'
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
run --apply --stack DX11 --set Upscale=4 --set DLSSPreset=1 --set Vignette=1
check "T12b Auto model at Performance = M, Luma vignette 0" 'tr -d "\r" < $G/ReShade.ini | grep -qx "DLSSRenderPreset=13" && tr -d "\r" < $G/ReShade.ini | grep -qx "FXVignette=0" && tr -d "\r" < $G/ReShade.ini | grep -qx "\[Luma\]"'
check "T12b vignette cvar" 'grep -q "ShowFlag.Vignette 0" $G/ff7_cvars_dx11.txt && grep -q "ShowFlag.Vignette 0" $G/ff7_cvars_dx12.txt'
run --apply --stack DX11 --set Upscale=5 --set DLSSPreset=1 --set Vignette=0
check "T12b Auto at Ultra Performance = L, vignette back to Luma's" 'tr -d "\r" < $G/ReShade.ini | grep -qx "DLSSRenderPreset=12" && ! grep -q "FXVignette" $G/ReShade.ini && ! grep -q "ShowFlag.Vignette" $G/ff7_cvars_dx11.txt'
run --apply --stack DX11 --set Upscale=2 --set DLSSPreset=3
check "T12b fixed model M" 'tr -d "\r" < $G/ReShade.ini | grep -qx "DLSSRenderPreset=13"'
run --apply --stack DX12 --set DLSSPreset=0
check "T12b DX11 profile updated while DX12 is in use" '[ ! -e $G/ReShade.ini -o "$(owned dxgi.dll)" != Luma ] && tr -d "\r" < $G/materia/reshade/DX11/ReShade.ini | grep -qx "DLSSRenderPreset=0"'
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
check "T15 loader, mods and settings gone" '[ "$(cat $G/xinput1_3.dll)" = xxFFVIIHookxx -a ! -e $G/version.dll -a ! -e $G/d3d12.dll -a ! -e $G/renodx-ff7remake.addon64 -a ! -e $G/ff7r_loader.ini -a ! -e $G/ff7_cvars_dx12.txt -a ! -e $G/materia/installed.txt ]'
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
LL="$LIB/Luma-Final_Fantasy_VII_Remake (1)"; mkdir -p "$LL/Luma"
printf luma2 > "$LL/Luma-Final Fantasy VII Remake.addon"; printf LUMADXGI2 > "$LL/dxgi.dll"; printf LUMADLSS2 > "$LL/nvngx_dlss.dll"; printf h > "$LL/Luma/a.hlsl"
SDK="$LIB/DLSS_SDK_310.9.16"; mkdir -p "$SDK/lib/Windows_x86_64/rel" "$SDK/lib/Windows_x86_64/dev" "$SDK/lib/Windows_x86_64/x64" "$SDK/include" "$SDK/tools"
printf SR2 > "$SDK/lib/Windows_x86_64/rel/nvngx_dlss.dll"; printf FG2 > "$SDK/lib/Windows_x86_64/rel/nvngx_dlssg.dll"; printf RR2 > "$SDK/lib/Windows_x86_64/rel/nvngx_dlssd.dll"
printf DEV > "$SDK/lib/Windows_x86_64/dev/nvngx_dlss.dll"; printf lib > "$SDK/lib/Windows_x86_64/x64/nvsdk_ngx_d.lib"; printf h > "$SDK/include/nvsdk_ngx.h"
printf reg > "$SDK/tools/ngx_driver_onscreenindicator.reg"
mkdir -p "$LIB/reshade 6.8"; printf RS > "$LIB/reshade 6.8/ReShade64.dll"
runw "$G2W" --mods-dir "$LW" --status
check "T17 folder remembered" 'tr -d "\r" < $M/Data/Materia.ini | grep -q "^Mods=.*My Mods"'
check "T17 a folder per mod made there too" '[ -d "$LIB/Luma" -a -d "$LIB/Async" ]'
check "T17 Luma found by its files" 'grep "^Luma:" $T/cli.log | grep -q "in Mods.Luma-Final_Fantasy_VII_Remake (1)"'
check "T17 DLSS SDK and ReShade found" 'grep "^DLSS:" $T/cli.log | grep -q "in Mods.DLSS_SDK_310.9.16" && grep "^ReShade:" $T/cli.log | grep -q "in Mods.reshade 6.8"'
check "T17 SDK extras not reported" '! grep "^DLSS:" $T/cli.log | grep -q "left out"'
runw "$G2W" --mod-install DLSS --allow-unverified --stack DX11
check "T17 SR and FG from rel, no RR, no dev build" '[ "$(cat $G2/nvngx_dlss.dll)" = SR2 -a "$(cat $G2/nvngx_dlssg.dll)" = FG2 -a ! -e $G2/nvngx_dlssd.dll ]'
runw "$G2W" --status
check "T17 installed files are trusted now" 'grep -q "^DLSS: Trusted by you" $T/cli.log'
runw "$G2W" --mod-remove DLSS --stack DX11
runw "$G2W" --mod-install DLSS --stack DX11
check "T17 trusted files install without asking" '[ $RC -eq 0 -a "$(cat $G2/nvngx_dlss.dll)" = SR2 ]'
runw "$G2W" --mod-remove DLSS --stack DX11
printf 'version https://git-lfs.github.com/spec/v1\noid sha256:abc\nsize 1\n' > "$SDK/lib/Windows_x86_64/rel/nvngx_dlss.dll"
runw "$G2W" --status
check "T17 Git LFS placeholder flagged" 'grep "^DLSS:" $T/cli.log | grep -q "Git LFS placeholder"'
rm -rf "$SDK"; SO="$LIB/DLSS 310.9.16 (sorted)"; mkdir -p "$SO/SR" "$SO/RR" "$SO/FG" "$LIB/DLSS-arm/lib/Windows_arm64/rel"
printf SR3 > "$SO/SR/nvngx_dlss.dll"; printf RR3 > "$SO/RR/nvngx_dlssd.dll"; printf FG3 > "$SO/FG/nvngx_dlssg.dll"; printf v > "$SO/versions.txt"
runw "$G2W" --mod-install DLSS --allow-unverified --stack DX11
check "T17 DLSS Sorter layout: SR and FG, no RR" '[ "$(cat $G2/nvngx_dlss.dll)" = SR3 -a "$(cat $G2/nvngx_dlssg.dll)" = FG3 -a ! -e $G2/nvngx_dlssd.dll ]'
runw "$G2W" --mod-remove DLSS --stack DX11
rm -rf "$SO"; mkdir -p "$LIB/DLSS-arm/lib/Windows_x86_64/rel"; printf ARM > "$LIB/DLSS-arm/lib/Windows_arm64/rel/nvngx_dlss.dll"; printf X64 > "$LIB/DLSS-arm/lib/Windows_x86_64/rel/nvngx_dlss.dll"
runw "$G2W" --mod-install DLSS --allow-unverified --stack DX11
check "T17 ARM build skipped" '[ "$(cat $G2/nvngx_dlss.dll)" = X64 ]'
runw "$G2W" --mod-remove DLSS --stack DX11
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
LIB2="$T/Mod Library"; SO2="$LIB2/DLSS 310.9.16 (sorted)"; mkdir -p "$SO2/SR" "$SO2/RR" "$SO2/FG"
printf SR4 > "$SO2/SR/nvngx_dlss.dll"; printf RR4 > "$SO2/RR/nvngx_dlssd.dll"; printf FG4 > "$SO2/FG/nvngx_dlssg.dll"; printf v > "$SO2/versions.txt"
runw "$G2W" --mods-dir "$("$WINE" winepath -w "$LIB2" | tr -d '\r')" --mod-install DLSS --allow-unverified --stack DX11
runw "$G2W" --apply --stack DX11 --save-preset "Shared one" --settings-copy appdata
check "T21 sorted DLSS installed from the library" '[ $RC -eq 0 -a "$(cat $G2/nvngx_dlss.dll)" = SR4 -a "$(cat $G2/nvngx_dlssg.dll)" = FG4 ]'
check "T21 settings copy written" 'grep -q "^settings copy: .*settings copy" $T/cli.log && tr -d "\r" < "$SC/Materia.ini" | grep -q "^Mods=.*Mod Library" && grep -q "^Game=" "$SC/Materia.ini" && [ -f "$SC/ff7r_loader.ini" ]'
check "T21 nothing written outside the folder otherwise" '[ ! -e $T/shared/Materia.ini ]'
M3="$T/Materia 4.4 (new download)"; mkdir -p "$M3"; cp $M/Materia.exe $M/version.dll "$M3/"
m3(){ ( cd "$M3" && timeout 120 "$WINE" "$M3/Materia.exe" --docs "$DW" "$@" ); RC=$?; tr -d '\r' < "$M3/materia_cli.log" > $T/cli.log; }
m3 --restore-from "$SCW" --status
check "T21 new copy finds the game without --dir" '[ $RC -eq 0 ] && grep -q "^restored from:" $T/cli.log'
check "T21 new copy uses the restored Mods folder" 'grep -q "^Mods folder: .*Mod Library" $T/cli.log && [ ! -e "$M3/Mods" ]'
check "T21 new copy trusts the same files" 'grep -q "^DLSS: Trusted by you" $T/cli.log'
m3 --mod-remove DLSS --stack DX11; m3 --mod-install DLSS --stack DX11
check "T21 new copy reinstalls without asking" '[ $RC -eq 0 -a "$(cat $G2/nvngx_dlss.dll)" = SR4 ]'
m3 --delete-preset "Shared one"
check "T21 new copy sees saved presets" 'grep -q "^delete-preset: OK" $T/cli.log'
m3 --mod-remove DLSS --stack DX11; m3 --mods-dir "" --status
check "T21 changes mirrored to the copy" '! tr -d "\r" < "$SC/Materia.ini" | grep -q "^Mods=" && ! grep -q "Shared one" "$SC/Materia.ini"'

echo "== T22 move the Mods folder, portable copies, scale pins r.ScreenPercentage"
M4="$T/Materia portable"; mkdir -p "$M4/Mods/Luma" "$M4/Mods/Async"; cp $M/Materia.exe $M/version.dll "$M4/"; printf X > "$M4/Mods/Luma/note.txt"
printf '[Materia]\r\nSettings=Portable\r\n' > "$M4/Materia.ini"          # 4.7 layout: Materia.ini next to the exe
m4(){ ( cd "$M4" && timeout 120 "$WINE" "$M4/Materia.exe" --docs "$DW" "$@" ); RC=$?; tr -d '\r' < "$M4/materia_cli.log" > $T/cli.log; }
NEWM="$T/Moved Mods"
m4 --dir "$G2W" --move-mods "$("$WINE" winepath -w "$NEWM" | tr -d '\r')"
check "T22 downloads and empty mod folders moved" '[ -f "$NEWM/Luma/note.txt" -a -d "$NEWM/Async" -a ! -e "$M4/Mods/Luma" ]'
check "T22 moved folder in use" 'grep -q "^Mods folder: .*Moved Mods" $T/cli.log && tr -d "\r" < "$M4/Data/Materia.ini" | grep -q "^Mods=.*Moved Mods" && [ ! -e "$M4/Materia.ini" ]'
check "T22 no shared settings written" '[ ! -e $T/shared/Materia.ini ]'
runw "$G2W" --apply --stack DX11 --set Upscale=3
check "T22 fixed DLSS scale pins r.ScreenPercentage 100" 'grep -q "r.DynamicRes.MinScreenPercentage 58" $G2/ff7_cvars_dx11.txt && grep -A1 "CPUBoundScreenPercentage 58" $G2/ff7_cvars_dx11.txt | grep -q "r.ScreenPercentage 100"'

echo "== T23 DLSS folder outside Mods, upload pacing, DLSS indicator"
DF="$T/DLSS Sorter out"; mkdir -p "$DF/SR" "$DF/RR" "$DF/FG"
printf SR5 > "$DF/SR/nvngx_dlss.dll"; printf RR5 > "$DF/RR/nvngx_dlssd.dll"; printf FG5 > "$DF/FG/nvngx_dlssg.dll"; printf v > "$DF/versions.txt"
runw "$G2W" --dlss-dir "$("$WINE" winepath -w "$DF" | tr -d '\r')" --mod-install DLSS --allow-unverified --stack DX11
check "T23 DLSS from its own folder" '[ $RC -eq 0 -a "$(cat $G2/nvngx_dlss.dll)" = SR5 -a "$(cat $G2/nvngx_dlssg.dll)" = FG5 -a ! -e $G2/nvngx_dlssd.dll ]'
check "T23 folder mirrored to the settings copy" 'tr -d "\r" < "$SC/Materia.ini" | grep -q "^DLSS=.*DLSS Sorter out"'
m3 --restore-from "$SCW" --status
check "T23 new copy finds it" 'grep -q "^DLSS folder: .*DLSS Sorter out" $T/cli.log && grep "^DLSS:" $T/cli.log | grep -q "DLSS Sorter out"'
runw "$G2W" --mod-remove DLSS --stack DX11; runw "$G2W" --dlss-dir "" --status
check "T23 DLSS folder cleared" '! grep -q "^DLSS folder:" $T/cli.log'
runw "$G2W" --apply --stack DX11 --set UploadPacing=2
check "T23 upload pacing Strong" 'grep -q "r.Streaming.AmortizeCPUToGPUCopy 1" $G2/ff7_cvars_dx11.txt && grep -q "r.Streaming.NumStaticComponentsProcessedPerFrame 3" $G2/ff7_cvars_dx11.txt'
"$WINE" reg add 'HKLM\SOFTWARE\NVIDIA Corporation\Global\NGXCore' /f >/dev/null 2>&1
( cd $M && timeout 60 "$WINE" "$M/Materia.exe" --dlss-indicator on ); IR=$?
check "T23 DLSS indicator on" '[ $IR -eq 0 ] && "$WINE" reg query "HKLM\SOFTWARE\NVIDIA Corporation\Global\NGXCore" /v ShowDlssIndicator 2>/dev/null | tr -d "\r" | grep -qi "0x400"'
( cd $M && timeout 60 "$WINE" "$M/Materia.exe" --dlss-indicator off )
check "T23 DLSS indicator off" '"$WINE" reg query "HKLM\SOFTWARE\NVIDIA Corporation\Global\NGXCore" /v ShowDlssIndicator 2>/dev/null | tr -d "\r" | grep -qi "0x0"'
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
INI_BEFORE=$(md5sum < $M/Data/Materia.ini); printf keep > $MD/Luma/keep.txt
latest $U 9.9.9 Materia-9.9.9-portable.zip $SHA
run --install-update --update-base $B1
check "T26 install started the new copy" '[ $RC -eq 0 ] && grep -q "^install-update: OK, started 9.9.9" $T/cli.log'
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
M6="$T/Materia keep"; mkdir -p "$M6"; cp $M/Materia.exe $M/version.dll "$M6/"; printf r > "$M6/Materia README.txt"
SC6="$T/copy6"; export MATERIA_SETTINGS_COPY="$("$WINE" winepath -w "$SC6" | tr -d '\r')"
m6(){ ( cd "$M6" && timeout 120 "$WINE" "$M6/Materia.exe" --docs "$DW" "$@" ); RC=$?; tr -d '\r' < "$M6/materia_cli.log" > $T/cli.log; }
m6 --dir "$G4W" --apply --stack DX11 --save-preset "Keep me"
printf '[Materia]\r\nGame=x\r\n' > $T/shared/Materia.ini
m6 --dir "$G4W" --uninstall keep
check "T28 keep: game cleaned" '[ $RC -eq 0 ] && grep -q "^full-uninstall: OK" $T/cli.log && [ ! -e $G4/ff7r_loader.ini -a ! -e $G4/xinput1_3.dll ]'
check "T28 keep: settings saved outside" 'grep -q "Keep me" "$SC6/Materia.ini" && [ -f "$SC6/ff7r_loader.ini" ]'
check "T28 keep: own files and old shared settings gone" '[ ! -e "$M6/Data" -a ! -e "$M6/version.dll" -a ! -e "$M6/Materia README.txt" -a ! -e "$M6/Mods" -a ! -e $T/shared/Materia.ini ]'
M7="$T/Materia delete"; mkdir -p "$M7"; cp $M/Materia.exe $M/version.dll "$M7/"; printf keep > "$T/unrelated.txt"
m7(){ ( cd "$M7" && timeout 120 "$WINE" "$M7/Materia.exe" --docs "$DW" "$@" ); RC=$?; tr -d '\r' < "$M7/materia_cli.log" > $T/cli.log; }
m7 --restore-from "$MATERIA_SETTINGS_COPY" --apply --stack DX11
check "T28 a new copy restores the kept settings" '[ $RC -eq 0 ] && grep -q "Keep me" "$M7/Data/Materia.ini" && [ -f $G4/ff7r_loader.ini ]'
m7 --uninstall delete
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

echo "== T29 OptiScaler 0.10 ini as shipped: frame generation input, key spelling, sections with the same keys, no final line end"
fresh t29; mx --apply
L="$MX/Mods/Luma"; printf luma > "$L/Luma-Final Fantasy VII Remake.addon"; printf LUMADXGI > "$L/dxgi.dll"
O="$MX/Mods/OptiScaler"; mkdir -p "$O/OptiScaler"; printf OPTI10 > "$O/OptiScaler.dll"; printf OLD077 > "$O/dxgi.dll"; printf XESS > "$O/OptiScaler/libxess.dll"
printf '%s\r\n' '[Upscalers]' '; dlss (native DX11), dlss_12 (DX12 bridge for DLSS with NR) - Default (auto) is fsr22' 'Dx11Upscaler=auto' 'Dx12Upscaler=auto' '' \
    '[FrameGen]' '; true or false - Default (auto) is false' 'Enabled=auto' '; nofg, dlssg, upscaler - Default (auto) is nofg' 'FGInput=auto' 'FGOutput=auto' '' \
    '[XeFG]' 'InterpolationCount=auto' '' '[FlipMeter]' 'InterpolationCount=auto' '' \
    '[DLSS]' 'Enabled=auto' 'RenderPresetOverride=auto' 'RenderPresetForAll=auto' '' '[DLSSD]' 'RenderPresetOverride=auto' 'RenderPresetForAll=auto' '' \
    '[Plugins]' 'Path=auto' 'LoadReshade=auto' '' '[Hotfix]' 'CheckForUpdate=auto' '' \
    '[DlssNr]' 'SkinProtection=false' '; For native Vulkan, set Enabled=true under [DlssNr] before starting the game.' 'Enabled=auto' 'RunBeforeSR=auto' > "$O/OptiScaler.ini"
printf 'Preset=auto' >> "$O/OptiScaler.ini"                               # the last line has no line end
mx --mod-install Luma --allow-unverified --stack DX11
mx --mod-install OptiScaler --allow-unverified --stack DX11
I="$GX/OptiScaler.ini"
check "T29 installed; OptiScaler.dll wins over an older pack's dxgi.dll beside it" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = OPTI10 ]'
check "T29 frame generation 2x: on, input upscaler, output XeFG" 'inisec "$I" FrameGen > $T/s.txt && grep -qx "Enabled = true" $T/s.txt && grep -qx "FGInput = upscaler" $T/s.txt && grep -qx "FGOutput = XeFG" $T/s.txt'
check "T29 multiplier only in [XeFG]" '[ "$(inisec "$I" XeFG)" = "InterpolationCount = 1" ] && inisec "$I" FlipMeter | grep -qx "InterpolationCount=auto"'
check "T29 LoadReshade set once, whatever its spelling" '[ "$(inisec "$I" Plugins | grep -ci "^loadreshade")" = 1 ] && inisec "$I" Plugins | grep -qix "LoadReShade = true"'
check "T29 DLSS model in [DLSS], not [DLSSD]" 'inisec "$I" DLSS | grep -qx "RenderPresetOverride = true" && inisec "$I" DLSSD | grep -qx "RenderPresetOverride=auto" && inisec "$I" DLSSD | grep -qx "RenderPresetForAll=auto"'
check "T29 DLSS 5 on in [DlssNr]; the last line stays whole" 'inisec "$I" DlssNr > $T/s.txt && grep -qx "Enabled = true" $T/s.txt && grep -qx "RunBeforeSR = true" $T/s.txt && grep -qx "SkinProtection=false" $T/s.txt && grep -qx "Preset=auto" $T/s.txt'
check "T29 no update check, DX11 bridge" 'inisec "$I" Hotfix | grep -qx "CheckForUpdate = false" && inisec "$I" Upscalers | grep -qx "Dx11Upscaler = dlss_12"'

echo "== T30 OptiScaler.ini saved from its overlay: Materia's settings still reach it, the user's values stay"
tr -d '\r' < "$I" | sed 's/^Enabled = true$/Enabled = false/; s/^Preset=auto$/Preset=2/' > $T/o.ini; printf '\n[Menu]\nScale = 1.5\n' >> $T/o.ini; sed 's/$/\r/' $T/o.ini > "$I"
mx --apply --stack DX11 --set OptiFG=2
check "T30 frame generation 3x reaches the edited file" '[ $RC -eq 0 ] && [ "$(inisec "$I" XeFG)" = "InterpolationCount = 2" ] && inisec "$I" FrameGen | grep -qx "Enabled = true"'
check "T30 the user's values stay (DLSS 5 off, preset, menu scale)" 'inisec "$I" DlssNr > $T/s.txt && grep -qx "Enabled = false" $T/s.txt && grep -qx "Preset=2" $T/s.txt && inisec "$I" Menu | grep -qx "Scale = 1.5"'
mx --apply --stack DX11 --set OptiFG=0
check "T30 frame generation off reaches it" 'inisec "$I" FrameGen | grep -qx "Enabled = false"'
mx --mod-remove Luma --stack DX11
check "T30 no ReShade left to load: LoadReshade back to the pack's value" 'inisec "$I" Plugins | grep -qix "LoadReShade = auto" && inisec "$I" Menu | grep -qx "Scale = 1.5"'
mx --mod-remove OptiScaler --stack DX11; mx --mod-install OptiScaler --stack DX11
check "T30 remove and install again: the user's file comes back with Materia's keys" '[ $RC -eq 0 ] && inisec "$I" Menu | grep -qx "Scale = 1.5" && inisec "$I" Upscalers | grep -qx "Dx11Upscaler = dlss_12"'

echo "== T31 a download that changed after Install is not installed until it is trusted again"
fresh t31; mx --apply
L="$MX/Mods/Luma"; printf luma > "$L/Luma-Final Fantasy VII Remake.addon"; printf LUMADXGI > "$L/dxgi.dll"
mx --mod-install Luma --allow-unverified --stack DX11
sleep 1; printf CHANGEDDXGI > "$L/dxgi.dll"
mx --apply --stack DX11
check "T31 Apply keeps the installed file and says why" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMADXGI ] && grep -q "Not updated yet (unverified files): Luma" $T/cli.log && [ -f "$GX/Luma-Final Fantasy VII Remake.addon" ]'
mx --status
check "T31 still listed as installed, files unverified" 'grep -q "^Luma: Unverified: dxgi.dll | Installed" $T/cli.log'
mx --apply --stack DX11 --allow-unverified
check "T31 trusted: the new file goes in" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = CHANGEDDXGI ] && ! grep -q "unverified files" $T/cli.log'
mx --apply --stack DX11
check "T31 not asked again for the same file" '[ "$(cat "$GX/dxgi.dll")" = CHANGEDDXGI ] && ! grep -q "unverified files" $T/cli.log'
fresh t31b; mx --apply
L="$MX/Mods/Luma"; printf luma > "$L/Luma-Final Fantasy VII Remake.addon"; printf LUMADXGI > "$L/dxgi.dll"; printf reno > "$MX/Mods/RenoDX/renodx-ff7remake.addon64"
mx --mod-install RenoDX --allow-unverified --stack DX12
check "T31 ReShade is not borrowed from a mod nobody checked" '[ $RC -eq 0 -a ! -e "$GX/dxgi.dll" -a -f "$GX/renodx-ff7remake.addon64" ] && grep -q "Not updated yet (unverified files): Luma" $T/cli.log'
mx --apply --stack DX12 --allow-unverified
check "T31 trusted: borrowed" '[ "$(cat "$GX/dxgi.dll")" = LUMADXGI ]'
mx --status
check "T31 only the borrowed file was trusted, not the rest of that mod" 'grep -q "^Luma: Unverified: Luma-Final Fantasy VII Remake.addon" $T/cli.log'
sleep 1; printf NEWERDXGI > "$L/dxgi.dll"
mx --apply --stack DX12
check "T31 the borrowed copy changes later: the installed ReShade stays for RenoDX" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMADXGI -a -f "$GX/renodx-ff7remake.addon64" ] && grep -q "Not updated yet (unverified files): Luma" $T/cli.log && ! grep -q "needs ReShade" $T/cli.log'

echo "== T33 a held download leaves every other mod, and its own installed build, as they are"
fresh t33; mx --apply
L="$MX/Mods/Luma"; printf luma > "$L/Luma-Final Fantasy VII Remake.addon"; printf LUMADXGI > "$L/dxgi.dll"; printf RSDXGI > "$MX/Mods/ReShade/dxgi.dll"
mx --mod-install Luma --allow-unverified --stack DX11; mx --mod-install ReShade --allow-unverified --stack DX11
check "T33 set up: the ReShade mod's copy is the one installed" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = RSDXGI ]'
sleep 1; printf luma2 > "$L/Luma-Final Fantasy VII Remake.addon"; printf extra > "$L/New-in-this-build.addon"
mx --apply --stack DX11
check "T33 Luma held: its old add-on and the ReShade that loads it stay" '[ $RC -eq 0 -a "$(cat "$GX/Luma-Final Fantasy VII Remake.addon")" = luma -a "$(cat "$GX/dxgi.dll")" = RSDXGI ] && grep -q "Not updated yet (unverified files): Luma" $T/cli.log'
sleep 1; printf RSNEWER > "$MX/Mods/ReShade/dxgi.dll"
mx --apply --stack DX11
check "T33 ReShade held: not swapped for another mod's copy" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = RSDXGI ] && grep -q "Not updated yet (unverified files): .*ReShade" $T/cli.log'
mx --apply --stack DX11 --allow-unverified
check "T33 trusted: both new builds go in" '[ $RC -eq 0 -a "$(cat "$GX/Luma-Final Fantasy VII Remake.addon")" = luma2 -a "$(cat "$GX/dxgi.dll")" = RSNEWER ] && ! grep -q "unverified files" $T/cli.log'
mx --mod-remove Luma --stack DX11; mx --mod-remove ReShade --stack DX11
check "T33 removed clean" '[ ! -e "$GX/dxgi.dll" -a ! -e "$GX/Luma-Final Fantasy VII Remake.addon" ]'
fresh t33b; mx --apply
L="$MX/Mods/Luma"; printf luma > "$L/Luma-Final Fantasy VII Remake.addon"; printf LUMADXGI > "$L/dxgi.dll"
O="$MX/Mods/OptiScaler"; printf OPTI10 > "$O/OptiScaler.dll"; printf '[Upscalers]\nDx11Upscaler=auto\n\n[FrameGen]\nFGInput=auto\n' > "$O/OptiScaler.ini"
mx --mod-install Luma --allow-unverified --stack DX11; mx --mod-install OptiScaler --allow-unverified --stack DX11
check "T33 set up: OptiScaler in front, ReShade loaded by it" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = OPTI10 -a "$(cat "$GX/ReShade64.dll")" = LUMADXGI ]'
check "T33 an ini with plain line ends keeps them" '! grep -q "$(printf "\r")" "$GX/OptiScaler.ini" && grep -qx "FGInput = upscaler" "$GX/OptiScaler.ini"'
sleep 1; printf OPTI11 > "$O/OptiScaler.dll"
mx --apply --stack DX11
check "T33 OptiScaler held: its installed build and route stay" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = OPTI10 -a "$(cat "$GX/ReShade64.dll")" = LUMADXGI ] && grep -q "Not updated yet (unverified files): OptiScaler" $T/cli.log'
printf '\n[Menu]\nScale = 2\n' >> "$GX/OptiScaler.ini"; rm -rf "$GX/materia/gen"; printf x > "$GX/materia/gen"
mx --apply --stack DX11 --allow-unverified
check "T33 generated ini can't be written: the user's file keeps Materia's values" '[ "$(cat "$GX/dxgi.dll")" = OPTI11 ] && grep -qx "Dx11Upscaler = dlss_12" "$GX/OptiScaler.ini" && grep -qx "Scale = 2" "$GX/OptiScaler.ini"'

echo "== T32 uninstall never deletes through a folder link (junction or symlink)"
fresh t32; mx --apply
OUT="$T/t32/outside"; mkdir -p "$OUT/sub" "$OUT/empty/deeper"; printf precious > "$OUT/sub/keep.txt"
ln -s "$OUT" "$MX/Data/linked"; ln -s "$OUT/empty" "$MX/Mods/DLSS/linked"
export MATERIA_SETTINGS_COPY="$("$WINE" winepath -w "$T/t32/copy" | tr -d '\r')"
mx --uninstall delete
# Windows removes the link itself; Wine can't remove a symlink that way, so there the link (and the folder holding it) stays.
check "T32 uninstalled: no file of Materia's left" '[ $RC -eq 0 ] && grep -q "^full-uninstall: OK" $T/cli.log && [ -z "$(find "$MX/Data" "$MX/Mods" -type f 2>/dev/null)" -a ! -e "$MX/Mods/Luma" -a ! -e "$GX/materia" ]'
check "T32 files behind the links are untouched" '[ "$(cat "$OUT/sub/keep.txt")" = precious -a -d "$OUT/empty/deeper" ]'
unset MATERIA_SETTINGS_COPY

echo "== T34 a run that stops in the middle of an install loses no original file"
fresh t34; mx --apply
printf ORIGINAL > "$GX/dxgi.dll"
L="$MX/Mods/Luma"; printf luma > "$L/Luma-Final Fantasy VII Remake.addon"; printf LUMADXGI > "$L/dxgi.dll"
export MATERIA_TEST_STOP=after-backup                                    # ends the run right after the original is moved aside
mx --mod-install Luma --allow-unverified --stack DX11
unset MATERIA_TEST_STOP
check "T34 stopped half way: the original is on record" '[ $RC -eq 99 -a ! -e "$GX/dxgi.dll" ] && tr -d "\r" < "$GX/materia/installed.txt" | grep -q "^B.G.dxgi.dll" && [ ! -e "$GX/materia/installed.txt.tmp" ]'
mx --apply --stack DX11
check "T34 the next Apply finishes the install" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMADXGI ]'
mx --mod-remove Luma --stack DX11
check "T34 Remove puts the original back" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = ORIGINAL ] && [ -z "$(find "$GX/materia/backup" -type f 2>/dev/null)" ]'
printf ORIGINAL2 > "$GX/Luma-Final Fantasy VII Remake.addon"
export MATERIA_TEST_STOP=after-backup; mx --mod-install Luma --stack DX11; unset MATERIA_TEST_STOP
mx --mod-remove Luma --stack DX11
check "T34 stopped, then the mod turned off: the original still goes back" '[ "$(cat "$GX/dxgi.dll")" = ORIGINAL -a "$(cat "$GX/Luma-Final Fantasy VII Remake.addon")" = ORIGINAL2 ]'

echo "== T35 settings of a ReShade the user had before Materia come back on Remove and on Uninstall"
fresh t35; mx --apply
printf '[GENERAL]\r\nPresetPath=.\\Mine.ini\r\n[INPUT]\r\nKeyOverlay=36,0,0,0\r\n' > "$GX/ReShade.ini"; cp "$GX/ReShade.ini" $T/own-reshade.ini
printf MYPRESET > "$GX/ReShadePreset.ini"; printf OWNDXGI > "$GX/dxgi.dll"
L="$MX/Mods/Luma"; printf luma > "$L/Luma-Final Fantasy VII Remake.addon"; printf LUMADXGI > "$L/dxgi.dll"
mx --mod-install Luma --allow-unverified --stack DX11
check "T35 Luma's ReShade starts from the user's settings" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMADXGI ] && grep -q "KeyOverlay=36,0,0,0" "$GX/ReShade.ini"'
printf '\r\n[Luma]\r\nChangedWhileMateria=1\r\n' >> "$GX/ReShade.ini"
mx --apply --stack DX12
check "T35 other mode without ReShade: the user's ReShade and settings are back" 'cmp -s "$GX/ReShade.ini" $T/own-reshade.ini && [ "$(cat "$GX/ReShadePreset.ini")" = MYPRESET -a "$(cat "$GX/dxgi.dll")" = OWNDXGI ]'
mx --apply --stack DX11
check "T35 back to DX11: Materia's profile again" 'grep -q "ChangedWhileMateria=1" "$GX/ReShade.ini" && [ "$(cat "$GX/dxgi.dll")" = LUMADXGI ]'
export MATERIA_SETTINGS_COPY="$("$WINE" winepath -w "$T/t35/copy" | tr -d '\r')"
mx --uninstall delete
check "T35 Uninstall: the user's ReShade settings are back, untouched" '[ $RC -eq 0 ] && cmp -s "$GX/ReShade.ini" $T/own-reshade.ini && [ "$(cat "$GX/ReShadePreset.ini")" = MYPRESET -a "$(cat "$GX/dxgi.dll")" = OWNDXGI -a ! -e "$GX/materia" ]'
unset MATERIA_SETTINGS_COPY

echo "== T36 OptiScaler waits in DX12: nothing there gives it an upscaler to work on"
fresh t36; mx --apply
L="$MX/Mods/Luma"; printf luma > "$L/Luma-Final Fantasy VII Remake.addon"; printf LUMADXGI > "$L/dxgi.dll"
O="$MX/Mods/OptiScaler"; printf OPTI10 > "$O/OptiScaler.dll"; printf '[Upscalers]\r\nDx11Upscaler=auto\r\n' > "$O/OptiScaler.ini"
printf reno > "$MX/Mods/RenoDX/renodx-ff7remake.addon64"
mx --mod-install Luma --allow-unverified --stack DX11; mx --mod-install OptiScaler --allow-unverified --stack DX11; mx --mod-install RenoDX --allow-unverified --stack DX11
check "T36 DX11: OptiScaler in front" '[ "$(cat "$GX/dxgi.dll")" = OPTI10 -a -f "$GX/OptiScaler.ini" ]'
mx --apply --stack DX12
check "T36 DX12: OptiScaler out, RenoDX with plain ReShade" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMADXGI -a ! -e "$GX/OptiScaler.ini" -a ! -e "$GX/ReShade64.dll" -a -f "$GX/renodx-ff7remake.addon64" ]'
mx --status
check "T36 DX12: listed as waiting for its mode" 'grep -q "^OptiScaler: .*DX11" $T/cli.log'
mx --apply --stack DX11
check "T36 back in DX11: OptiScaler in again" '[ "$(cat "$GX/dxgi.dll")" = OPTI10 -a "$(cat "$GX/ReShade64.dll")" = LUMADXGI ]'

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
mkdir -p "$MX/Mods/Streamline"; printf SLX > "$MX/Mods/Streamline/sl.interposer.dll"
mx --status
check "T38 recognized as Luma, not another mod" 'grep -q "^Luma: Unverified: " $T/cli.log && ! grep -q "^Luma: Wrong folder" $T/cli.log'
mx --mod-install Luma --allow-unverified --stack DX11
check "T38 its own dxgi.dll and Luma\\Bin files in place" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMA3DXGI -a "$(cat "$GX/Luma/Bin/DXC/dxcompiler.dll")" = DXC -a -f "$GX/Luma/Shaders/a.hlsl" ]'
check "T38 listed as Luma's, no ReShade profile" '[ "$(gowned dxgi.dll)" = Luma ] && ! tr -d "\r" < $GX/materia/installed.txt | grep -q "^R"'
mx --apply --stack DX11
check "T38 Apply writes no ReShade.ini for it, mode DX11" '[ $RC -eq 0 -a ! -e "$GX/ReShade.ini" -a "$(gmode)" = DX11 ]'
printf '[Luma.SuperResolution]\r\nProvider = "Auto"\r\nDlssPreset = "L"\r\n\r\n[Game.PostProcessing]\r\nFXBloom = 50\r\nFXRCAS = 33\r\n' > "$GX/Luma.toml"   # as Luma writes it
mx --apply --stack DX11 --set Bloom=1 --set Vignette=1 --set MotionBlur=2 --set DLSSPreset=3
lt(){ tr -d '\r' < "$GX/Luma.toml" | grep -c "^$1\$"; }
check "T38 Materia's settings win over Luma 3.x: cvars written, Luma.toml set, its other keys kept" '[ $RC -eq 0 ] && grep -q "r.BloomQuality 0" $GX/ff7_cvars_dx11.txt && grep -q "ShowFlag.Vignette 0" $GX/ff7_cvars_dx11.txt && [ "$(lt "FXBloom = 0")" = 1 -a "$(lt "FXVignette = 0")" = 1 -a "$(lt "DlssPreset = \"M\"")" = 1 -a "$(lt "FXRCAS = 33")" = 1 -a "$(lt "Provider = \"Auto\"")" = 1 -a ! -e "$GX/ReShade.ini" ]'
mx --apply --stack DX11 --set Bloom=0 --set Vignette=0 --set DLSSPreset=0
check "T38 Game default and DLL default: Luma's own defaults again" '[ $RC -eq 0 ] && ! grep -q "FXBloom\|FXVignette\|DlssPreset" "$GX/Luma.toml" && [ "$(lt "FXRCAS = 33")" = 1 ]'
rm -f "$GX/Luma.toml"
mx --apply --stack DX12 --set Bloom=1 --set Vignette=1
check "T38 DX12 mode: Materia's Bloom and Vignette written there too" '[ $RC -eq 0 ] && grep -q "r.BloomQuality 0" $GX/ff7_cvars_dx11.txt && grep -q "ShowFlag.Vignette 0" $GX/ff7_cvars_dx11.txt'
mx --apply --stack DX11 --set Bloom=0 --set Vignette=0 --set MotionBlur=0 --set DLSSPreset=1
printf RSDXGI > "$MX/Mods/ReShade/dxgi.dll"
mx --mod-install ReShade --allow-unverified --stack DX11
check "T38 a ReShade copy goes beside Luma as ReShade64.dll" '[ "$(cat "$GX/ReShade64.dll")" = RSDXGI -a "$(cat "$GX/dxgi.dll")" = LUMA3DXGI ]'
O="$MX/Mods/OptiScaler"; printf OPTI10 > "$O/OptiScaler.dll"; printf 'Dx11Upscaler=auto\r\n' > "$O/OptiScaler.ini"
mx --mod-install OptiScaler --allow-unverified --stack DX11
check "T38 OptiScaler stays out (both are dxgi.dll) and says so" '[ "$(cat "$GX/dxgi.dll")" = LUMA3DXGI -a ! -e "$GX/OptiScaler.ini" ] && grep -q "OptiScaler isn.t used: it can.t run beside Luma 3.x" $T/cli.log'
mx --mod-remove OptiScaler --stack DX11; mx --mod-remove ReShade --stack DX11
mx --apply --stack DX11 --set LumaDx12=1
check "T38 DX12 renderer: the loader starts DX12 and the Luma settings apply there" '[ $RC -eq 0 ] && [ "$(gmode)" = DX12 ] && grep -q "r.DynamicRes.MinScreenPercentage 67" $GX/ff7_cvars_dx12.txt && grep -q "Luma runs on DX12" $T/cli.log'
mx --apply --stack DX11 --set LumaDx12=0
check "T38 DX12 renderer off: back to DX11 and the DX12 file is the plain one" '[ "$(gmode)" = DX11 ] && ! grep -q "r.DynamicRes.MinScreenPercentage 67" $GX/ff7_cvars_dx12.txt'
mx --mod-remove Luma --stack DX11
check "T38 Luma out: its files and folders are gone" '[ ! -e "$GX/dxgi.dll" -a ! -e "$GX/Luma" ]'

echo "== T39 the DX12 renderer needs Luma 3.x: with the GitHub line it is ignored"
fresh t39; mx --apply
L="$MX/Mods/Luma"; printf luma > "$L/Luma-Final Fantasy VII Remake.addon"; printf LUMADXGI > "$L/dxgi.dll"
mx --mod-install Luma --allow-unverified --stack DX11
mx --apply --stack DX11 --set LumaDx12=1
check "T39 stays on DX11 and says why" '[ $RC -eq 0 ] && [ "$(gmode)" = DX11 ] && grep -q "needs Luma 3.x" $T/cli.log'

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
mx --status --stack DX11
check "T40 Streamline, OptiScaler and DLSS 5 add-on: not used beside Luma 3.x" 'grep "^Streamline:" $T/cli.log | grep -q "Luma 3.x includes it" && grep "^OptiScaler:" $T/cli.log | grep -q "Not with Luma 3.x" && grep "^DLSS5:" $T/cli.log | grep -q "Not with Luma 3.x"'
mkdir -p "$MX/Mods/Streamline"; printf SLX > "$MX/Mods/Streamline/sl.interposer.dll"
mx --mod-install Streamline --allow-unverified --stack DX11
check "T40 Streamline stays out with Luma 3.x and says so" '[ $RC -eq 0 -a ! -e "$GX/sl.interposer.dll" ] && grep -q "NVIDIA Streamline isn.t used: Luma 3.x has its own" $T/cli.log'
mx --status --stack DX11
check "T40 its row says it is kept out" 'grep "^Streamline:" $T/cli.log | grep -q "On, kept out"'
cp $B/fixtures/ngx/nvngx_dlss_310.6.dll "$MX/Mods/DLSS/nvngx_dlss.dll"
mx --mod-install DLSS --allow-unverified --stack DX11
check "T40 a newer DLSS goes where Luma 3.x loads it" '[ $RC -eq 0 ] && cmp -s "$GX/Luma/Bin/DLSS/nvngx_dlss.dll" $B/fixtures/ngx/nvngx_dlss_310.6.dll && [ ! -e "$GX/nvngx_dlss.dll" ]'
cp $B/fixtures/ngx/nvngx_dlss_310.5.dll "$MX/Mods/DLSS/nvngx_dlss.dll"; cp $B/fixtures/ngx/nvngx_dlss_310.6.dll "$L/Bin/DLSS/nvngx_dlss.dll"
mx --apply --stack DX11 --allow-unverified
check "T40 an older DLSS never replaces Luma's" 'cmp -s "$GX/Luma/Bin/DLSS/nvngx_dlss.dll" $B/fixtures/ngx/nvngx_dlss_310.6.dll'

echo "== T41 a mod's download in another mod's folder: Install moves it to its own"
fresh t41; mx --apply
printf luma > "$MX/Mods/Async/Luma-Final Fantasy VII Remake.addon"; printf LUMADXGI > "$MX/Mods/Async/dxgi.dll"
mx --mod-install Async --stack DX12
check "T41 moved to Mods\\Luma, Async still empty" '[ $RC -eq 0 -a -f "$MX/Mods/Luma/dxgi.dll" -a -z "$(ls "$MX/Mods/Async")" ] && grep -q "Luma files moved to Mods.Luma" $T/cli.log'
printf luma > "$MX/Mods/Async/Luma-Final Fantasy VII Remake.addon"; printf LUMADXGI > "$MX/Mods/Async/dxgi.dll"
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
    check "T43 GitHub Luma: Luma 3.1 on Nexus is newer" 'grep -q "^Luma: Newer: Luma 3.1 on Nexus" $T/cli.log'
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
run --apply --stack DX12 --set OwnMenu=1 --set OwnMenuKey=2
check "T44 DX12 too: the loader gets the menu and its key" '[ $RC -eq 0 -a "$(iniget Features OwnMenu)" = 1 -a "$(iniget Features OwnMenuKey)" = PageDown ]'
run --apply --preset recommended --stack DX11

echo "== T45 Streamline and DLSS-NR installed before Luma 3.x, their folders emptied since: Luma 3.x takes them out"
fresh t45; mx --apply
L="$MX/Mods/Luma"; mkdir -p "$L/Bin/DXC" "$L/Shaders"; printf DXC > "$L/Bin/DXC/dxcompiler.dll"; printf hlsl > "$L/Shaders/a.hlsl"; printf LUMA3DXGI > "$L/dxgi.dll"
mx --mod-install Luma --allow-unverified --stack DX11; mx --mod-remove Luma --stack DX11      # trusted, then off
mkdir -p "$MX/Mods/Streamline" "$MX/Mods/DLSS-NR"
printf SLX > "$MX/Mods/Streamline/sl.interposer.dll"; printf NRX > "$MX/Mods/DLSS-NR/nvngx_dlssnr.dll"
mx --mod-install Streamline --allow-unverified --stack DX11; mx --mod-install DLSS-NR --allow-unverified --stack DX11
check "T45 both in the game without Luma" '[ -f "$GX/sl.interposer.dll" -a -f "$GX/nvngx_dlssnr.dll" ]'
rm -f "$MX/Mods/Streamline/sl.interposer.dll" "$MX/Mods/DLSS-NR/nvngx_dlssnr.dll"
mx --apply --stack DX11
check "T45 without Luma 3.x an emptied folder still keeps its files" '[ -f "$GX/sl.interposer.dll" ] && grep -q "Still in the game, though missing" $T/cli.log'
sed -i 's/^Luma=0\r$/Luma=1\r/' "$GX/ff7r_loader.ini"                                         # Luma on, not applied yet
mx --status --stack DX11
check "T45 before Apply their rows say why and that Apply removes them" 'grep "^Streamline:" $T/cli.log | grep -q "Apply removes it | Luma 3.x includes it" && grep "^DLSS-NR:" $T/cli.log | grep -q "Apply removes it | Not used by Luma 3.x"'
mx --apply --stack DX11
check "T45 Apply with Luma 3.x: Streamline and DLSS-NR files come out" '[ $RC -eq 0 -a "$(cat "$GX/dxgi.dll")" = LUMA3DXGI -a ! -e "$GX/sl.interposer.dll" -a ! -e "$GX/nvngx_dlssnr.dll" ] && ! grep -q "Still in the game, though missing" $T/cli.log'

echo; echo "TOTAL FAILURES: $FAIL"
[ $FAIL -eq 0 ]
