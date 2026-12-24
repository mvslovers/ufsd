#import "../bookmaster/bookmaster.typ": *

= Limits and Disk Format <ref-lim>

#idx("limits")
This chapter collects the fixed limits of UFSD (ufsd) 2.0.0, describes the
layout of a disk as far as an operator needs it, and lists the return codes
that UFSD gives to its clients. Where a limit is checked, the message is named.

== Limits <ref-lim-limits>

#tab(caption: [The limits of UFSD 2.0.0])[
  #table(columns: (2.3in, 0.9in, 1fr),
    [Item], [Limit], [Notes],
    [File systems mounted], [64], [Including the root. At most 63 further
      file systems fit. The console command
      #cmd("MOUNT") on a full table gets
      #cmd("UFSD061E MOUNT: DISK TABLE FULL (64 SLOTS)"). Releases before
      2.0.0: 16.],
    [#cmd("MOUNT") statements in the member], [63], [The 64th and every later one gets
      #cmd("UFSD101W PARMLIB: TOO MANY MOUNT STATEMENTS (MAX 63)") and is skipped.
      Releases before 2.0.0: 16.],
    [Sessions], [64], [One session for each client program.],
    [Open files in a session], [64], [The count is shown as #cmd("FDS=n/64") by
      #cmd("SESSIONS"). Open directories (#cmd("ufs_diropen")) count as files.],
    [Open files in all sessions], [256], [The table of open files. Open
      directories count, too. #cmd("ufs_fopen") gets #cmd("UFSD_RC_NOREQ") and
      #cmd("ufs_diropen") returns NULL when it is full.],
    [Request blocks], [32], [In the common storage. #cmd("STATS") shows how many
      are free.],
    [Buffers of 4096 bytes], [16], [In the common storage. They carry the data of
      reads and writes.],
    [Block buffers], [64], [Release 2.0.0 and later, for file systems of format 2 that are mounted read/write.
      The default is 8. The limit is the parameter #cmd("BLKBUF") of #cmd("ROOT")
      (@ref-cfg-blkbuf); a larger value is cut to 64 with #cmd("UFSD162W").],
    [Group buffers], [64], [Release 2.0.0 and later, for file systems of format 2 that are mounted read/write.
      The default is 8. The limit is the parameter #cmd("CGBUF") of #cmd("ROOT")
      (@ref-cfg-cgbuf); a larger value is cut to 64 with #cmd("UFSD164W").],
    [Entries of the trace table], [256], [The oldest entry is overwritten.],
    [Queued console requests], [5], [The start request and four #cmd("MODIFY")
      commands.],
    [Length of a #cmd("MODIFY") command], [63], [Longer text is cut.],
    [Length of a line of the member], [511], [Longer lines are split, and the rest
      is read as a new line.],
    [Length of a value in parentheses], [255], [],
    [Length of #cmd("DSN()")], [44], [Longer values are cut.],
    [Length of #cmd("PATH()")], [127], [Longer values are cut.],
    [Length of #cmd("OWNER()")], [8], [Longer values are cut.],
    [Length of a file name], [59, on format 2 255], [On a file system of format 1, a longer name is not found, and a client gets the return code 28 (NOFILE), also when it wants to create the file. From release 2.0.0 the code is 64 (NAMETOOLONG), for a name anywhere in a path. A file system of format 2 (release 2.0.0 and later) holds names of up to 255 characters. #cmd("ufs_statfs") says which: the field #cmd("namemax").],
    [Symbolic links in one path], [8], [From release 2.0.0. The links are counted over the whole path, those in the directory part, the one in the last name and those that a target crosses. The ninth gives the return code 76 (LOOP). A path that grows to 512 characters or more while its links are replaced gives 64 (NAMETOOLONG) (@ref-lib-links).],
    [Length of the target of a symbolic link], [253], [From release 2.0.0, for a link that #cmd("ufs_symlink") makes: target and path have 254 characters together at most. #cmd("ufs_readlink") answers a target of up to 255 characters.],
    [Length of a path in a request], [255], [The client library sends a path of up
      to 255 characters whole and refuses a longer one before it sends any
      request. #cmd("ufs_chgdir"), #cmd("ufs_mkdir"), #cmd("ufs_rmdir"),
      #cmd("ufs_remove") and #cmd("ufs_stat") return 20 (INVALID) for a path of 256
      characters or more\; the first four also set #cmd("last_rc"). #cmd("ufs_diropen")
      returns NULL. From release 2.0.0, #cmd("ufs_lstat") is like #cmd("ufs_stat")
      and #cmd("ufs_readlink") like #cmd("ufs_remove"). #cmd("ufs_fopen") takes 255
      characters from release 2.0.0 (251 before) and returns NULL for a longer path. UFSD 1.5.0 cut a path of 256 characters or more to 255
      in #cmd("ufs_chgdir"), #cmd("ufs_mkdir"), #cmd("ufs_rmdir") and
      #cmd("ufs_remove") and sent it with its 256th character in place of the
      terminating null\; UFSD 1.5.1 and later refuse it. Release 2.0.0 and later:
      the two paths of #cmd("ufs_rename") and #cmd("ufs_link") together may have
      254 characters, the path of #cmd("ufs_utime") 235, and #cmd("ufs_statfs")
      takes 255\; a longer one gets 20 (INVALID) from the library. Keep paths well
      below 250 characters.],
    [Links of a file], [65535], [The link count is 16 bits. #cmd("ufs_link") of
      a file with 65535 links gets the return code 84 (MLINK). Release 2.0.0 and
      later.],
    [Entries in a directory], [limited as a file is], [A directory is held in
      blocks as a file is (@ref-lim-file) and grows by one block when no entry
      is free. A block holds _b_/64 entries, the entries "." and ".." included.
      At 4096 the 16 direct blocks and the single indirect block, 1040 blocks
      together, hold 66 560 entries, and the double indirect block adds more. A
      name is searched from the first block on, so the time to find a name grows
      with the size of the directory. When the disk has no free block for the
      next one, the creation gets the return code 44 (no space). UFSD releases before
      2.0.0 held the 16 direct blocks only: 1024 entries at 4096, and the
      1025th got the return code 44, also when the disk was empty.],
    [Inodes in a file system], [fixed at format], [Set by #cmd("INODES") of
      #cmd("UFSFMT"). A directory takes an inode, too.],
    [Blocks in a file system], [not fixed], [#cmd("UFSFMT") refuses an extent of 1048576 blocks or more
      (#cmd("UFSFMT24E")), a safeguard of the program.],
    [Block size], [a power of two from 512 to 8192, on format 2 from 4096], [On format 1: 512, 1024, 2048, 4096 or 8192. The default is 4096. A file system of format 2 has the block size of its data set, a power of two of 4096 or more (@ref-lim-format2). UFSD takes the block size
      from the data set label at the mount; a data set whose label differs from
      the block size of the disk fails the mount with #cmd("UFSD062E") and
      #cmd("UFSD124E") (on format 2 with #cmd("UFSD124E") alone).],
    [Size of a file], [(16 + _b_/4 + (_b_/4)²) × _b_, at most 4 GB − 1], [_b_ is
      the block size. At 4096 the limit of 4 294 967 295 bytes applies. See
      @ref-lim-file. On a file system of format 2 a file has 12 direct blocks and
      the single, the double and the triple indirect block, which is more than 4 GB
      at 4096\; UFSD cannot read a file of 4 GB or more (@ref-lim-format2).],
  )
]

The values in parentheses, the lengths of #cmd("DSN()"), #cmd("PATH()") and
#cmd("OWNER()"), and the other rules of the member are in @ref-cfg.

=== The Work of the Server <ref-lim-work>

UFSD handles one request at a time. The requests of all clients are queued
and served in turn, so a slow disk delays every client. UFSD does not lock
files. Each request is served whole, but two clients that write the same file
are not kept apart.

The pools in the common storage are fixed. If all 32 request blocks are in
use, a client gets the return code 4 and has to try again. The same code
answers a request for which a session, an open file or a file descriptor is
needed and the table is full.

=== The Size of a File <ref-lim-file>

#idx("file size")
A file is held in 16 direct blocks, one single indirect block and one double
indirect block (release 2.0.0 and later). An indirect block is a block of block
numbers, four bytes each, so it points to _b_/4 blocks. The single indirect
block points to _b_/4 data blocks. The double indirect block points to _b_/4
single indirect blocks, and each of these points to _b_/4 data blocks. The
largest file therefore has (16 + _b_/4 + (_b_/4)²) blocks. The size of a file
is a 32-bit number in the inode, so a file also ends at 4 294 967 295 bytes
(4 GB − 1). The triple indirect block is not used.

#tab(caption: [The largest file for each block size])[
  #table(columns: (1in, 1.6fr, 1fr),
    [Block size], [Largest file], [UFSD before 2.0.0],
    [512], [8 462 336 bytes (8.07 MB)], [73 728 bytes (72 KB)],
    [1024], [67 387 392 bytes (64.3 MB)], [278 528 bytes (272 KB)],
    [2048], [537 952 256 bytes (513 MB)], [1 081 344 bytes (1.03 MB)],
    [4096], [4 294 967 295 bytes (4 GB − 1)], [4 259 840 bytes (4.06 MB)],
    [8192], [4 294 967 295 bytes (4 GB − 1)], [16 908 288 bytes (16.1 MB)],
  )
]

A write that would pass the largest size of the file gets the return code 44
(no space), also when the disk is not full. A write goes to UFSD in pieces
of up to 4096 bytes. A piece that would pass 4 294 967 295 bytes is refused as
a whole and nothing of it is written, so such a file ends up to 4095 bytes
short of the limit. A disk of 4096-byte blocks is smaller than 4 GB, because
#cmd("UFSFMT") refuses an extent of 1048576 blocks or more
(@ref-lim-limits).

A block that cannot be read is an error, not the end of the file: when UFSD
cannot read an indirect block of a file, #cmd("ufs_fread") and #cmd("ufs_fwrite") end
with the return code 52 (IO). UFSD releases before 2.0.0 ended such a read short,
without an error.

UFSD gives the blocks of the double indirect block back when a file is removed
and when an existing file is opened for writing, which empties it, and
#cmd("ufs_rmdir") does the same for a directory. The scan of the free blocks and
#cmd("F UFSD,REBUILD") (@ref-cmd-rebuild) count the double indirect block, each
single indirect block that it lists, and every block listed in those as used.

#note[*An earlier release and a file past the single indirect block.* The disk
format does not change (@ref-lim-format), but UFSD releases before 2.0.0 do not follow
the double indirect block. They read a file only up to the end of the range of
the single indirect block (4.06 MB at the block size 4096), as if it had a hole
there (@ref-lim-hole), and a directory only through its 16 direct blocks. Their
scan of the free blocks (#cmd("F UFSD,REBUILD"), and the write that finds the
list empty) does not mark the blocks behind the double indirect block as used,
so it can give them to other files. Do not mount a file system that holds such a
file or directory with an earlier release. Remove the file or the directory
first.]

#idx("ufsd-utils")
The host tool ufsd-utils makes such files and directories, too: from its release
2.0.0 it writes and reads the double indirect block on a disk of format 1, as
UFSD does, and it also uses the triple indirect block, which UFSD does not follow (on
format 1 a file reaches it only at a block size below 4096, past the range of
the double indirect block). Earlier releases of ufsd-utils refused a
file past the single indirect block and a directory past 16 blocks.

=== Holes in a File <ref-lim-hole>

#idx("hole")
#idx("sparse file")
From release 2.0.0 a file can have holes. A hole is a range inside the size of the
file for which the file holds no block: the entry for it, in the inode or in an
indirect block, is 0 (@ref-lim-format). A hole reads as zeros and takes no
block, so a file can be larger than the blocks it holds. #cmd("ufs_ftruncate")
(@ref-lib-ftruncate) makes a hole when it sets a longer size, and so does a write
at a position past the end of a file whose size was cut. A write into a hole takes
a block for the part it touches, and #cmd("ufs_fread") reads zeros through a hole
up to the size of the file. UFSD releases before 2.0.0 ended the read at the first entry
of 0.

The blocks that a shorter size gives back are free at once. The field
#cmd("bfree") of #cmd("ufs_statfs") (@ref-lib-statfs), which is the second number
after #cmd("FREEBLK=") in #cmd("UFSD018I"), shows them. In a test with a build of the source tree that was 1.7.0-dev then, a
file of 100 MB was written on a file system of 4096-byte blocks. The file system
had 26189 blocks free before and 563 after the write, so the file held 25626
blocks, the data blocks and the indirect blocks. After the file was cut to 0 bytes
and removed, the file system had 26189 blocks free again. A longer size takes no
block.

The disk format does not change (@ref-lim-format). A disk that UFSD 2.0.0 has
written, with holes in files, can be mounted by an earlier release. There a hole
inside a file ends the read: it stops at the first entry of 0, as at the end of
the file, and the rest of the file is not seen.

== Free Space <ref-lim-free>

#idx("free space")
Two things can run out on a file system: the data blocks and the inodes. A
write that finds no free block gets the return code 44. The creation of a file
or a directory that finds no free inode gets the return code 48. Both counts
are in the superblock of the disk, and #cmd("STATS") shows them with
#cmd("UFSD018I") (@ref-cmd-stats). The number of inodes is fixed at the format
of the disk, and so is the number of blocks. Only a larger disk helps, and a
larger disk is a new file system that you fill with the files of the old one.

The superblock holds a cache of up to 51 free block numbers and up to 64 free
inode numbers. The two numbers after #cmd("FREEBLK=") in #cmd("UFSD018I") are
the number of entries in the cache and the total number of free blocks. Read
the free space from the second number.

#idx("end mark")
The first entry of the cache of free blocks can be a 0, the end mark of the
list. It says that no chain block follows: when the entries above it are used
up, UFSD scans the inodes for free blocks instead of reading a block as a chain.
A scan of release 1.5.3 and later (#cmd("F UFSD,REBUILD"), or a write that finds the list
empty) writes the mark and then up to 50 blocks, and a block freed into an
empty cache is put above a mark as well. So the number of entries counts the
mark, and 51 entries are 50 blocks. #cmd("UFSFMT") does not write the mark. The
free blocks of a new disk are in chain blocks (@ref-lim-format) that UFSD reads
as chain blocks. A cache that a scan of an earlier release built has no mark, and UFSD rebuilds it
at the first read/write mount of the file system: the mount scans as REBUILD does and
writes the mark (#cmd("UFSD158I")). So the first read/write mount of a new disk scans, too. A read-only mount does not scan and does not write.

#note[*Removed inodes* (ufsd\#130): UFSD 1.5.1 clears the inode of a removed
file or directory on the disk, so the cache refill and #cmd("F UFSD,REBUILD")
find it again. UFSD 1.5.0 and earlier did not clear it, and once more than 64
inodes had been freed since the start, the cache could not hold the others and
they were lost for good. On a file system with 126 free inodes, after creating
125 files in one directory and removing them again, #cmd("STATS") showed 64 of
126 inodes free, and the next run created only 63 files. After
#cmd("F UFSD,REBUILD") the count was 0 of 126, and every later create got the
return code 48. UFSD 1.5.1 and 1.5.2 do not repair a disk that has lost inodes under an
earlier release: such an inode still has its mode on the disk and has no
directory entry, so #cmd("F UFSD,REBUILD") does not find it. Only a new format
with #cmd("FORCE") (UFSD stopped) gives these inodes back.]

== The Layout of a Disk <ref-lim-format>

#idx("disk format")
The format of a disk of format 1 is that of the earlier product ufs370, and the
tool ufsd-utils writes the same format. A disk of format 2 is described at the
end of this section (@ref-lim-format2). The layout of
format 1 is:

#tab(caption: [The blocks of a UFSD disk])[
  #table(columns: (1.4in, 1fr),
    [Block], [Content],
    [0], [The boot block. It makes the data set a file system, and it is written
      last by #cmd("UFSFMT").],
    [1], [The superblock, 512 bytes at the start of the block.],
    [2 to the first data block − 1], [The inode list: 128 bytes for each inode.
      At least two blocks.],
    [The data blocks], [The rest. They hold the directories, the files, the
      indirect blocks and the chain blocks of the free list.],
  )
]

The inode with the number 1 is reserved, and the root directory is the inode
with the number 2. A UFSD disk is a BDAM data set with fixed-size blocks, and
the numbers above are block numbers (sectors) of that data set, counted from 0.
The block that holds the root directory is not always the first data block:
see @ref-fmt-geometry.

=== The Boot Block

#tab(caption: [The boot block])[
  #table(columns: (1in, 0.9in, 1fr),
    [Offset], [Length], [Content],
    [0], [2], [The type of the disk, 2 for a UFS disk.],
    [2], [2], [The complement of the type (hex FFFD). A disk whose type and
      complement do not add up to FFFF is refused with #cmd("UFSD044E").],
    [4], [2], [The block size.],
    [8], [8], [The time of the creation.],
    [16], [8], [The time of the last update.],
    [24], [1], [The version of the extension, 1.],
  )
]

=== The Superblock

#tab(caption: [The superblock, with the offsets in hexadecimal])[
  #table(columns: (0.8in, 0.8in, 1fr),
    [Offset], [Length], [Content],
    [000], [4], [The first data block.],
    [004], [4], [The number of blocks of the disk.],
    [008], [1], [The lock byte of the free blocks. #cmd("UFSFMT") writes 0;
      UFSD 2.0.0 neither sets nor reads it.],
    [009], [1], [The lock byte of the free inodes. The same.],
    [00A], [1], [The flag: modified.],
    [00B], [1], [The flag: read only.],
    [00C], [4], [The time of the last update. #cmd("UFSFMT") writes 0;
      UFSD 2.0.0 neither sets nor reads it.],
    [010], [4], [The total number of free blocks.],
    [014], [4], [The total number of free inodes.],
    [018], [4], [The time of the creation. The same as 00C.],
    [01C], [4], [The number of entries in the cache of free blocks. It counts
      the end mark.],
    [020], [204], [The cache of free blocks, 51 entries. The first entry is 0
      when it is the end mark.],
    [0EC], [4], [The number of entries in the cache of free inodes.],
    [0F0], [256], [The cache of free inodes, 64 entries.],
    [1F0], [4], [The number of inodes in a block.],
    [1F4], [4], [The block size as a shift count (12 for 4096).],
    [1F8], [4], [The block where the inode list begins.],
    [1FC], [4], [The block where the last scan for free blocks stopped. UFSD
      sets it during the scan and writes it with the rest of the superblock,
      so the value reaches the disk; UFSD 2.0.0 never reads it, and
      #cmd("UFSFMT") writes 0.],
  )
]

The times of the superblock are not set by #cmd("UFSFMT"); it keeps the times
in the boot block.

=== The Inode

#tab(caption: [The inode, 128 bytes])[
  #table(columns: (0.8in, 0.8in, 1fr),
    [Offset], [Length], [Content],
    [000], [2], [The mode: the type (directory, regular file or, from release
      2.0.0, symbolic link) and the permission bits.],
    [002], [2], [The number of links: of a file, the number of its names\; of a
      directory, 2 plus its subdirectories (release 2.0.0 and later). A file
      that has lost its last name while it was open has the count 0 and keeps its
      mode, until the last close or the next mount (@ref-stc-unlinked).],
    [004], [4], [The size of the file in bytes.],
    [008], [8], [The time of the creation.],
    [010], [8], [The time of the last modification.],
    [018], [8], [The time of the last access.],
    [020], [9], [The owner, with a terminating zero.],
    [029], [9], [The group, with a terminating zero.],
    [032], [2], [The code page, 0 for the default.],
    [034], [76], [Nineteen block numbers: sixteen direct blocks, the single
      indirect block and the double indirect block. The last one, for a triple
      indirect block, is not used. An entry of 0 inside the size of the file is a
      hole (@ref-lim-hole).],
  )
]

The mode, the owner and the group are information only. UFSD makes no check
of them for any access. Whether a client may write is decided by the mode of
the mount (read only or read/write) and by the #cmd("OWNER()") of the mount
(@ref-cfg-access).

#idx("symbolic link", "disk format")
The type is the upper four bits of the mode: hex 4000 for a directory, hex 8000
for a regular file and, from release 2.0.0, hex A000 for a symbolic link. The
inode of a symbolic link has the mode hex A1FF (type A000 and the permissions
0777), one link, and in the size the length of the target in bytes. The first
block number holds the target: one block, whose first bytes are the target
without a terminating zero, as the client gave it. A link of 253 characters or
fewer takes one block of any block size from 512. UFSD reads a link whose size
is more than 255 or more than a block, whose block number is 0 or whose target
holds a zero byte as a damaged link and gives the return code 52 (IO). A link
of the size 0 gives 28 (NOFILE). The format of the disk does not change: UFSD
of an earlier release treats such an inode as a file of that size and does not
follow it.

=== The Directory Entry

A directory is a file of entries of 64 bytes each: a four-byte inode number
(0 for a free entry) and a name of at most 59 characters, followed by a
terminating zero.

=== The Layout of a Disk of Format 2 <ref-lim-format2>

#idx("format 2", "disk format")
#idx("UFS1", "disk format")
Release 2.0.0 and later. A disk of format 2 is a file system UFS of 4.4BSD
(UFS1) with 32-bit user and group numbers, written by UFSFMT or by a host tool
with its numbers in big-endian order. UFSD reads it, and writes it when it is
mounted read/write (@ref-lim-format2-write). The data set is
a BDAM data set whose record is one block of the file system. The block is cut
into fragments (the units of the addresses on the disk): #cmd("fs_frag")
fragments of #cmd("fs_fsize") bytes. UFSD reads every number from the bytes of
the block, one byte at a time, so that nothing depends on how a structure is
laid out.

#idx("ufsd-utils", "format 2")
*The tools.* Five programs deal with a disk of format 2. UFSD writes it when the
mount is read/write (@ref-lim-format2-write). The others are:

#tab(caption: [The tools for a disk of format 2])[
  #table(columns: (1.3in, 1fr),
    [Tool], [What it does],
    [#cmd("UFSFMT")], [On MVS. Formats a data set as format 2, which is its default
      (@ref-fmt). The groups of its disks are cut into cylinders of 1 MB, and a
      group is #cmd("GROUPSIZE") cylinders. The disk has no cluster maps.],
    [#cmd("ufsd-utils")], [On a host, from its release 2.0.0. #cmd("create") writes an
      image of format 2 unless it is told #cmd("--format 1"). #cmd("convert") reads
      an image of format 1 and writes a new one of format 2 (_UFSD User's Guide_,
      "Converting a Disk of Format 1"). The tool makes one cylinder of every group.
      It writes every name, #cmd(".") and #cmd("..") included, in EBCDIC.],
    [#cmd("UFSFSCK")], [On MVS, from release 2.0.0. Checks a disk of format 2 and
      repairs what the inodes decide (@ref-fsck). It is the counterpart of
      #cmd("REBUILD"), which skips a disk of format 2 (@ref-lim-format2-write).],
    [#cmd("fsck_ffs")], [On a host, of NetBSD, on a copy of the data set. It checks a
      disk (_UFSD User's Guide_, "Checking a Disk on a Host with fsck_ffs").],
  )
]

*How UFSD finds the format.* It reads block 0 first. If the type and its
complement of the boot block of format 1 are right, the disk is of format 1.
Otherwise it looks at the four bytes at byte 9564 of the data set: if they are
#cmd("00 01 19 54"), the disk is of format 2. A disk that is neither gets
#cmd("UFSD044E"), and the message gives the first two halfwords of block 0 and
the four bytes at byte 9564, so that you can see what the data set holds.

*The superblock* is at byte 8192 of the data set. UFSD reads these fields,
with their offsets in the superblock in decimal:

#tab(caption: [The superblock fields that UFSD reads])[
  #table(columns: (0.7in, 1.2in, 1fr),
    [Offset], [Field], [What UFSD does with it],
    [12], [#cmd("fs_cblkno")], [The group block in a cylinder group, as a fragment address. A value that is not a multiple of #cmd("fs_frag") makes the mount read only (#cmd("UFSD164I")).],
    [16], [#cmd("fs_iblkno")], [The first block of inodes in a cylinder group, as a fragment address. 0 is refused, and so is a value that is not a multiple of #cmd("fs_frag").],
    [24], [#cmd("fs_old_cgoffset")], [The stagger of the groups, used to find the start of a group.],
    [28], [#cmd("fs_old_cgmask")], [Used with the offset above. A start of a group that is not a multiple of #cmd("fs_frag") makes the mount read only (#cmd("UFSD164I")).],
    [40], [#cmd("fs_old_dsize")], [The data fragments of the file system. If it is 0, UFSD takes the low word of the field at 1092.],
    [44], [#cmd("fs_ncg")], [The number of cylinder groups. 0 is refused, and so is a number above 240, the most groups that a mount holds summaries for.],
    [48], [#cmd("fs_bsize")], [The block size. It must be the record size of the data set, a power of two, and at least 4096.],
    [52], [#cmd("fs_fsize")], [The fragment size. It must be the block size divided by #cmd("fs_frag"), and at least 512.],
    [56], [#cmd("fs_frag")], [Fragments in a block: 1, 2, 4 or 8.],
    [60], [#cmd("fs_minfree")], [The percentage of the data blocks that a write must leave free. See @ref-lim-format2-write.],
    [120], [#cmd("fs_inopb")], [Inodes in a block. It must be the block size divided by 128.],
    [152], [#cmd("fs_old_csaddr")], [The fragment address of the summaries of the groups. If it is 0, UFSD takes the low word of the field at 1100. 0 is refused.],
    [156], [#cmd("fs_cssize")], [The size of the summaries of the groups. A value below 16 bytes for each group is refused.],
    [160], [#cmd("fs_cgsize")], [The size of a group block. A value above the block size is refused.],
    [172, 180], [#cmd("fs_old_spc"), #cmd("fs_old_cpg")], [The sectors and the cylinders of a group. 0 is refused for either.],
    [184], [#cmd("fs_ipg")], [Inodes in a group. 0 is refused.],
    [188], [#cmd("fs_fpg")], [Fragments in a group. 0 is refused, and so is a value that is not a multiple of #cmd("fs_frag").],
    [196, 200], [#cmd("fs_cstotal")], [The free whole blocks and the free inodes of the whole file system, for #cmd("STATFS") and #cmd("STATS"). A read/write mount keeps them current and writes them (@ref-lim-format2-write).],
    [209], [#cmd("fs_clean")], [The mark that says whether the disk was closed properly. See @ref-lim-format2-write.],
    [211], [#cmd("fs_old_flags")], [The bit hex 80 says that the superblock also holds the counts with 64 bits (at 1008). A read/write mount writes them as well.],
    [1316], [#cmd("fs_contigsumsize")], [The size of the cluster maps of the groups. A value above 0 makes the mount read only (#cmd("UFSD164I")): UFSD does not keep the maps.],
    [1320], [#cmd("fs_maxsymlinklen")], [A symbolic link whose target is shorter than this is kept in the inode. UFSD takes at most 60.],
    [1324], [#cmd("fs_old_inodefmt")], [Must be 2, the form of inodes with 32-bit user and group numbers. Any other value is refused.],
    [1372], [#cmd("fs_magic")], [Must be hex 00011954.],
  )
]

UFSD refuses the disk with #cmd("UFSD124E") when one of the checks in the table
fails. The inode area and every group must start on a block boundary, which is
why #cmd("fs_iblkno") and #cmd("fs_fpg") must be multiples of #cmd("fs_frag").
UFSD reads #cmd("fs_clean") and does not repair anything: a disk that was not
unmounted cleanly is mounted as it is.

*The inode* is 128 bytes. Its place is found from the number of the inode,
#cmd("ino"): the group is #cmd("ino / fs_ipg"), the first fragment of the group is
#cmd("fs_fpg") × group + #cmd("fs_old_cgoffset") × (group and not
#cmd("fs_old_cgmask")), the inodes of the group start #cmd("fs_iblkno") fragments
after it, and the slot in the block is #cmd("ino") modulo #cmd("fs_inopb").

#tab(caption: [The inode fields that UFSD reads])[
  #table(columns: (0.7in, 0.8in, 1fr),
    [Offset], [Length], [Content],
    [0], [2], [The mode: the type and the permission bits.],
    [2], [2], [The number of links.],
    [8], [4], [The high word of the size. It must be 0: an inode of a file of 4 GB or more cannot be read (return code 52, IO).],
    [12], [4], [The low word of the size.],
    [16, 24, 32], [8 each], [The access, modification and change time: seconds, then nanoseconds. UFSD gives a client the seconds and the nanoseconds divided by one million, as milliseconds.],
    [40], [60], [Twelve direct addresses, then the addresses of the single, double and triple indirect block. A symbolic link shorter than #cmd("fs_maxsymlinklen") keeps its target here instead.],
    [112], [4], [The user number. UFSD shows it as a decimal text of at most 8 digits in the field #cmd("owner"). A number of 100 000 000 or more shows as an empty text.],
    [116], [4], [The group number, shown the same way in the field #cmd("group").],
    [120], [4], [The code page. UFSD keeps it and uses it for nothing.],
  )
]

The addresses of the blocks of a file are fragment addresses. A whole block starts
at a multiple of #cmd("fs_frag"). The last part of a file or a directory can be
a run of fragments inside a block: UFSD moves it to the start of its buffer and
fills the rest with zeros, so that the code above sees what a block of format 1
gives. An address of 0 is a hole.

*The directory* is a file of variable entries in chunks of 512 bytes, and no
entry crosses a chunk. An entry has the inode number (4 bytes), the length of the
entry (2), the type (1), the length of the name (1) and the name, in 4-byte
steps. An entry with the inode number 0 or a name of length 0 is free. An entry
that is malformed in its length ends the reading of that chunk, and UFSD goes on
at the next one. An entry is malformed in its length when the length is less than
8 or not a multiple of 4, when the entry does not fit in its chunk, or when the
name does not fit in the length of the entry. An entry whose name holds a zero
byte or a slash is skipped like a damaged one, because no path can hold such a
name. A directory of more than 16 MiB is refused with the return code 52 (IO), so
that no directory walk is longer than that. UFSD compares a name with
the bytes of the entry. The section "Disks of Format 2" of the _UFSD User's
Guide_ says what that means for the names that a host tool writes.

*The numbers for STATFS.* The block size is the one of the disk. The data blocks
are the data fragments divided by #cmd("fs_frag"). The inodes are the product of
#cmd("fs_ncg") and #cmd("fs_ipg") less 2. The free blocks and the free inodes are
those of #cmd("fs_cstotal"), which UFSD keeps current while it writes the disk. A
free fragment is not a free block.

*Symbolic links.* A target in the inode or in a block is read as on format 1. A
target of 256 characters or more cannot be read, because one request carries 255:
#cmd("ufs_readlink") and a path through the link get 52 (IO), as they do for a
link with a zero byte in its target.

*What is not read.* A read does not read the bitmaps of the groups, because it
needs none. A write does (@ref-lim-format2-write).

=== What UFSD Writes to a Disk of Format 2 <ref-lim-format2-write>

#idx("format 2", "writing")
#idx("minfree")
#idx("fs_clean")
Release 2.0.0 and later, for a disk that is mounted read/write. The allocator
follows the logic of the 4.4BSD file system (blocks and fragments, the choice
of a group, inodes). It has no cluster maps, no move to another group after
#cmd("fs_maxbpg") blocks of a file, and no switch between time and space.

*The mount.* UFSD writes only what it can hold in storage: a group block in one
buffer of 4096 bytes, a block in one block buffer. The mount is read only, with
#cmd("UFSD164I"), when the block size is not 4096, when the start of a group or
its group block is not on a block of the data set (#cmd("fs_old_cgoffset"),
#cmd("fs_old_cgmask"), #cmd("fs_cblkno")),
when #cmd("fs_contigsumsize") is above 0, or when the storage for the buffers is
not there. When the mount is read/write and #cmd("fs_clean") is not 0, UFSD sets
it to 0 and writes the superblock at once.

*The superblock.* Only the primary superblock, at byte 8192, is written, and
only the free counts of #cmd("fs_cstotal") (with the 64-bit copies, when
#cmd("fs_old_flags") says that they exist), #cmd("fs_fmod") and #cmd("fs_clean").
The copies of the superblock in the groups keep what UFSFMT or the host tool
wrote. The summaries of the groups (#cmd("fs_cs"), 16 bytes for each group at
#cmd("fs_csaddr")) are written with the counts. They are written after every
request that changed a counter, at an unmount and at the stop.

*The mark.* #cmd("fs_clean") is 0 while UFSD has the disk mounted
read/write. The unmount and the stop write it as 1 again, but only if it was 1
when the mount began. A disk that was 0 at the mount stays 0. An abend of the
server and a cancel do not write it: the disk stays 0 (@ref-stc-abend). A mount read only does not write the
mark.

*The free space.* A request for a block or for fragments is refused with 44
(NOSPACE) as soon as the free space is at or below
#cmd("fs_minfree") per cent of the data fragments (#cmd("fs_old_dsize")). The
request that finds more free space than that is served, so the free space can
end up below the reserve by less than a block. There is no exception for any
user. #cmd("UFSFMT") writes 5. The free blocks that #cmd("ufs_statfs") reports
include the reserve.

*The inode.* 128 bytes. UFSD writes the mode, the number of links, the size (the
high word is 0), the three times, the 12 direct and the 3 indirect addresses,
the number of 512-byte units that the file owns, the user and the group number
(below), and the code page. An inode that is given back is zeroed except its
generation number, which grows by 1. A symbolic link whose target is shorter
than #cmd("fs_maxsymlinklen") (at most 60) keeps it in the inode, and any other
in blocks.

*The user and the group number.* A new object gets the user ID and the group of
the session, which are names. A name of digits only, at most nine, is stored as
that number. Any other name stores 0. An inode that is changed keeps its numbers.
UFSD does not map names to numbers.

*The directory.* Entries are those of 4.4BSD, in chunks of 512 bytes, with names
of 1 to 255 bytes, in the form that @ref-lim-format2 describes. A name goes
into the first entry with room for it, and the directory grows by one chunk when
there is none. A removed entry gives its space to the entry before it in the
chunk. A new directory has the entries #cmd(".") and #cmd("..") in its first
chunk. The names are stored as UFSD receives them, which is EBCDIC (the section "Disks of Format 2" of the _UFSD User's Guide_ explains what that means for a host tool).

*What stays for #cmd("UFSFSCK").* A format 2 disk has no free list to rebuild,
and #cmd("REBUILD") skips it (#cmd("UFSD072I")). A disk after an abend or a cancel
of the server is not clean. An inode that lost its last name
while a client had the file open, when the server stops before the last close,
is not freed at the next mount, as it is on format 1. #cmd("UFSFSCK") (@ref-fsck)
checks the disk and frees such an inode.

== Return Codes of the Requests <ref-lim-rc>

#idx("return codes", "requests")
Every request of a client ends with one of these codes. The client library
passes the code to the program. In the trace (#cmd("TRACE DUMP"),
@ref-cmd-trace) the code is shown in hexadecimal in the field #cmd("RC=").

#tab(caption: [The return codes of the requests])[
  #table(columns: (0.8in, 0.7in, 1.4in, 1fr),
    [Decimal], [Hex], [Name], [Meaning],
    [0], [0000], [OK], [The request succeeded.],
    [4], [0004], [NOREQ], [No free request block, session slot, open file slot or
      file descriptor. Try again later.],
    [8], [0008], [CORRUPT], [The request block is damaged (the eye catcher is wrong,
      #cmd("UFSD150E")), or UFSD is not there or is going away (the SVC routine
      gives it to the client, @ref-stc-subsys).],
    [12], [000C], [BADFUNC], [The function code is not valid. #cmd("UFSD151E").],
    [16], [0010], [BADSESS], [The session token is not valid, or the session was
      opened by another address space, or by another job in the same address
      space (from release 2.0.0).],
    [20], [0014], [INVALID], [An argument failed its check. The SVC routine also
      gives this code when the parameter list has no valid eye catcher, a length is
      too large (more than 256 bytes of parameter or 4096 bytes of data), or a
      buffer reaches 16 MB or wraps.],
    [24], [0018], [NOTIMPL], [The function is not implemented.],
    [28], [001C], [NOFILE], [The file or the path does not exist.],
    [32], [0020], [EXIST], [The file or the directory exists already.],
    [36], [0024], [NOTDIR], [A part of the path is not a directory. From release 2.0.0 this holds for a file in the directory part of every path that a call takes, and #cmd("ufs_rmdir") on a symbolic link gives it, too.],
    [40], [0028], [ISDIR], [The name is a directory, and a file was expected.],
    [44], [002C], [NOSPACE], [No free block (on a file system of format 2, none above the reserve of #cmd("fs_minfree"), @ref-lim-format2-write), or the file reached its largest size
      (@ref-lim-file). A write that would pass 4 GB − 1 is refused as a
      whole. From release 2.0.0, #cmd("ufs_ftruncate") gets it for a size that
      needs more blocks than the largest file has.],
    [48], [0030], [NOINODES], [No free inode.],
    [52], [0034], [IO], [An input/output error. An indirect block of a file that
      cannot be read gives it as well (@ref-lim-file).],
    [56], [0038], [BADFD], [The file descriptor is not valid.],
    [60], [003C], [NOTEMPTY], [The directory is not empty.],
    [64], [0040], [NAMETOOLONG], [A name in a path is longer than the file system holds: 59 characters on format 1. From release 2.0.0 a client gets this code for every call that takes a path, and for a path that grows to 512 characters or more while its symbolic links are replaced. #cmd("ufs_readlink") gets it when its buffer is too small for the target. Before release 2.0.0 a client never got it: a long name gave 28 (NOFILE). UFSD itself gives it, too, for a component of a mount point path, when it creates the mount points at the start.],
    [68], [0044], [ROFS], [The file system is mounted read only. A file system of format 2 (release 2.0.0 and later) gives it for every call that would write when it is mounted read only, because the mode says so or because UFSD cannot write it (#cmd("UFSD164I")).],
    [72], [0048], [EACCES], [The user ID of the session is not the #cmd("OWNER()")
      of the mount (@ref-cfg-access).],
    [76], [004C], [LOOP], [From release 2.0.0: a path crosses more than 8 symbolic
      links (@ref-lib-links).],
    [80], [0050], [XDEV], [Release 2.0.0 and later. The two names of a
      #cmd("ufs_rename") or #cmd("ufs_link") are on different file systems.],
    [84], [0054], [PERM], [Release 2.0.0 and later. The operation is not
      permitted: #cmd("ufs_link") of a directory.],
    [88], [0058], [MLINK], [Release 2.0.0 and later. The file has 65535 links,
      the most that its link count holds, and #cmd("ufs_link") can add no more.],
    [92], [005C], [BUSY], [Release 2.0.0 and later. A directory with a file
      system mounted on it cannot be renamed or replaced by #cmd("ufs_rename").],
  )
]

The counter #cmd("ERRORS") of #cmd("STATS") counts only the codes that point
to a fault of the system: CORRUPT, BADFUNC, BADSESS, INVALID, NOSPACE, NOINODES
and IO. The others are normal answers, the new codes XDEV, PERM, MLINK and BUSY
of release 2.0.0 among them.

A server of a release before 2.0.0 answers the four requests of release 2.0.0
(#cmd("ufs_rename"), #cmd("ufs_link"), #cmd("ufs_utime"), #cmd("ufs_statfs"))
with NOTIMPL, and it has none of the four new codes.
