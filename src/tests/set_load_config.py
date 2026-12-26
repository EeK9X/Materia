#!/usr/bin/env python3
"""set_load_config.py <exe> -- points the exe's load configuration directory at g_load_config (ff7r_configurator.cpp),
which tells Windows to load the DLLs the exe is linked to from System32 only. Microsoft's linker does this with
/DEPENDENTLOADFLAG:0x800; MinGW's has no option for it. Run it before set_pe_checksum.py. --check: is it set?"""
import struct, sys
p = sys.argv[-1]
d = bytearray(open(p, "rb").read())
pe = struct.unpack_from("<I", d, 0x3C)[0]
sections, opt = struct.unpack_from("<H", d, pe + 6)[0], struct.unpack_from("<H", d, pe + 20)[0]
entry = pe + 24 + 112 + 10 * 8                       # data directory 10 of a 64-bit exe: load configuration
tag = b"MateriaLoadConf\0"
at = d.find(tag)
if at < 0 or d.find(tag, at + 1) >= 0: sys.exit("g_load_config not found once")
at += len(tag)
size, flags = struct.unpack_from("<I", d, at)[0], struct.unpack_from("<H", d, at + 78)[0]
if (size, flags) != (112, 0x800): sys.exit("g_load_config has the wrong layout")
rva = 0
for i in range(sections):
    s = pe + 24 + opt + i * 40
    va, raw_size, raw = struct.unpack_from("<III", d, s + 12)
    if raw <= at < raw + raw_size: rva = va + at - raw
if not rva: sys.exit("g_load_config is in no section")
if sys.argv[1] == "--check":
    sys.exit(0 if struct.unpack_from("<II", d, entry) == (rva, size) else "load configuration directory not set")
struct.pack_into("<II", d, entry, rva, size)
open(p, "wb").write(d)
