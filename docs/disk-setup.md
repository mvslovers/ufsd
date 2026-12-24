# Creating UFSD Disks

Each file system that UFSD (ufsd) serves is one data set on MVS. It must be
allocated and formatted before a `ROOT` or `MOUNT` statement names it. This
page only says where to look; the manuals are kept next to the code in
[`docs/books`](books).

| You want to know | Read |
|---|---|
| How to plan the space, allocate the data set and format it with `UFSFMT` (job `UFSD.SAMPLIB(UFSFMT)`), the owner and group, the protection against a reformat, the report | _UFSD User's Guide_ (ML05-0001), chapter 3, "Creating Disks" |
| Every control statement of `UFSFMT`, the phases, the geometry rules, the return codes | _UFSD Reference_ (ML05-0002), chapter 3, "The UFSFMT Utility" |
| The layout of the boot block, the superblock, the inode and the directory entry, the limits of a file system | _UFSD Reference_, chapter 5, "Limits and Disk Format" |
| Disks of format 2: how UFSD tells the formats apart, the layout, what is read and written, mounting one, converting a disk of format 1 | _UFSD User's Guide_, chapter 3, "Disks of Format 2" and "Converting a Disk of Format 1"; _UFSD Reference_, chapter 5, "The Layout of a Disk of Format 2" |
| Converting a disk of format 1 on MVS with `UFSMIGR` (job `UFSD.SAMPLIB(UFSMIGR)`): the statements, the owner and group names, the return codes | _UFSD User's Guide_, chapter 3, "Converting with UFSMIGR"; _UFSD Reference_, chapter 8, "The UFSMIGR Utility" |
| The meaning of a `UFSFMT` message | _UFSD Reference_, appendix A, "Messages" |

## Converting a disk of format 1 on MVS

Release 2.0.0 of UFSD mounts format 2 only. `UFSMIGR` is a batch program of the
release (a member of `UFSD.LINKLIB`) that copies a disk of format 1 into a new data
set that `UFSFMT` formatted as format 2. It runs without UFSD, reads the old disk and
never writes it. The sample job `UFSD.SAMPLIB(UFSMIGR)` formats the new data set and
converts into it; run it with `CHECK` first. The steps are in
[installation.md](installation.md), section 10, and a session with its output is in the
_UFSD User's Guide_, chapter 3.

## Disks made on a host

A disk that should arrive with files on it can be built on a host with
[ufsd-utils](https://github.com/mvslovers/ufsd-utils), from its release 2.0.0.
`ufsd-utils create` writes a disk of **format 2** unless you give `--format 1`,
the format that `UFSFMT` writes with `FORMAT 1`. The tool fills the image with
files, uploads it as a data set, and converts an image of format 1 into one of
format 2. Release 2.0.0 of UFSD mounts format 2 only and refuses a disk of
format 1 (`UFSD041E`); a release before 2.0.0 refuses a data set of format 2.

```
Host                              MVS
ufsd-utils create disk.img
ufsd-utils cp -r ./files disk.img:/
ufsd-utils upload disk.img        --> data set allocated and written
                                      name it in UFSDPRM0, or /F UFSD,MOUNT
```

The commands, their options and the limits of the two formats are in the
[ufsd-utils User's Guide](https://github.com/mvslovers/ufsd-utils/blob/main/docs/user-guide.md)
(`docs/user-guide.md` of that repository). It also says how an image gets onto
MVS and how `convert` turns a format 1 image into format 2. The steps from the
side of UFSD, including the mount, are in the _UFSD User's Guide_, chapter 3,
"Converting a Disk of Format 1".

You can also allocate the data set yourself, as in chapter 3 of the User's
Guide, and send the image to it with any tool that transfers in binary. The
number of blocks of the image must fit into the extent, and `BLKSIZE` must be
the block size of the image.

When the data set exists, name it in the configuration (_UFSD User's Guide_,
chapter 4, "Configuring UFSD").

The books are attached to each release from 1.5.0 on as `ml05-0001-<edition>.pdf`
and `ml05-0002-<edition>.pdf`. The sources are in [`docs/books`](books); the
chapters are in `guide/` and `ref/`.
