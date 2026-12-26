#!/usr/bin/env bash
# build.sh -- builds FF7R Loader (version.dll), the loader's offline test harness (ff7r_test.exe) and
# Materia.exe with MinGW-w64 (Linux, WSL or MSYS2). Everything is linked statically: no runtime DLLs.
#
#   bash build.sh [outdir]       build into outdir (default: ./out)
#   bash build.sh [outdir] test  build, then run the offline tests under Wine. Needs wine64 and a copy of the
#                                game's ff7remake_.exe at outdir/ff7remake_.exe (never shipped; copy it from your install)
#   GAME_EXE=stub bash build.sh [outdir] test   without the game (public CI): a stand-in exe with the Steam build's
#                                stamp; the loader's checks against the game's own code (ff7r_test.exe with the exe,
#                                golden G10) need the real exe and are reported as NOT RUN
#
# Tests: ff7r_test.exe first lays out a stand-in game image from the loader's signature table and runs the scanner,
# its checks and simulated game updates on it (moved code, changed prologues, missing functions, safe mode), then the
# pure logic (payload parsing, stack choice, KeepIniResolution rule, CCD selection). Given the game exe, it also maps
# it as an image (no game code runs) and checks every signature, fallback and patch. tests/configurator_tests.sh drives
# Materia.exe (--apply, --mod-install, --restore-vanilla, --uninstall...) through scenario checks in a fake game folder.
# tests/golden_tests.sh checks the golden paths against exact results in tests/golden/.
# tests/overlay_tests.sh draws Materia's own in-game menu on Direct3D 11 and 12 devices (Wine on Xvfb) and runs its swap chain paths.
# tests/ui_tests.sh drives the real window from tests/ui/materia_ui_test.exe on Xvfb at 100% and 300% (needs Xvfb and
# ImageMagick; UI_SHOTS=<dir> keeps screenshots).
set -euo pipefail
SRC="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
OUT="${1:-$SRC/out}"
mkdir -p "$OUT/obj"
OUT="$(cd "$OUT" && pwd)"
CC=x86_64-w64-mingw32-gcc
CXX=x86_64-w64-mingw32-g++
WINDRES=x86_64-w64-mingw32-windres

# MinHook (BSD 2-clause, see minhook/LICENSE.txt)
for f in buffer hook trampoline; do $CC -O2 -c "$SRC/minhook/$f.c" -o "$OUT/obj/$f.o"; done
$CC -O2 -c "$SRC/minhook/hde/hde64.c" -o "$OUT/obj/hde64.o"
MH=("$OUT/obj/buffer.o" "$OUT/obj/hook.o" "$OUT/obj/trampoline.o" "$OUT/obj/hde64.o")

# Materia's own in-game menu (experimental): Dear ImGui 1.92.5 (MIT, third_party/imgui, unmodified) under the namespace
# MGui (-DImGui=MGui) so it never meets ReShade's ImGui wrappers in the loader; its DX11 and DX12 backends get D3DCompile
# (loaded on first use, never at start) and the DX12 one CreateDXGIFactory1 (the system's dxgi.dll) from materia_gui.cpp,
# and no gamepad or shell code. WIDL_EXPLICIT_AGGREGATE_RETURNS: MinGW's d3d12.h then calls methods that return a struct
# (GetCPUDescriptorHandleForHeapStart, GetDesc) the way Windows' d3d12.dll returns it.
TP="$SRC/../third_party/imgui"
IMF=(-O2 -DNDEBUG -fno-exceptions -fno-rtti -w -DWIDL_EXPLICIT_AGGREGATE_RETURNS -DImGui=MGui -DIMGUI_IMPL_WIN32_DISABLE_GAMEPAD -DIMGUI_DISABLE_DEMO_WINDOWS
     -DIMGUI_DISABLE_DEBUG_TOOLS -DIMGUI_DISABLE_DEFAULT_SHELL_FUNCTIONS -I"$SRC/reshade" -I"$TP" -I"$TP/backends")
sed -n '/^struct imgui_function_table_19250/,/^};/p' "$SRC/reshade/reshade_overlay.hpp" | sed 's/imgui_function_table_19250/mgui_function_table/' > "$OUT/obj/mgui_table.h"
rm -f "$OUT"/obj/ig_*.o "$OUT/obj/materia_gui.o"
PIDS=()
for f in imgui imgui_draw imgui_tables imgui_widgets; do $CXX "${IMF[@]}" -c "$TP/$f.cpp" -o "$OUT/obj/ig_$f.o" & PIDS+=($!); done
$CXX "${IMF[@]}" -c "$TP/backends/imgui_impl_win32.cpp" -o "$OUT/obj/ig_win32.o" & PIDS+=($!)
$CXX "${IMF[@]}" -DD3DCompile=Materia_D3DCompile -c "$TP/backends/imgui_impl_dx11.cpp" -o "$OUT/obj/ig_dx11.o" & PIDS+=($!)
$CXX "${IMF[@]}" -DD3DCompile=Materia_D3DCompile -DCreateDXGIFactory1=Materia_CreateDXGIFactory1 -c "$TP/backends/imgui_impl_dx12.cpp" -o "$OUT/obj/ig_dx12.o" & PIDS+=($!)
$CXX -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -fno-exceptions -fno-rtti -DWIDL_EXPLICIT_AGGREGATE_RETURNS -DImGui=MGui -I"$SRC/reshade" -I"$TP" -I"$TP/backends" -I"$OUT/obj" \
    -c "$SRC/materia_gui.cpp" -o "$OUT/obj/materia_gui.o" & PIDS+=($!)
built() { local p; for p in "${PIDS[@]}"; do wait "$p"; done; PIDS=(); }        # set -e does not see a failed background job: check each
built
GUI=("$OUT"/obj/ig_*.o "$OUT/obj/materia_gui.o")

# FF7R Loader: version.dll proxy that forwards the 17 real exports and loads the features into the game
$CXX -O2 -Wall -Wextra -Wno-unused-parameter -DWIDL_EXPLICIT_AGGREGATE_RETURNS -shared -s -static -static-libgcc -static-libstdc++ -I"$OUT/obj" \
    -o "$OUT/version.dll" "$SRC/ff7r_loader.cpp" "${MH[@]}" "${GUI[@]}" "$SRC/version.def" -luser32 -lgdi32 -ldxguid & PIDS+=($!)
# Offline test harness: ff7r_test.exe [path to ff7remake_.exe]  ->  ff7r_loader_test.log next to it
$CXX -O2 -Wall -Wextra -Wno-unused-parameter -DWIDL_EXPLICIT_AGGREGATE_RETURNS -DFF7R_TEST -municode -static -static-libgcc -static-libstdc++ -I"$OUT/obj" \
    -o "$OUT/ff7r_test.exe" "$SRC/ff7r_loader.cpp" "${MH[@]}" "${GUI[@]}" -luser32 -lgdi32 -ldxguid & PIDS+=($!)

# Materia (settings and mod manager)
C="$SRC/configurator"
V=$(grep -o 'define APP_VERSION L"[0-9.]*"' "$C/ff7r_configurator.cpp" | grep -o '[0-9][0-9.]*')
printf '#define VER_STR "%s"\n#define VER_NUM %s,0\n' "$V" "${V//./,}" > "$OUT/obj/materia_version.h"
$WINDRES -I"$C" -I"$OUT/obj" "$C/ff7r_configurator.rc" -O coff -o "$OUT/obj/configurator_res.o"
$CXX -O2 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -municode -mwindows -static ${SCREENSHOTS:+-DMATERIA_SCREENSHOTS} \
    -static-libgcc -static-libstdc++ -Wl,--dynamicbase,--nxcompat,--high-entropy-va,--strip-debug -o "$OUT/Materia.exe" "$C/ff7r_configurator.cpp" "$C/tdialog.c" \
    "$OUT/obj/configurator_res.o" -lcomctl32 -lshell32 -lole32 -luuid -lcomdlg32 -lshlwapi -lbcrypt -lwintrust -lcrypt32 -lgdiplus & PIDS+=($!)
built
# Antivirus ML models (Defender's "!ml") weigh stripped, checksum-less, unsigned MinGW programs against a file: keep
# the symbol table (debug info only is dropped) and write the PE checksum.
# Windows looks for this one beside Materia.exe first, so it's loaded by code, never linked.
if x86_64-w64-mingw32-objdump -p "$OUT/Materia.exe" | grep -qi 'DLL Name: uxtheme'; then echo "Materia.exe links uxtheme.dll"; exit 1; fi
python3 -I "$SRC/tests/set_pe_checksum.py" "$OUT/Materia.exe"
python3 -I "$SRC/tests/set_pe_checksum.py" --check "$OUT/Materia.exe"
# README pictures (dev-rules APP_RULES "README screenshots"): SCREENSHOTS=1 builds a copy with --screenshot-demo, which
# shows a sample PC on Setup. It is never published: a normal build must not hold it (tools/package.sh checks again).
python3 -I "$SRC/tests/screenshot_mode.py" "$OUT/Materia.exe" ${SCREENSHOTS:+--expect}

echo "built: $OUT/version.dll  $OUT/ff7r_test.exe  $OUT/Materia.exe"

if [ "${2:-}" = "test" ]; then
    rm -f "$OUT/stub-game"
    if [ "${GAME_EXE:-}" = stub ]; then
        echo 'int main(){return 0;}' > "$OUT/obj/stub.c"
        $CC -s -o "$OUT/ff7remake_.exe" "$OUT/obj/stub.c"
        python3 -I "$SRC/tests/set_pe_stamp.py" "$OUT/ff7remake_.exe" 0x698BA49C
        touch "$OUT/stub-game"
    fi
    [ -f "$OUT/ff7remake_.exe" ] || { echo "copy the game's ff7remake_.exe to $OUT first (or GAME_EXE=stub)"; exit 1; }
    # Fixtures: data-only DLLs with a version resource, standing in for DLSS runtimes of two versions
    mkdir -p "$OUT/fixtures/ngx"
    echo 'int x;' > "$OUT/obj/ngx.c"
    for v in 310.5 310.6 2.13 2.14; do                            # (2.13, 2.14: Streamline versions)
        printf '1 VERSIONINFO\nFILEVERSION %s,0,0\nPRODUCTVERSION %s,0,0\nBEGIN\nEND\n' "${v/./,}" "${v/./,}" > "$OUT/obj/ngx.rc"
        $WINDRES "$OUT/obj/ngx.rc" -O coff -o "$OUT/obj/ngx_res.o"
        $CC -shared -s -o "$OUT/fixtures/ngx/nvngx_dlss_$v.dll" "$OUT/obj/ngx.c" "$OUT/obj/ngx_res.o"
    done
    # A newer Materia (9.9.9) for the update tests
    mkdir -p "$OUT/fixtures/update"
    $CXX -O2 -municode -mwindows -static -static-libgcc -static-libstdc++ -s -DAPP_VERSION='L"9.9.9"' -o "$OUT/fixtures/update/Materia.exe" \
        "$C/ff7r_configurator.cpp" "$C/tdialog.c" "$OUT/obj/configurator_res.o" -lcomctl32 -lshell32 -lole32 -luuid -lcomdlg32 -lshlwapi -lbcrypt -lwintrust -lcrypt32 -lgdiplus
    export WINEDEBUG=-all
    WINE="${WINE:-wine64}"; export WINE                # set WINE=/usr/lib/wine/wine64 if wine64 is not on PATH
    WOUT="$("$WINE" winepath -w "$OUT" | tr -d '\r')"
    rm -f "$OUT/ff7r_loader_test.log"
    if [ -f "$OUT/stub-game" ]; then
        ( cd "$OUT" && "$WINE" ff7r_test.exe ) || true
        echo "NOT RUN: loader checks against the game's own code (need the game's ff7remake_.exe)"
    else ( cd "$OUT" && "$WINE" ff7r_test.exe "$WOUT\\ff7remake_.exe" ) || true
    fi
    echo "LOADER TESTS: $(grep -c ' PASS ' "$OUT/ff7r_loader_test.log") passed, $(grep -c ' FAIL ' "$OUT/ff7r_loader_test.log") failed"
    grep -q "TEST RESULT: 0 failure" "$OUT/ff7r_loader_test.log" || { grep ' FAIL ' "$OUT/ff7r_loader_test.log"; echo "loader tests FAILED, see $OUT/ff7r_loader_test.log"; exit 1; }
    # The loader is a proxy DLL that loads before the game: it may import only these (Direct3D, DXGI and the shader
    # compiler are reached through COM and loaded when the menu first opens, never linked).
    IMPORTS=$(x86_64-w64-mingw32-objdump -p "$OUT/version.dll" | sed -n 's/.*DLL Name: //p' | tr 'A-Z' 'a-z' | sort | tr '\n' ' ')
    [ "$IMPORTS" = "gdi32.dll kernel32.dll msvcrt.dll user32.dll " ] || { echo "loader imports changed: $IMPORTS"; exit 1; }
    echo "LOADER IMPORTS: $IMPORTS"
    $CXX -O2 -Wall -municode -static -static-libgcc -static-libstdc++ -s -o "$OUT/materia_ui_test.exe" "$SRC/tests/ui/materia_ui_test.cpp" -luser32 -lgdi32
    $CC -O2 -s -o "$OUT/tar_stub.exe" "$SRC/tests/tar_stub.c"            # Windows' tar.exe, for the Add download tests
    # The suites run at the same time, each in its own copy of the Wine prefix; every one finishes, then the results show.
    PREFIX="${WINEPREFIX:-$HOME/.wine}"; WS="$(dirname "$(command -v "$WINE")")/wineserver"; [ -x "$WS" ] || WS=wineserver
    "$WS" -w 2>/dev/null || true
    NAMES=(); SPIDS=()
    suite() {   # suite <name> <command...>
        local name=$1; shift
        rm -rf "$OUT/prefix-$name"; cp -a "$PREFIX" "$OUT/prefix-$name"
        WINEPREFIX="$OUT/prefix-$name" "$@" > "$OUT/test-$name.log" 2>&1 &
        SPIDS+=($!); NAMES+=("$name")
    }
    suite ui-300pct    env UI_ONLY=300pct bash "$SRC/tests/ui_tests.sh" "$OUT" "${UI_SHOTS:-}"
    suite ui-100pct    env UI_ONLY=100pct bash "$SRC/tests/ui_tests.sh" "$OUT" "${UI_SHOTS:-}"
    suite configurator bash "$SRC/tests/configurator_tests.sh" "$OUT"
    suite golden       bash "$SRC/tests/golden_tests.sh" "$OUT"
    suite menu         bash "$SRC/tests/overlay_tests.sh" "$OUT" "${UI_SHOTS:-}"
    BAD=0
    for i in "${!SPIDS[@]}"; do
        if wait "${SPIDS[$i]}"; then R=ok; else R=FAILED; BAD=1; fi
        echo "== ${NAMES[$i]}: $R, $(grep -c '^PASS' "$OUT/test-${NAMES[$i]}.log" || true) passed"
        grep -E '^FAIL| FAIL |NOT RUN|TESTS:' "$OUT/test-${NAMES[$i]}.log" || true
        rm -rf "$OUT/prefix-${NAMES[$i]}"
    done
    [ $BAD -eq 0 ]
fi
