/* UFSDMNT.H - Mount point table (issue #52)
**
** Where each mounted filesystem hangs in the tree, expressed as inode
** numbers instead of paths.  do_dirread (src/ufsd#fil.c) consults this
** once per directory entry to decide whether the entry it just read is
** a mount point and its metadata therefore lives on another disk --
** which is what makes `ls /u` and `ufs_stat /u/user` agree, the way
** Unix `ls -l` crosses a mount.  A per-entry path reconstruction would
** need a reverse ".." walk and a stack buffer for every entry; two
** integer compares need neither.
**
** Deliberately free of MVS and UFSD dependencies: the table is nothing
** but indices and inode numbers here, so the same source compiles for
** cc370 and for a host compiler and the index arithmetic -- the part
** that silently breaks when a filesystem is unmounted and the disk
** array is compacted underneath it -- is testable without an MVS round
** trip (test/mvs/tstufsmp.c, `mbt test`).
**
** Everything that reads a disk (inode lookup at mount time, crossing
** into another disk's root inode) stays in src/ufsd#ini.c and
** src/ufsd#fil.c and is target-only.
*/

#ifndef UFSDMNT_H
#define UFSDMNT_H

/* No parent: the root filesystem, and any entry whose parent has been
** unmounted.  Never a valid index, so a table cleared to zero is not
** silently "everything hangs off disk 0". */
#define UFSD_MNT_NOPARENT  (-1)

/* External names, as everywhere else in UFSD (see include/ufsd.h).
** Not cosmetic here: cc370 derives an 8-character MVS name from the
** first characters of the C name, so ufsd_mount_child and
** ufsd_mount_remove would both become UFSD@MOU and the linker would
** resolve calls to whichever it saw first.  The host build keeps the
** C names -- nothing there is limited to 8 characters. */
#ifdef __MVS__
#define UFSD_MNT_EXTNAME(n)  asm(n)
#else
#define UFSD_MNT_EXTNAME(n)
#endif

/* ============================================================
** UFSD_MOUNTPT
**
** One entry per disk, parallel to UFSD_STC.disks[] and indexed the
** same way.  Filled when the disk is mounted, because the mount point
** directory can only be looked up while its own parent is reachable,
** and read once per directory entry afterwards.
**
**   pdisk  index of the disk holding the mount point directory
**   ino    inode of the mount point directory itself, on pdisk
**          (/u/user -- the directory the filesystem covers)
**   pino   inode of the directory containing it, on pdisk
**          (/u -- what ".." resolves to at the mounted root)
**
** ino and pino are on the SAME disk.  pino is what the mounted
** filesystem's ".." must answer with: in Unix "/u/user/.." is "/u",
** not the covered directory.
** ============================================================ */
typedef struct ufsd_mountpt UFSD_MOUNTPT;
struct ufsd_mountpt {
    int      pdisk;
    unsigned ino;
    unsigned pino;
};

/* ============================================================
** ufsd_mount_child
**
** Which filesystem is mounted on directory `ino` of disk `pdisk`?
**
**   tab    &stc->mountpt[0]
**   ntab   stc->ndisks
**
** Returns the disk index of the filesystem mounted there, or -1 when
** the directory carries no mount.
**
** Both halves of the key are compared: inode numbers are per disk, so
** inode 5 of the root disk and inode 5 of a mounted disk are different
** directories, and matching on the inode alone would cross a mount
** that is not there.  A zero inode is no directory at all (a free
** directory slot) and never matches.
** ============================================================ */
int ufsd_mount_child(const UFSD_MOUNTPT *tab, unsigned ntab,
                     int pdisk, unsigned ino)     UFSD_MNT_EXTNAME("UFSD@MNC");

/* ============================================================
** ufsd_mount_remove
**
** Keep the table valid across an UNMOUNT.  ufsd_disk_umount compacts
** UFSD_STC.disks[] -- every disk above the removed one moves down a
** slot -- so stored parent indices stop pointing at the disk they were
** recorded for unless they move with it.
**
**   tab      &stc->mountpt[0]
**   ntab     stc->ndisks BEFORE the removal
**   removed  index being unmounted
**
** Entries above `removed` shift down; a parent index above `removed`
** is decremented with it.  An entry whose parent WAS the removed disk
** keeps its slot but loses its mount point: its directory went away
** with the filesystem that held it, and a stale inode number there
** would make do_dirread cross into it from whatever disk later takes
** the index.  Such an entry is reset to UFSD_MNT_NOPARENT, which costs
** nothing but the crossing -- the filesystem stays mounted and
** reachable by path.
** ============================================================ */
void ufsd_mount_remove(UFSD_MOUNTPT *tab, unsigned ntab,
                       unsigned removed)          UFSD_MNT_EXTNAME("UFSD@MNR");

/* ============================================================
** ufsd_mount_ddname
**
** The DD name UFSD gives the data set of a mount: "UFD" and the
** sequence number as five decimal digits, "UFD00001", "UFD00002", ...
**
**   out  at least 9 bytes; receives the name and the terminating NUL
**   seq  the sequence number, 1 for the first mount
**
** Built by hand, not with sprintf: the one call in UFSD was the only
** reason the formatted-output core of the C library was linked into
** the load module.  seq above 99999 keeps its low five digits.  The
** call with "%05u" it replaced would have written a nine character name
** and its NUL into the nine bytes of the caller's buffer.
** ============================================================ */
void ufsd_mount_ddname(char *out, unsigned seq)   UFSD_MNT_EXTNAME("UFSD@MDN");

/* ============================================================
** ufsd_owner_differs
**
** Should the mount say UFSD125W: is the owner stored in the root directory
** a different one from the OWNER() of the MOUNT statement (issue #337)?
**
**   root_owner   the root inode's owner text, as the storage layer returns it
**   mount_owner  OWNER() of the MOUNT statement, empty when there is none
**
** Returns 1 when the two name different owners, 0 when they agree or when
** they cannot be compared.  Both are compared over their first 8 bytes.
**
** A format 2 disk stores a number, not a name: the root owner is the decimal
** text of the uid (0 on a disk made by UFSFMT without UID), and there is no
** mapping between numbers and names yet.  A number and a name are no pair of
** different owners -- nobody formatted the disk for one user and mounted it
** for another -- so that pair is not compared.  Two numbers, or two names,
** are, and differ when the text differs.
** ============================================================ */
int ufsd_owner_differs(const char *root_owner,
                       const char *mount_owner)   UFSD_MNT_EXTNAME("UFSD@MOD");

/* ============================================================
** ufsd_mount_dsn_conflict
**
** May a data set be mounted while a mount already holds one (issue #409)?
** Each mount has a superblock of its own in storage, so two mounts of one
** data set, one of them written, would overwrite each other's blocks and
** inodes.
**
**   mounted_dsn  the data set name of the mount that is there, as the JFCB
**                has it
**   mounted_rw   that mount writes its data set
**   dsname       the name the new MOUNT asks for, as given
**   want_rw      the new mount asks for read/write
**
** Returns 1 when the new mount has to be refused: the same data set, and one
** of the two writes.  Two read-only mounts return 0.
**
** Trailing blanks and a "(member)" of dsname do not count, because DYNALLOC
** allocates "A.B ", "A.B(M)" and "A.B (M)" as A.B.  It takes no lower case
** and no leading blank, so neither is folded here.  A catalog alias can not
** be seen in a name: the caller asks again with the name in the JFCB.
** ============================================================ */
int ufsd_mount_dsn_conflict(const char *mounted_dsn, int mounted_rw,
                            const char *dsname,
                            int want_rw)          UFSD_MNT_EXTNAME("UFSD@MDS");

#endif /* UFSDMNT_H */
