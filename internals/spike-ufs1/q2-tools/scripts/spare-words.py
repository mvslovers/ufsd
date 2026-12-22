#!/usr/bin/env python3 -I
"""Plant a code page value in the UFS1 inode words that could carry it and report where it sits.

usage: spare-words.py IMAGE OUT_IMAGE WHERE [VALUE]
  WHERE: modrev  (bytes 120-123 of every allocated inode, NetBSD di_modrev / 4.4BSD di_spare)
         oldids  (bytes 4-7, di_oldids)
Inode N of cylinder group 0 starts at (fs_iblkno * fs_fsize) + N*128 (single-group image).
"""
import struct, sys
img, out, where = sys.argv[1], sys.argv[2], sys.argv[3]
val = int(sys.argv[4]) if len(sys.argv) > 4 else 37
d = bytearray(open(img, 'rb').read())
sb = 8192
iblkno, fsize, ipg = struct.unpack('>i', d[sb+16:sb+20])[0], struct.unpack('>i', d[sb+52:sb+56])[0], struct.unpack('>I', d[sb+184:sb+188])[0]
off = 120 if where == 'modrev' else 4
n = 0
for ino in range(2, ipg):
    base = iblkno * fsize + ino * 128
    mode = struct.unpack('>H', d[base:base+2])[0]
    if mode == 0:
        continue
    d[base+off:base+off+4] = struct.pack('>I', val)
    n += 1
open(out, 'wb').write(d)
print(f"{where}: wrote {val} at inode offset {off} of {n} inodes (iblkno={iblkno} fsize={fsize} ipg={ipg})")
