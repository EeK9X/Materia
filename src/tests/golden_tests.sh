#!/bin/bash
# golden_tests.sh <build dir> [--update] -- Materia's golden paths, each checked against
# an exact expected result: a whole folder (every file's path and SHA-256) or a file in tests/golden/.
#   G1 first run   G2 one mod in and out   G3 each graphics mode   G4 choices kept   G5 Restore vanilla   G6 Uninstall
#   G10 the loader finds every patch point in the current game exe
# G7 (updates) and G8 (settings copy) are T26 and T21 in configurator_tests.sh; G9 (every tab fits at every Text
# size, About) is ui_tests.sh. --update rewrites the golden files from this build: only after checking every diff.
# Each golden test was seen failing once on a deliberately broken build (see the pull request that added them).
B="$(cd "${1:?usage: golden_tests.sh <build dir> [--update]}" && pwd)"
UPDATE=0; [ "${2:-}" = --update ] && UPDATE=1
GD="$(cd "$(dirname "$0")" && pwd)/golden"
export WINEDEBUG=-all
WINE="${WINE:-wine64}"
T=$B/golden; M=$T/Materia; MD=$M/Mods; G=$T/game/End/Binaries/Win64; D=$T/docs
rm -rf "$T"; mkdir -p "$G" "$D" "$M" "$T/shared" "$T/game/.egstore"
export MATERIA_HOME="$("$WINE" winepath -w "$T/shared" | tr -d '\r')"
GW="$("$WINE" winepath -w "$G" | tr -d '\r')"; DW="$("$WINE" winepath -w "$D" | tr -d '\r')"
FAIL=0
ok()   { echo "PASS $*"; }
bad()  { echo "FAIL $*"; FAIL=$((FAIL+1)); }
run()  { ( cd $M && timeout 120 "$WINE" "$M/Materia.exe" --dir "$GW" --docs "$DW" "$@" ) >/dev/null 2>&1; RC=$?; }
# snap <dir>: every file below it as "<sha256>  <path>", sorted (paths relative, '/' separators)
snap() { ( cd "$1" && find . -type f ! -name materia.log -print0 | sort -z | xargs -0 -r sha256sum ) ; }
# the same without Materia's own settings and state (which remember what was installed)
snapg() { snap "$1" | grep -v ' \./End/Binaries/Win64/\(ff7r_loader.ini\|materia/.*\)$'; }
# A Materia-written text file with the parts that differ per machine or version taken out
norm() { tr -d '\r' < "$1" | sed -e "s/${LSHA:-none}/<loader>/Ig" -e 's/Materia [0-9][0-9.]*/Materia <version>/g' -e '/^Version=/d' -e '/^Game=/d' \
         -e 's/[A-Z]:\\[^ ]*\\Win64\\/<game>\\/g'; }
# golden <name> <file with the actual result>: equal to tests/golden/<name>, or with --update, becomes it
golden() {
    if [ $UPDATE -eq 1 ]; then cp "$2" "$GD/$1"; ok "$1 (updated)"; return; fi
    if diff -u "$GD/$1" "$2" > "$T/$1.diff"; then ok "$1"; else bad "$1 differs from tests/golden/$1:"; head -40 "$T/$1.diff"; fi
}
same() {   # same <name> <before> <after>: two snapshots must be identical
    if diff -u "$2" "$3" > "$T/$1.diff"; then ok "$1"; else bad "$1:"; head -40 "$T/$1.diff"; fi
}

ln "$B/ff7remake_.exe" $G/ff7remake_.exe 2>/dev/null || cp "$B/ff7remake_.exe" $G/
printf steam > $G/steam_api64.dll                                   # a few made-up game files
mkdir -p $G/Movies "$T/game/End/Content/Paks"; printf m > $G/Movies/a.bk2; printf pak > "$T/game/End/Content/Paks/end_P.pak"
E="$D/My Games/FINAL FANTASY VII REMAKE/Saved/Config/WindowsNoEditor"; mkdir -p "$E"
printf '[Core.System]\r\nPaths=../../../Engine/Content\r\n' > "$E/Engine.ini"
cp "$B/version.dll" "$B/Materia.exe" $M/
LSHA=$(sha256sum < $M/version.dll | cut -c1-64)
snap "$T/game" > $T/vanilla.snap; snap "$D" > $T/vanilla-docs.snap

echo "== G1 first run: Apply installs the loader and writes the settings"
run --apply
[ $RC -eq 0 ] && ok "G1 rc 0" || bad "G1 rc $RC"
( cd $G && find . -type f | sort ) > $T/g1-files.txt; golden G1-game-files.txt $T/g1-files.txt
norm $G/ff7r_loader.ini > $T/g1-ini.txt; golden G1-ff7r_loader.ini $T/g1-ini.txt
norm "$E/Engine.ini" > $T/g1-engine.txt; golden G1-Engine.ini $T/g1-engine.txt

echo "== G2 a mod in and out: the game is byte-identical afterwards"
L=$MD/Luma/pack; mkdir -p "$L/Luma/Bin/DXC" "$L/Luma/Bin/DLSS" "$L/Luma/Shaders"          # Luma 3.x layout
printf LUMADXGI > $L/dxgi.dll; printf DXC > $L/Luma/Bin/DXC/dxcompiler.dll; printf LUMADLSS > $L/Luma/Bin/DLSS/nvngx_dlss.dll
printf hlsl > "$L/Luma/Shaders/a.hlsl"
printf ASYNC > $MD/Async/d3d12.dll
run --apply --stack DX11
snapg "$T/game" > $T/g2-before.snap; snap "$D" > $T/g2-before-docs.snap
run --mod-install Luma --allow-unverified --stack DX11
[ $RC -eq 0 ] && [ "$(cat $G/dxgi.dll 2>/dev/null)" = LUMADXGI ] && ok "G2 Luma installed" || bad "G2 Luma installed"
run --mod-remove Luma --stack DX11
snapg "$T/game" > $T/g2-after.snap; snap "$D" > $T/g2-after-docs.snap
same "G2 game identical after Disable" $T/g2-before.snap $T/g2-after.snap
same "G2 Engine.ini identical after Disable" $T/g2-before-docs.snap $T/g2-after-docs.snap

echo "== G3 each graphics mode puts exactly its files and settings in the game"
run --mod-install Luma --allow-unverified --stack DX11
run --mod-install Async --allow-unverified --stack DX11
for mode in DX11 DX12 DX12N Off; do
    run --apply --stack $mode
    { ( cd $G && find . -type f ! -name ff7r_loader.ini ! -name materia.log ! -name ff7remake_.exe | sort ) | while IFS= read -r f; do
          if cmp -s "$G/$f" $M/version.dll; then echo "<FF7R Loader>  $f"                   # changes with every build
          elif [ "${f##*.}" = txt ] || [ "${f##*.}" = ini ]; then echo "$(norm "$G/$f" | sha256sum | cut -c1-64)  $f"
          else echo "$(sha256sum < "$G/$f" | cut -c1-64)  $f"; fi
      done
      echo "--- ff7r_loader.ini [Stack]"; norm $G/ff7r_loader.ini | awk '/^\[/{s=($0=="[Stack]")} s'; } > $T/g3-$mode.txt
    golden G3-mode-$mode.txt $T/g3-$mode.txt
done

echo "== G4 changed settings, a saved preset and a restart: choices kept"
run --apply --stack DX11 --preset vanilla --set FrameCap=2 --save-preset "My preset"
cp $G/ff7r_loader.ini $T/g4-ini; cp $M/Data/Materia.ini $T/g4-materia
run --status                                                         # a restart with no changes
cmp -s $G/ff7r_loader.ini $T/g4-ini && cmp -s $M/Data/Materia.ini $T/g4-materia && ok "G4 a restart changes nothing" || bad "G4 a restart changes nothing"
run --apply
cmp -s <(norm $G/ff7r_loader.ini) <(norm $T/g4-ini) && ok "G4 Apply again keeps every choice" || { bad "G4 Apply again keeps every choice"; diff <(norm $T/g4-ini) <(norm $G/ff7r_loader.ini) | head -20; }
run --apply --preset recommended
run --apply --preset "My preset"
cmp -s <(norm $G/ff7r_loader.ini) <(norm $T/g4-ini) && ok "G4 the saved preset brings them back" || { bad "G4 the saved preset brings them back"; diff <(norm $T/g4-ini) <(norm $G/ff7r_loader.ini) | head -20; }

echo "== G5 Restore vanilla, then Apply"
run --apply --stack DX11
snap "$T/game" > $T/g5-before.snap
run --restore-vanilla --stack DX11
( cd "$T/game" && find . -type f | sort ) | grep -v '/materia/\|/ff7r_loader.ini$\|/ff7_cvars[a-z0-9_]*.txt$' > $T/g5-files.txt
grep -o ' \./.*' $T/vanilla.snap | cut -c2- > $T/g5-vanilla.txt
same "G5 only the game's own files (and Materia's settings) left" $T/g5-vanilla.txt $T/g5-files.txt
run --apply --stack DX11
snap "$T/game" > $T/g5-after.snap
same "G5 Apply puts back exactly what was there" $T/g5-before.snap $T/g5-after.snap

echo "== G6 Uninstall: the game and Engine.ini as they were before Materia"
run --uninstall-game --stack DX11
snap "$T/game" > $T/g6.snap; snap "$D" > $T/g6-docs.snap
same "G6 game folder identical to vanilla" $T/vanilla.snap $T/g6.snap
same "G6 Engine.ini identical to before" $T/vanilla-docs.snap $T/g6-docs.snap

echo "== G10 the loader finds every patch point in the game exe"
if [ -f "$B/stub-game" ]; then echo "NOT RUN: G10 needs the game's ff7remake_.exe"
elif [ -f "$B/ff7r_loader_test.log" ]; then
    tr -d '\r' < "$B/ff7r_loader_test.log" | sed -n '/TEST image/,$p' | sed 's/^\[[0-9:]*\] *//' | grep -E '^(sig|hook|patch) ' | sort > $T/g10.txt   # the game exe's part of the log
    golden G10-loader-points.txt $T/g10.txt
else bad "G10 needs ff7r_loader_test.log (run build.sh <dir> test)"; fi

echo; echo "GOLDEN FAILURES: $FAIL"
[ $FAIL -eq 0 ]
