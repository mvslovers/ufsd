# Third-party content

UFSD is licensed as stated in `LICENSE`. The following parts of it follow the
work of others; each file names its origin in its head.

## The 4.4BSD Fast File System (disk format 2)

Disk format 2 is the 4.4BSD Fast File System in its UFS1 form (McKusick, Joy,
Leffler and Fabry, "A Fast File System for UNIX", 1984; the `sys/ufs/ffs`
sources of 4.4BSD, FreeBSD and NetBSD). The on-disk layout (superblock, cylinder
group block, inode, directory entry) is theirs. The allocation and block
mapping logic follows `ffs_alloc.c`, `ffs_balloc.c` and `ffs_inode.c`, and the
handling of directory entries `ufs_lookup.c`; the code here is a rewrite for
this server (byte-wise big-endian access, one cylinder group in hand at a time,
no cluster maps, no quotas, no rotational layout), not a copy.

| File | Follows |
|---|---|
| `src/ufsd#u1a.c` | `ffs_alloc.c`: `ffs_alloc`, `ffs_realloccg`, `ffs_blkfree`, `ffs_valloc`, `ffs_vfree`, `ffs_blkpref`, `ffs_dirpref`, `ffs_hashalloc`, `ffs_alloccg`, `ffs_fragextend`, `ffs_mapsearch` |
| `src/ufsd#u1w.c` | `ffs_balloc.c`, `ffs_inode.c`: `ffs_balloc`, `ffs_truncate`, `ffs_indirtrunc` |
| `src/ufsd#u1d.c` | `ufs_lookup.c`: the chunks and the entries of a directory |
| `include/ufsdf2.h`, `src/ufsd#u1.c` | `fs.h`, `dinode.h`, `dir.h`: the layout |

The 4.4BSD sources are under this licence:

```
Copyright (c) 1982, 1986, 1989, 1993
    The Regents of the University of California.  All rights reserved.

Redistribution and use in source and binary forms, with or without
modification, are permitted provided that the following conditions
are met:
1. Redistributions of source code must retain the above copyright
   notice, this list of conditions and the following disclaimer.
2. Redistributions in binary form must reproduce the above copyright
   notice, this list of conditions and the following disclaimer in the
   documentation and/or other materials provided with the distribution.
3. Neither the name of the University nor the names of its contributors
   may be used to endorse or promote products derived from this software
   without specific prior written permission.

THIS SOFTWARE IS PROVIDED BY THE REGENTS AND CONTRIBUTORS ``AS IS'' AND
ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
ARE DISCLAIMED.  IN NO EVENT SHALL THE REGENTS OR CONTRIBUTORS BE LIABLE
FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR CONSEQUENTIAL
DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF SUBSTITUTE GOODS
OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS INTERRUPTION)
HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY
OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF
SUCH DAMAGE.
```

## Tools the tests use, not shipped

`makefs` and `fsck_ffs` (NetBSD) make and check the disk images of the host and
MVS tests. They are run, not linked or copied; the images in `test/host/data`
were made with them.
