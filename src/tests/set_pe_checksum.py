#!/usr/bin/env python3
"""set_pe_checksum.py <exe> -- fills in the PE header CheckSum field (MinGW's ld leaves it 0; a zero checksum is one
of the small signals antivirus machine-learning models weigh against unsigned programs). Same algorithm as
imagehlp's CheckSumMappedFile."""
import struct, sys
check = sys.argv[1] == "--check"
p = sys.argv[-1]
d = bytearray(open(p, "rb").read())
pe = struct.unpack_from("<I", d, 0x3C)[0]
off = pe + 24 + 64                      # optional header + CheckSum offset
stored = struct.unpack_from("<I", d, off)[0]
struct.pack_into("<I", d, off, 0)
n = len(d)
buf = bytes(d) + (b"\0" if n & 1 else b"")
total = 0
for (w,) in struct.iter_unpack("<H", buf):
    total += w
    total = (total & 0xFFFF) + (total >> 16)
total = (total & 0xFFFF) + (total >> 16)
want = (total + n) & 0xFFFFFFFF
if check:
    sys.exit(0 if stored == want and want else "PE checksum missing or wrong")
struct.pack_into("<I", d, off, want)
open(p, "wb").write(d)
