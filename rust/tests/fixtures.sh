#!/bin/bash
# fixtures.sh <folder>: stand-ins for the game's exe, mod files with versions, a loader and Windows' tar, for the tests.
set -e
O="${1:?usage: fixtures.sh <folder>}"; H="$(cd "$(dirname "$0")" && pwd)"; mkdir -p "$O/ngx"; cd "$O"
CC=x86_64-w64-mingw32-gcc; W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
echo 'int main(){return 0;}' > "$W/stub.c"; $CC -s -o ff7remake_.exe "$W/stub.c"
python3 -I "$H/set_pe_stamp.py" ff7remake_.exe 0x698BA49C
echo 'int x;' > "$W/ngx.c"
for v in 310.5 310.6 2.13 2.14; do
    printf '1 VERSIONINFO\nFILEVERSION %s,0,0\nPRODUCTVERSION %s,0,0\nBEGIN\nEND\n' "${v/./,}" "${v/./,}" > "$W/ngx.rc"
    x86_64-w64-mingw32-windres "$W/ngx.rc" -O coff -o "$W/ngx.o"
    $CC -shared -s -o "ngx/nvngx_dlss_$v.dll" "$W/ngx.c" "$W/ngx.o"
done
$CC -O2 -s -municode -o tar_stub.exe "$H/tar_stub.c" 2>/dev/null || $CC -O2 -s -o tar_stub.exe "$H/tar_stub.c"
