# Spike ufsd#209, question 2: tools and byte order

Part 2 of 3 of the UFS1 spike (`internals/plan-2.0.md`, B.1). The question:
can a big-endian UFS1 image be made and checked with the BSD tools, mounted on
Linux, **loaded unchanged into a BDAM data set** and read from MVS with a test
program? And does UFSD 1.6 refuse such a data set cleanly?

Everything below was run in a throwaway Docker container (the tools) and a
throwaway MVS/CE container (MVS). Nothing was installed on the host. Every
number in this file comes from the raw output under `data/`. No product code was
changed; the test program has its own mbt project here.

## Result

| | Question | Answer |
|---|---|---|
| (a) | `makefs` writes big-endian UFS1; `fsck_ffs` calls it clean; Linux mounts it read-only | **Yes**, all three. `makefs -t ffs -B be -o version=1,bsize=4096,fsize=1024` image, `fsck_ffs -n -f` exit 0 ("Swapped byte order", 7 files, no errors), Linux 6.12 `mount -t ufs -o ro,ufstype=44bsd`, files read back with the same SHA-256 as the source tree. |
| (b) | the same bytes in a BDAM data set, read from MVS | **Yes.** The 2 097 152-byte image went into a `RECFM=U,BLKSIZE=4096` data set through mvsMF; a CRC-32 over its 512 records on MVS equals the CRC-32 of the file on the host (`AC346F12`). `UFS1RD` read superblock, root directory, a directory, text files and a file that needs the single indirect block; CRC-32 and the byte pattern of every file match the host (JOB00044). The integers are read in place: S/370 is big-endian, no swapping. |
| (c) | UFSD 1.6 refuses the data set cleanly | **Yes**, as a mount (`UFSD044E` + `UFSD123W`, UFSD goes on, STC00042 and STC00043) and as the root file system (`UFSD044E` + `UFSD061E`, UFSD ends itself, no abend, STC00044). The image is byte-identical afterwards. The reason is the all-zero boot area of UFS1, not a check for the UFS1 magic (see (c)). |
| (d) | where does the format 1 inode's code page field go | **Bytes 120-123 of the 128-byte inode** (`di_modrev` in NetBSD, `di_spare[0]` in 4.4BSD). Measured: `makefs` leaves them 0, `fsck_ffs -y` keeps them through a repair, Linux mounts and reads the image with the value set, `UFS1RD` on MVS sees it. Details and the one alternative at the end. |

Two things the plan did not say and that matter for the design:

- **`fs_magic` is not at byte 8192.** The superblock starts at byte 8192
  (`SBLOCK_UFS1`); `fs_magic` is the last field, at superblock offset 1372,
  i.e. **byte 9564**. A reader that looks for `0x011954` at byte 8192 sees
  `fs_firstfield` (0).
- **`ufstype=ufs1` is not a Linux mount option.** The UFS1 BSD layout is
  `ufstype=44bsd`. Linux detects the byte order itself, from the magic.

## What ran where

| Part | Where | Source / package | Checksum |
|---|---|---|---|
| `makefs` | Debian trixie container | Debian package `makefs` 20190105-3, the MirBSD fork of NetBSD's `makefs` (not built from the NetBSD tree) | SHA-256 of the .deb `1dd366157906a6ffc0c55fe68d5ad873a3a6d7c95b2d9fce529684fd65149e69` |
| `fsck_ffs` | same container | NetBSD `sbin/fsck_ffs` + `sbin/fsck/fsutil.c` + `sys/ufs/ffs` + `sys/kern/vfs_wapbl.c`, built **unmodified** on Linux with the glue in `fsck_ffs-linux/` | NetBSD `src` commit `fc84f23a9f95e77b78a34744f968003c8fdb8f3e` |
| Linux mount | QEMU 10.0.13 (TCG, no KVM) booting the Debian kernel with `ufs.ko` and `virtio_blk.ko` | Debian package `linux-image-6.12.122+deb13-amd64` 6.12.122-1; initramfs of busybox + the two modules (`scripts/mkinitrd.sh`) | SHA-256 of the .deb `0a8bcdd2e6177a15a3226a1e0e51b9b2d1d7b8f7a4c803fbcf934534f94350f1` |
| user-space reader (cross check) | same container | Sleuth Kit 4.12.1 (`fsstat`, `fls`, `icat`) | Debian trixie package |
| MVS | MVS/CE container, 1 emulated CPU | the test program `UFS1RD` (cc370 1.6.1, libc370 2.29.2), UFSD 1.6.0-dev built from `main` at `df3488a` | the image CRC-32 below |

The host kernel has no UFS driver (`CONFIG_UFS_FS` unset) and the host user has
no root, so the Linux mount runs in a virtual machine inside the container. The
versions, hashes and package names are in `data/host/tools.txt`.

`fsck_ffs` is not a Debian package. `fsck_ffs-linux/build.sh` compiles NetBSD's
own sources; `compat.h` adds the NetBSD macros glibc lacks, `stubs/` holds
empty or tiny stand-ins for kernel and disk headers an image check never
uses, `glue.c` replaces the disk-geometry, progress-bar and snapshot library
calls by no-ops. No NetBSD file is changed or copied into this repository. The
build was repeated from the committed files and gave a binary with identical
output.

## (a) The image, the checker, the mount

The image: 2 MiB, one cylinder group, 4096-byte blocks, 1024-byte fragments,
UFS1, big-endian. The tree (`scripts/make-image.sh` makes it):

| path | size | content |
|---|---|---|
| `hello.txt` | 28 | text |
| `dir1/note.txt` | 12 | text |
| `dir1/pattern.bin` | 20000 | byte i = (i*7+3) mod 251: four blocks and a fragment tail |
| `dir1/big.bin` | 70000 | byte i = (i*13+5) mod 253: needs the single indirect block |
| `C8 C5 D3 D3 D6 4B E3 E7 E3` | 18 | a file named `HELLO.TXT` **in EBCDIC** (the bytes are stored as given) |

```
$ makefs -t ffs -B be -o version=1,bsize=4096,fsize=1024 -M 2m -T 1700000000 ufs1-be.img tree
Calculated size of `ufs1-be.img': 2097152 bytes, 8 inodes
Extent size set to 4096
ufs1-be.img: 2.0MB (4096 sectors) block size 4096, fragment size 1024
	using 1 cylinder groups of 2.00MB, 512 blks, 32 inodes.
super-block backups (for fsck -b #) at:
 32,
Populating `ufs1-be.img'
Image `ufs1-be.img' complete
```

The image of record is `data/ufs1-be.img.gz` (SHA-256 of the unpacked image
`978bcf70bd03f70fa7fabdcef66a12c95d05ff87383d018c99ae7d9e0d350d90`, CRC-32
`AC346F12`). `makefs` is not byte-reproducible: it writes its in-core
pointers `fs_csp` and `fs_maxcluster` (superblock offsets 832 and 840 of its
64-bit layout, in the superblock and in its copy) as host-order, little-endian
bytes into the "big-endian" image, so two runs differ in 20 bytes, all in those
fields. They
are in-core values and no reader needs them; a UFSD-written image must not
copy them.

**Byte order**, `xxd` of the image (`data/host/checks.txt`):

```
00000000: 0000 0000 0000 0000 0000 0000 0000 0000      boot area (bytes 0-8191): unused, zero
00002000: 0000 0000 0000 0000 0000 0010 0000 0018      superblock at byte 8192: fs_sblkno = 16
00002010: 0000 001c 0000 0020 0000 0000 ffff ffff      fs_cblkno = 24, fs_iblkno = 28, fs_dblkno = 32
00002020: 6553 f100 0000 0800 0000 07df 0000 0001      fs_old_time = 0x6553f100 (2023-11-14), ... fs_ncg = 1
00002030: 0000 1000 0000 0400 0000 0004 0000 0005      fs_bsize = 4096, fs_fsize = 1024, fs_frag = 4
00002558: 0000 0000 0001 1954 0000 0000 0000 0000      fs_magic = 0x00011954 at 8192 + 1372 = 9564
```

The magic reads as `00 01 19 54`, most significant byte first: big-endian. On
a little-endian reader the same bytes read `0x54190100` (the "byte-swapped"
value that NetBSD and Linux look for).

**`fsck_ffs`** (read only), exit code 0:

```
$ fsck_ffs -n -f ufs1-be.img
ufs1-be.img is not a character device
CONTINUE? yes

** ufs1-be.img (NO WRITE)
** Swapped byte order
** File system is already clean
** Last Mounted on 
** Phase 1 - Check Blocks and Sizes
** Phase 2 - Check Pathnames
** Phase 3 - Check Connectivity
** Phase 4 - Check Reference Counts
** Phase 5 - Check Cyl groups
7 files, 101 used, 1914 free (2 frags, 478 blocks, 0.1% fragmentation)
```

("Swapped byte order" is the checker on a little-endian host saying it found
the other order.) As a control the checker is not blind: in a copy the link
count of inode 3 was changed from 2 to 7; `fsck_ffs -n` printed `LINK COUNT
DIR I=3 ... COUNT 7 SHOULD BE 2`, `UNRESOLVED INCONSISTENCIES REMAIN`, exit 2.
With `-y` it repaired the copy (`data/host/spare-words-fsck.txt`).

**Linux mount** (`data/host/vm-mount.txt`; the VM boots in about 6 s of
guest time under TCG):

```
== mount -t ufs -o ro,ufstype=44bsd /dev/vda /mnt
/dev/vda /mnt ufs ro,relatime,ufstype=44bsd,onerror=lock 0 0
/mnt:
drwxrwxr-x    3 1000     1000           512 Nov 14  2023 .
drwxrwxr-x    2 1000     1000           512 Nov 14  2023 dir1
-rw-rw-r--    1 1000     1000            28 Nov 14  2023 hello.txt
-rw-rw-r--    1 1000     1000            18 Nov 14  2023 ?????K???
/mnt/dir1:
-rw-rw-r--    1 1000     1000         70000 Nov 14  2023 big.bin
-rw-rw-r--    1 1000     1000            12 Nov 14  2023 note.txt
-rw-rw-r--    1 1000     1000         20000 Nov 14  2023 pattern.bin
28 08c5388a11ef2241491e7a0e4f452e8fb4c33db7322e2d5c6a0960c01ffd0217  /mnt/hello.txt
12 f957b19529906961933c5c30f8713c500a9bb5d9d0695c40d48c97a26a3594ec  /mnt/dir1/note.txt
20000 4fe4653c6da90440cf2b0942329f979584f3f49568bfd87045f5a50a523ae266  /mnt/dir1/pattern.bin
70000 11c9e327e6d9ace66394348d4baf1163cde0e41ef58d83c766f492bdc565f37b  /mnt/dir1/big.bin
== names as bytes: 310 305 323 323 326 K 343 347 343   (= C8 C5 D3 D3 D6 4B E3 E7 E3)
== mount -t ufs -o ro,ufstype=ufs1 /dev/vda /mnt
ufs: Invalid option: "ufstype=ufs1" or missing value
```

The four SHA-256 values equal those of the source files (`data/host/checks.txt`),
the names reach the reader byte for byte (a UFSD-written image will carry EBCDIC
names, which a host tool shows as bytes), uid and gid 1000 are the numeric ids
of the tree. Sleuth Kit reads the image in user space as well (`fsstat -f ufs1`,
`fls -r`, `icat`, same SHA-256 values), which is the way to look at an image
without root or a VM.

## (b) The same bytes on MVS

**Load.** The data set is `RECFM=U`, `LRECL=4096`, `BLKSIZE=4096`, 132 tracks of
a 3350 (four blocks per track; 128 are needed), allocated and written in binary through
mvsMF with the REST calls that `ufsd-utils upload` makes (`scripts/upload-image.sh`;
`ufsd-utils upload` itself reads a format 1 superblock and cannot take a UFS1
image):

```
allocate IBMUSER.UFS1.IMAGE: 132 tracks, RECFM=U, BLKSIZE=4096     HTTP 201
upload 2097152 bytes (512 blocks) in binary                         HTTP 204
```

One BDAM record is one 4096-byte block of the image, record n holds image bytes
n*4096 to n*4096+4095; the superblock (bytes 8192-16383) is records 2 and 3.

**Read.** `UFS1RD` (`src/ufs1rd.c`, 600 lines, read-only: BDAM `INPUT`) reads
records with `osdread`/`oscheck` and decodes the structures with plain 32-bit
loads. Job `UFS1RD` **JOB00044** (`data/mvs/read-JOB00044/`, JCL in
`jcl/read.jcl`), return code 4 because the last statement looks up a name
that does not exist, on purpose:

```
U UFS1RD: DD IMAGE open, BLKSIZE=4096 LRECL=4096 RECFM=C0
U > IMGSUM 512
U IMGSUM 512 records, 2097152 bytes, crc32=AC346F12            <- the host: crc32 AC346F12
U > SB
U super block starts at byte 8192 (record 2); first 64 bytes:
U 00002000: 00000000 00000000 00000010 00000018
U 00002010: 0000001C 00000020 00000000 FFFFFFFF
U 00002020: 6553F100 00000800 000007DF 00000001
U 00002030: 00001000 00000400 00000004 00000005
U fs_magic at super block + 1372 (byte 9564), 16 bytes:
U 00002558: 00000000 00011954 00000000 00000000
U fs_magic     = 0x00011954   (UFS1 magic 0x00011954, read as a big-endian word)
U fs_bsize     = 4096          U fs_fsize     = 1024          U fs_frag      = 4
U fs_iblkno    = 28            U fs_ncg       = 1             U fs_ipg       = 32
U fs_fpg       = 2048          U fs_nindir    = 1024          U fs_inopb     = 32
U fs_size      = 2048 fragments                               U fs_old_inodefmt = 2 (2 = 4.4BSD inodes)
U > INO 2
U inode 2 at byte 28928:
U 00000000: 41FD0003 00000000 00000000 00000200
...
U   mode 040775 nlink 3 size 512 uid 1000 gid 1000 blocks 2
U > LS /
U directory / = inode 2, 512 bytes
U   ino  3 ... namlen  4  64697231  as ASCII "dir1"        mode 040775 size 512
U   ino  4 ... namlen  9  68656C6C6F2E747874  as ASCII "hello.txt"  mode 100664 size 28
U   ino  5 ... namlen  9  C8C5D3D3D64BE3E7E3  as EBCDIC "HELLO.TXT"  mode 100664 size 18
U > CAT /hello.txt
U | Hello from UFS1 big-endian.
U > SUM /dir1/big.bin
U SUM /dir1/big.bin size=70000 crc32=C36CD3C4
U   logical block 12 comes from the single indirect block at fragment 108: fragment 112
U > PATTERN /dir1/big.bin 13 5 253
U PATTERN /dir1/big.bin size=70000 byte[i]=(i*13+5)%253 mismatches=0 OK
```

(The full output, including the other files, is in the data directory; `...`
marks lines left out here.) Host and MVS agree on every value that can be compared:

| what | MVS (JOB00044) | host (`data/host/checks.txt`) |
|---|---|---|
| CRC-32 of the 512 records / of the image file | `AC346F12` | `AC346F12` |
| `hello.txt` 28 bytes, CRC-32 | `962D0C17` | `962D0C17` |
| `dir1/note.txt` 12 bytes | `E472FF82` | `E472FF82` |
| `dir1/pattern.bin` 20000 bytes | `AB846D26`, pattern mismatches 0 | `AB846D26` |
| `dir1/big.bin` 70000 bytes | `C36CD3C4`, pattern mismatches 0 | `C36CD3C4` |
| `fs_magic`, `fs_bsize`, `fs_fsize`, `fs_ipg`, `fs_fpg` | `0x00011954`, 4096, 1024, 32, 2048 | `fsstat`: block 4096, fragment 1024, inodes per group 32, fragments per group 2048 |

Control, format 1 with the same block size: the same program on the format 1
disk `UFSD.SCRATCH` (`PS`, `RECFM=U`, `BLKSIZE=4096`, the same attributes as the
image) says `not a big-endian UFS1 super block: fs_magic=00000000 at byte 9564`
and ends with return code 8 (JOB00043). The program tells the two formats apart
and does not misread either.

Practical notes for the code that will read UFS1 on MVS:

- Directory entries are `d_ino` (4), `d_reclen` (2), `d_type` (1), `d_namlen`
  (1), name; a directory is built of 512-byte chunks. Everything above was
  parsed with `be32`/`be16` over a record buffer, with no alignment trouble, and
  any 128-byte inode lies inside one record (the inode table starts at fragment
  28 and 4096 is a multiple of 128).
- A block address in an inode is a **fragment** number: byte offset =
  fragment x `fs_fsize`. With one BDAM record per 4096-byte block (the
  recommendation of question 1) a fragment lies in record `byte/4096` at offset
  `byte%4096`, and a run of fragments never crosses a record.
- The tail of `pattern.bin` (fragment 56 to 59: 20000 - 4 x 4096 = 3616 bytes)
  is stored in fragments, as UFS1 does for files of up to 12 blocks;
  `big.bin` (more than 12 blocks) is mapped by `db[]` = fragments 60, 64, ...
  104, then the single indirect block at fragment 108, whose first entry is
  fragment 112 (logical block 12).

## (c) UFSD 1.6 and the data set

The MVS/CE container ships UFSD 1.4.0. For this run the 1.6.0-dev modules were
built from `main` (`df3488a`, banner `UFSD000I UFSD 1.6.0-DEV (DF3488A)`, LIBC370
2.29.2) and copied into the library the started task runs from (JOB00037;
`jcl/swap.jcl`); UFSD 1.4.0 was stopped first and not used again. The
data set `IBMUSER.UFS1.IMAGE` is the one from (b). Three configuration members
(`cfg/`) in `SYS2.PARMLIB`, each started with `S UFSD,M=...`:

**A: a read-only mount next to a format 1 disk**, STC00042
(`data/mvs/ufsd-A-STC00042/`):

```
UFSD000I UFSD 1.6.0-DEV (DF3488A) STARTING
UFSD060I MOUNTED UFSD.ROOT ON / (ROOT)
UFSD060I MOUNTED UFSD.SCRATCH ON /tmp (RW)
UFSD044E UFD00003: NOT A VALID UFS DISK (TYPE=0000)
UFSD123W CANNOT MOUNT DSN=IBMUSER.UFS1.IMAGE ON /ufs1
UFSD040I 2 FILESYSTEM(S) MOUNTED
UFSD001I UFSD 1.6.0-DEV READY -- 2 DISKS, 78K CSA, 64 SESSIONS, 256 FILES
F UFSD,MOUNT LIST
UFSD068I 2 FILESYSTEM(S) MOUNTED:
UFSD069I   /             DSN=UFSD.ROOT                                     RO
UFSD069I   /tmp          DSN=UFSD.SCRATCH                                  RW
```

`UFSD.SCRATCH` is format 1, `PS`, `RECFM=U`, `BLKSIZE=4096`, the same attributes
as the image, and mounts; the image is refused with `TYPE=0000`.

**B: the same as a read/write mount**, STC00043: identical messages
(`UFSD044E`, `UFSD123W`, 2 file systems mounted). The mode makes no difference.

**C: the data set as the root file system**, STC00044:

```
UFSD044E UFD00001: NOT A VALID UFS DISK (TYPE=0000)
UFSD061E CANNOT MOUNT ROOT FILESYSTEM -- SHUTTING DOWN
UFSD098I UFSD SHUTTING DOWN
UFSD095I SSCT DEREGISTERED
UFSD036I SSI ROUTER UNLOADED
UFSD096I CSA FREED
UFSD099I UFSD SHUTDOWN COMPLETE
IEF404I UFSD - ENDED
```

No abend, no dump, SSCT and CSA released (`F UFSD,MOUNT LIST` afterwards:
`IEE341I UFSD NOT ACTIVE`).

**Nothing was written to the data set.** After A, and again after A, B and C,
`UFS1RD IMGSUM 512` gives `crc32=AC346F12` (JOB00041, JOB00042), the CRC-32 of
the file that was loaded.

**Why it refuses** (`src/ufsd#ini.c:226-232`): UFSD reads record 0 and
accepts the disk only if its first two bytes are 2 and the next two are the
complement (`type + check = 0xFFFF`). UFS1 leaves bytes 0-8191 unused, and
`makefs` writes zeros, so `TYPE=0000`. UFSD 1.x does not know the UFS1 magic.
The refusal is therefore clean for what was measured, but it rests on the boot
area being zero. An image with other contents there is refused as well (with
another `TYPE=`); only a first word of exactly `0002 FFFD` would be taken for
a format 1 disk and misread. A boot block that a BSD tool might write into a
real disk's boot area was not tried. If that matters for 2.0, the fallback in
plan B.3 (UFSFMT writes a boot block that format 1 rejects) costs nothing; it
is not needed for the images measured here.

## (d) Where the code page of a format 1 inode goes

Format 1 has `UINT16 codepage` at inode offset 0x32. UFS1's inode is 128 bytes,
every field is taken, and these are the words with no job in a 4.4BSD inode
(`di_*` names of NetBSD's `sys/ufs/ufs/dinode.h`; offsets from
`data/host/offsets.txt`):

| bytes | name | what the source says |
|---|---|---|
| 4-7 | `di_oldids[2]` | old 16-bit uid/gid of the pre-4.4 inode format. `fsck_ffs` rewrites them (to 0xFFFF) only when it converts such a file system (`-c 2` and `fs_old_inodefmt` below 2: `setup.c:413`, `pass1.c:407`); `fs_old_inodefmt` of a UFS1 image from `makefs` is 2. |
| 120-127 | `di_modrev` (NetBSD), `di_spare[2]` (4.4BSD) | In the NetBSD tree `i_modrev` exists only in memory; nothing in `sys/ufs`, `sbin/fsck_ffs` reads or writes the on-disk field. |

**Recommendation: put the code page in the word at bytes 120-123**
(unsigned 32-bit, big-endian, the value is the CCSID such as 37, 273, 500,
1047; 0 = system default as in format 1) and keep 124-127 reserved. What was
measured with the value 37 planted in all seven inodes
(`scripts/spare-words.py`, `data/host/spare-words-fsck.txt`):

| test | result |
|---|---|
| `fsck_ffs -n -f`, `fsck_ffs -n -f -c 2` | clean, no message |
| `fsck_ffs -y -f` on a copy with a real error (wrong link count), repaired | words 120-123 still `00000025` in all inodes afterwards; the repair rewrote inode 3 |
| Linux 6.12 `mount -t ufs -o ro,ufstype=44bsd` | mounts, lists, same SHA-256 for all files, with the value in bytes 120-123 and with it in bytes 4-7 |
| `UFS1RD INO 2`, `INO 4` on MVS (JOB00045) | `words[120..127] = 00000025 00000000` |
| `fsck_ffs -y -f -c 2` with the value in bytes 4-7 | kept (the file system is already 4.4BSD format; the source shows the rewrite only for the old format) |

Why 120 and not 4-7: both survived every test here, but `di_oldids` is a field
with a defined meaning that a tool converting an old file system rewrites,
while 120-127 has none in anything that was read. The cost of 120: NetBSD
names the field `di_modrev`; if a future NetBSD stored it, a NetBSD tool could
write a value there. In the NetBSD sources used here it never does (`i_modrev`
is initialised from the clock in `ufs_vnops.c:2215` and never stored). FreeBSD
and OpenBSD were **not** checked; their kernels and `fsck` were not available
here. 4-7 is the fallback if 120-123 should ever clash.

A code page in the inode matters only for file contents; names are stored as
UFSD receives them (plan B.4). The measurements say nothing about how UFSD
should use the value.

## What this does not answer

- **Only a small image.** One cylinder group, 2 MiB, 4096/1024. Several
  cylinder groups, other block sizes (the reader requires `bsize` 4096), a
  triple indirect block and the 64-bit size above 4 GiB were not built or read.
- **`makefs` is the MirBSD/Debian fork** of NetBSD's `makefs`, not the NetBSD
  program built from source. `fsck_ffs` and Linux are independent
  implementations that accepted its output; an image that **UFSD** writes is
  not tested (part of the production work, plan B.7).
- **No FreeBSD and OpenBSD tools.** The claims about them above are not
  measured.
- **Linux mounted read-only only.** Read/write mounts of such an image were not
  tried.
- **The first record of a data set that carries UFS1 boot code** (see (c)).
- **BDAM speed** is question 1's subject, not measured here.
- **The test program is a spike**: single-record cache, no triple indirect,
  names compared as ASCII bytes through a translation of the printable range,
  sizes below 4 GiB.

## Repeating

Tools, in a Debian trixie container with network (nothing on the host):

```sh
apt-get install -y ca-certificates git build-essential libbsd-dev qemu-system-x86 busybox-static xz-utils kmod cpio sleuthkit xxd
apt-get download makefs && dpkg -i makefs_*.deb
apt-get download linux-image-6.12.122+deb13-amd64 && dpkg -x linux-image-*.deb kernel/
git clone --filter=blob:none --sparse --depth 1 https://github.com/NetBSD/src.git netbsd-src
git -C netbsd-src sparse-checkout set sbin/fsck_ffs sbin/fsck sbin/dump sys/ufs sys/kern sys/sys lib/libprop lib/libutil
fsck_ffs-linux/build.sh $PWD/netbsd-src $PWD/build
scripts/make-image.sh img                       # tree and ufs1-be.img
scripts/host-checks.sh img/ufs1-be.img img/tree build/fsck_ffs
scripts/mkinitrd.sh kernel build/initrd.gz
scripts/vm-mount.sh kernel build/initrd.gz img/ufs1-be.img
python3 -I scripts/spare-words.py img/ufs1-be.img img/t-modrev.img modrev 37
```

MVS, in a throwaway MVS/CE container (`mvsce-target up`, no `--host`; the
scripts refuse any address but loopback):

```sh
mbt build && mbt deploy --target env --reallocate        # UFS1RD.DEV.LINKLIB
scripts/upload-image.sh img/ufs1-be.img IBMUSER.UFS1.IMAGE
scripts/runjob.sh jcl/read.jcl out/read                  # (b)
scripts/runjob.sh jcl/imgsum.jcl out/imgsum              # image unchanged?
# (c): in the UFSD repository root, mbt build --all && mbt deploy --target env, then
scripts/runjob.sh jcl/swap.jcl out/swap                  # UFSD stopped first
scripts/put-member.sh 'SYS2.PARMLIB(UFSDPRMA)' cfg/UFSDPRMA   # and B, C
scripts/ufsd-cycle.sh UFSDPRMA out/startA.txt
```

The structure offsets used in `ufs1rd.c` come from `scripts/offsets.c`
(`gcc -include fsck_ffs-linux/compat.h -I... scripts/offsets.c`, output in
`data/host/offsets.txt`).

## Files

| path | content |
|---|---|
| `src/ufs1rd.c`, `mbt.toml` | the test program (own mbt project; nothing links it into UFSD) |
| `jcl/` | `read.jcl` (b), `imgsum.jcl`, `words.jcl` (d), `swap.jcl` (c) |
| `cfg/UFSDPRM[ABC]` | the UFSD configuration members of (c) |
| `scripts/` | image, checks, VM, `spare-words.py`, `inode-words.py`, MVS helpers (`runjob.sh`, `upload-image.sh`, `put-member.sh`, `console.sh`, `ufsd-cycle.sh`, `getspool.sh`), `offsets.c` |
| `fsck_ffs-linux/` | the glue that builds NetBSD's `fsck_ffs` on Linux |
| `data/ufs1-be.img.gz` | the image of record; `ufs1-be-modrev37.img.gz` the copy with 37 in bytes 120-123 |
| `data/host/` | `tools.txt` (versions, checksums, commit), `checks.txt` (xxd, `fsck_ffs`, Sleuth Kit), `vm-mount.txt` (Linux mounts), `spare-words-fsck.txt`, `offsets.txt` |
| `data/mvs/` | the spool of every job and the console lines of every UFSD start named above |

Jobs between the ones named were mbt's deploy jobs and two pilots: JOB00035 ran
an earlier build of `UFS1RD` (before the `IMGSUM` statement and a line-feed
fix; same results otherwise), JOB00038 ran before the new build was deployed
(`unknown statement`). Neither is used.
