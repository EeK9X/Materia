#!/usr/bin/env python3
# set_pe_stamp.py <exe> <stamp> -- writes the PE TimeDateStamp, so a stand-in exe reads as a known game build.
import struct, sys

exe, stamp = sys.argv[1], int(sys.argv[2], 0)
with open(exe, "r+b") as f:
    f.seek(0x3C); pe = struct.unpack("<I", f.read(4))[0]
    f.seek(pe); assert f.read(4) == b"PE\0\0", "not a PE file"
    f.seek(pe + 8); f.write(struct.pack("<I", stamp))
