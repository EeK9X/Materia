#!/bin/bash
# Builds the preview and packs dist/Materia-Rust-<version>-portable.zip and dist/latest.json for the rust-builds branch.
# Run check.sh and tests/ui_tests.sh first.
#   bash rust/package.sh "What is new, for the update message"
set -euo pipefail
cd "$(dirname "$0")"
V=$(sed -n 's/^version = "\(.*\)"/\1/p' app/Cargo.toml | head -1)
NOTES=${1:?"say what is new"}
ZIP=Materia-Rust-$V-portable.zip
for lock in Cargo.lock loader/Cargo.lock; do
    others=$(sed -n 's/^name = "\(.*\)"/\1/p' $lock | grep -vE '^(materia|materia-loader|appkit|windows(-(core|link|result|strings|numerics|collections|reference|time|future|threading))?)$' || true)
    [ -z "$others" ] || { echo "$lock has packages that aren't approved: $others"; exit 1; }
done
OUT=${CARGO_TARGET_DIR:-target}/x86_64-pc-windows-gnu
sh appkit/kit.sh build --bins
bash loader/build.sh --target-dir "${CARGO_TARGET_DIR:-$PWD/target}"
rm -rf dist; D=dist/Materia-Rust; mkdir -p $D
cp "$OUT/release/Materia-Rust.exe" "$OUT/ingame/materia_loader.dll" $D/
python3 -I appkit/check-exe.py $D/Materia-Rust.exe $D/materia_loader.dll
# No paths of the PC it was built on, and only DLLs that come with Windows.
for f in $D/*.exe $D/*.dll; do
    for word in "$HOME" /root /home/ .cargo .rustup; do
        for enc in s l; do
            if strings -a -e $enc "$f" | grep -qF -- "$word"; then echo "$f holds \"$word\""; exit 1; fi
        done
    done
    if x86_64-w64-mingw32-objdump -p "$f" | grep -iE 'DLL Name: (lib|.*pthread|vcruntime|msvcp|uxtheme)'; then echo "$f needs these"; exit 1; fi
done
crlf() { sed 's/\r$//; s/$/\r/'; }
sed "s/@VERSION@/$V/; s/@BASE@/${V%%-*}/" app/README.txt | crlf > $D/README.txt
# The first line tells it from the same license of another program in the folder.
{ printf 'License of Materia (Rust preview)\n\n'; cat ../LICENSE; } | crlf > $D/LICENSE.txt
{
    printf 'Third-party software in Materia (Rust preview)\n\n'
    tail -n +3 appkit/THIRD-PARTY.txt
    for part in "MinHook:../src/minhook/LICENSE.txt" "Dear ImGui:../third_party/imgui/LICENSE.txt" "ReShade's add-on headers:../src/reshade/LICENSE-reshade.md"; do
        printf '\n\n%s\n\n' "${part%%:*} (in materia_loader.dll)"
        cat "${part#*:}"
    done
} | crlf > $D/THIRD-PARTY.txt
for name in README.txt LICENSE.txt THIRD-PARTY.txt; do
    text=$(sed -n "s/.*(\"$name\", \"\(.*\)\").*/\1/p" app/src/main.rs)
    [ -n "$text" ] && head -1 $D/$name | grep -qF "$text" || { echo "$name doesn't start as Uninstall expects"; exit 1; }
done
(cd dist && zip -qrX "$ZIP" Materia-Rust)
python3 -I - "$V" "$NOTES" "$ZIP" <<'P'
import hashlib, json, sys
v, notes, name = sys.argv[1:]
sha = hashlib.sha256(open("dist/" + name, "rb").read()).hexdigest()
json.dump({"version": v, "notes": notes, "zip": name, "sha256": sha}, open("dist/latest.json", "w"), indent=2)
P
ls -l dist $D
