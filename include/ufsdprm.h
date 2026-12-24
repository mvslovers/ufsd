/*
** UFSDPRM.H - permission checks (plan-2.0 C.5, #289)
**
** One module decides every permission of UFSD, from the identity of the
** session (uid, gid, supplementary gids: UFSD#IDS) and the owner, group and
** mode of the inode.  The request code asks and does what the answer says;
** it never looks at a mode bit itself.  The rules are the POSIX ones:
**
**   uid 0         passes every check, except execute on a file that has no
**                 execute bit at all
**   otherwise     the owner bits when the uid is the owner's, else the group
**                 bits when the gid or one of the supplementary gids is the
**                 file's group, else the other bits (the first that applies
**                 decides, as in Unix)
**
** An inode's owner and group are decimal text (UFSD_DINODE.owner and .group,
** what the storage layer builds from the numbers on disk).  Text that is not
** a number of up to eight digits is an owner nobody can be and a group nobody
** is in, so the check fails closed.
**
** Answers: UFSD_RC_OK; UFSD_RC_EACCES for a mode bit that is missing;
** UFSD_RC_PERM for a request only the owner or uid 0 may make (CHMOD, CHOWN,
** UTIME with times, the sticky bit).
*/

#ifndef UFSDPRM_H
#define UFSDPRM_H

#define UFSD_PRM_X          1U      /* search a directory, execute a file */
#define UFSD_PRM_W          2U
#define UFSD_PRM_R          4U

#define UFSD_PRM_ISUID      04000U
#define UFSD_PRM_ISGID      02000U
#define UFSD_PRM_ISVTX      01000U
#define UFSD_PRM_BITS       07777U  /* what CHMOD sets and creation takes */

/* "leave it as it is" in CHOWN, and an id that is not a number */
#define UFSD_PRM_NOID       0xFFFFFFFFU

/* Largest id the text of an inode holds: eight digits. */
#define UFSD_PRM_IDMAX      99999999U

/* Decimal text -> id.  1 when text is one to eight digits and nothing else. */
int  ufsd_prm_id(const char *text, unsigned *id)                    asm("UFSD@PID");

/* Id -> decimal text (at least 9 bytes); 0 when id is more than UFSD_PRM_IDMAX
** (the text is then empty and the caller refuses). */
int  ufsd_prm_text(char *dst, unsigned id)                          asm("UFSD@PTX");

/* Does the session have all of `want` (UFSD_PRM_R|W|X) on the inode?
** UFSD_RC_OK or UFSD_RC_EACCES.  A NULL session or inode is EACCES. */
int  ufsd_prm_check(const UFSD_SESSION *sess, const UFSD_DINODE *d,
                    unsigned want)                                  asm("UFSD@PCK");

/* A name is created in, removed from or replaced in directory `dir`: write
** and search on it.  `entry` is the inode that goes (REMOVE, RMDIR, RENAME
** over a name, the moved name itself), NULL when none does: with the sticky
** bit on `dir` the session must be uid 0, the owner of `dir` or the owner of
** `entry`, else UFSD_RC_PERM. */
int  ufsd_prm_dirmod(const UFSD_SESSION *sess, const UFSD_DINODE *dir,
                     const UFSD_DINODE *entry)                      asm("UFSD@PDM");

/* uid 0 or the owner of the inode, else UFSD_RC_PERM. */
int  ufsd_prm_owner(const UFSD_SESSION *sess, const UFSD_DINODE *d) asm("UFSD@POW");

/* A new inode in directory `parent`: the owner is the uid of the session, the
** group the parent's, the type and permission bits `type | (perm & 07777)`.
** UFSD_RC_EACCES when the uid of the session cannot be written to the inode
** (more than eight digits): nothing is created then. */
int  ufsd_prm_new(const UFSD_SESSION *sess, const UFSD_DINODE *parent,
                  UFSD_DINODE *d, unsigned type, unsigned perm)     asm("UFSD@PNW");

/* CHMOD: owner or uid 0, else UFSD_RC_PERM.  The permission bits become
** `perm & 07777`; the file type stays.  A session that is not uid 0 and not in
** the group of the inode loses the setgid bit. */
int  ufsd_prm_chmod(const UFSD_SESSION *sess, UFSD_DINODE *d,
                    unsigned perm)                                  asm("UFSD@PCM");

/* CHOWN: uid 0 may change both.  The owner may leave the owner as it is and
** change the group to the primary or a supplementary group of the session;
** anything else is UFSD_RC_PERM.  UFSD_PRM_NOID leaves an id alone.  An id
** that does not fit the text of an inode is UFSD_RC_INVALID.  A regular file
** whose owner or group changes loses setuid and setgid. */
int  ufsd_prm_chown(const UFSD_SESSION *sess, UFSD_DINODE *d,
                    unsigned uid, unsigned gid)                     asm("UFSD@PCO");

#endif /* UFSDPRM_H */
