#!/usr/bin/env python3 -I
"""Print bytes 4-7 (di_oldids) and 120-127 of every allocated inode of a single-group big-endian UFS1 image."""
import struct, sys
d = open(sys.argv[1], 'rb').read()
sb = 8192
iblkno = struct.unpack('>i', d[sb+16:sb+20])[0]; fsize = struct.unpack('>i', d[sb+52:sb+56])[0]; ipg = struct.unpack('>I', d[sb+184:sb+188])[0]
for ino in range(1, ipg):
    b = iblkno * fsize + ino * 128
    mode, nlink = struct.unpack('>Hh', d[b:b+4])
    if mode:
        print(f"ino {ino:2d} mode {mode:06o} nlink {nlink} oldids[4..7]={d[b+4:b+8].hex()} words[120..127]={d[b+120:b+128].hex()}")
