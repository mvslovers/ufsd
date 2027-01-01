#import "../bookmaster/bookmaster.typ": *

= The Client Library libufs <ref-lib>

#idx("libufs")
#idx("client library")
This chapter describes the client library #cmd("libufs") of UFSD (ufsd) 2.0.0
function by function: the prototype, the parameters, the value returned and the
return codes that the function can give. How to build and run a program with it
is the subject of the _UFSD User's Guide_. The statements about behaviour in
this chapter were checked against the source of the library, and those marked
as measured were run on TK5 with the library of release 1.5.0 against the
server of the TK5 image, which is UFSD 1.4.0. The functions that were measured
are the same in the releases 1.5.1 and 1.5.2 (the library did not change
between them) except where the text names a difference
(a path of 256 characters or more, and a read answered inline in #cmd("ufs_fread"));
the server of release 1.5.2 was not run with this library. The functions for
symbolic links (#cmd("ufs_symlink"), #cmd("ufs_readlink") and
#cmd("ufs_lstat")) are new in release 2.0.0, and so are #cmd("ufs_rename"),
#cmd("ufs_link"), #cmd("ufs_utime") and #cmd("ufs_statfs"). They were checked
against the source of the tree that was 1.7.0-dev then and run against a server
built from it (see the _UFSD User's Guide_); where an entry says "from release
2.0.0", an earlier library or server does not have the behaviour.
#cmd("ufs_ftruncate") is new in release 2.0.0, too. Its entry was checked
against the source of that tree only. #cmd("ufs_ldiropen"),
#cmd("ufs_diropenat"), #cmd("ufs_removeat") and #cmd("ufs_rmdirat") are new in
release 2.1.0. Their entries were checked against the source of that release,
and the calls were run against a server built from it. The changes of release 2.0.0
for file systems of format 2, which UFSD 2.0.0 mounts alone (names of up to 255 characters, #cmd("UFS_FNAME_MAX"),
the request #cmd("DIRNAME"), the path of #cmd("ufs_fopen")) were checked against
the source of that release and run against a server built from it. Where an
entry says "from release 2.0.0", an earlier library or server does not have the
behaviour.

== Conventions <ref-lib-conv>

The declarations are in #cmd("libufs.h"), which includes #cmd("ufsdrc.h"). The
return codes of UFSD are named #cmd("UFSD_RC_*")\; the numbers are in
@ref-lim-rc. A code that is not 0 is a failure.

Any function that sends a request can also get four codes from the SVC routine
and the session, whatever its entry lists: #cmd("UFSD_RC_NOREQ") (no free
request block, or, from release 2.0.0, MVS cannot set up the recovery of the
call\; the call then does nothing), #cmd("UFSD_RC_CORRUPT") (the control blocks of UFSD are missing
or not active, or UFSD is going away), #cmd("UFSD_RC_BADSESS") (UFSD does not
know the session) and #cmd("UFSD_RC_INVALID") (the request block has no valid
eye catcher, or its length or the address of its buffer is not valid). The
entries below name the codes that belong to the function and do not repeat
these four. They arrive the same way as the codes of the entry: as the return
value, in #cmd("ufs_last_rc") or in #cmd("ufs_ferror"). A call that waits for
its answer when UFSD ends returns #cmd("UFSD_RC_CORRUPT"), and its request may
have been carried out (@ref-stc-abend).

#idx("damaged disk")
From release 2.0.0, a function that creates, writes, truncates, renames or
removes can also get #cmd("UFSD_RC_CORRUPT") when UFSD finds the file system on
the disk damaged, whether its entry lists the code or not (@ref-lim-rc,
@ref-lim-badptr). A function that only reads can get #cmd("UFSD_RC_IO") on such a disk.

#idx("session", "binding")
From release 2.0.0, a session belongs to the job that opened it, in the address
space of that job. A request that carries the token of a session from another
address space, or from another job in the same address space, gets
#cmd("UFSD_RC_BADSESS"), as for a token that UFSD does not know. An initiator
runs one job after the other in its address space, so the address space alone
does not name the job. Every request carries the JES job id of its caller, which
the SVC routine reads in the address space of the caller. If the job id is not
known for the request or for the session (the SVC routine finds none), the
address space alone decides. A program that uses its own session, as every
program does that goes through libufs, is not affected.

UFSD counts the requests that it refuses with #cmd("UFSD_RC_BADSESS") for each
address space, an unknown token included, and writes the trace entry 00F3
(@ref-cmd-trace) at the fifth refusal and each time the number has doubled.

#idx("session", "after a restart of UFSD")
A session ends when UFSD ends. After the next start, a request that still carries
its token gets #cmd("UFSD_RC_BADSESS"), as for a token that UFSD does not know.
The one exception is a new session that the same job has opened since and that
happens to have the same token. UFSD takes part of the token from the clock at
every start (@ref-cmd-sessions), so this is unlikely, but not impossible. A
program therefore releases the handles of an old session before it opens a new
one (_UFSD User's Guide_, "When UFSD Ends During a Call").

The library returns a failure in one of the following ways. The entry of each
function says which one it uses.

#deflist(width: 1.5in,
  [Return code], [The function returns a #cmd("UFSD_RC_*") value, 0 for success,
    or -1 if the request did not reach UFSD. The value is also stored for
    #cmd("ufs_last_rc").],
  [NULL], [The function returns a null pointer. #cmd("ufs_fopen") stores the
    code for #cmd("ufs_last_rc")\; #cmd("ufsnew") does not. #cmd("ufs_diropen"),
    #cmd("ufs_ldiropen") and #cmd("ufs_diropenat") store the code of a failure
    (see their entries).],
  [Handle error], [The function on an open file returns fewer items than asked
    for, NULL or #cmd("UFS_EOF"), and stores the code in the handle.
    #cmd("ufs_ferror") reads it. -1 is stored if the request did not reach
    UFSD.],
)

A handle is opaque to the program, except for the fields that the header
documents as returned data (@ref-lib-types). The library holds no state outside
the handles. It does not check for concurrent use of one handle by two tasks.

The functions need the C runtime of LIBC/370 (libc370): they allocate with
#cmd("calloc") and #cmd("malloc"). They find UFSD through the subsystem entry
#cmd("UFS2") and issue its SVC (@ref-stc-subsys). The calling task need not be
authorised since release 2.0.0. A program that was built for a release 1.x must
be compiled again with the #cmd("libufs.h") of 2.0.0 and then linked with the
#cmd("libufs.a") of 2.0.0\; linking alone is not enough, because
#cmd("UFSDLIST") is 200 bytes larger (section "Compiling and Linking Again After
an Upgrade" of the _UFSD User's Guide_).

=== External Names <ref-lib-names>

#idx("libufs", "external names")
The header gives most functions an external name with #cmd("asm()"), so that
assembler programs and programs linked against ufs370 find them. #cmd("ufsnew")
and #cmd("ufsfree") have none; CC/370 (cc370) makes the names #cmd("UFSNEW") and
#cmd("UFSFREE") of them.

#tab(caption: [The external names of libufs])[
  #table(columns: (1.9in, 1.1in, 1fr),
    [Function], [Name], [Group],
    [#cmd("ufsnew")], [#cmd("UFSNEW")], [Session],
    [#cmd("ufsfree")], [#cmd("UFSFREE")], [Session],
    [#cmd("ufs_setuser")], [#cmd("UFS#SUSR")], [Session],
    [#cmd("ufs_setids")], [#cmd("UFS#SIDS")], [Session],
    [#cmd("ufs_getuser")], [#cmd("UFS#GUSR")], [Session],
    [#cmd("ufs_last_rc")], [#cmd("UFS#GLRC")], [Session],
    [#cmd("ufs_chgdir")], [#cmd("UFS#CD")], [Directories],
    [#cmd("ufs_mkdir")], [#cmd("UFS#MD")], [Directories],
    [#cmd("ufs_rmdir")], [#cmd("UFS#RD")], [Directories],
    [#cmd("ufs_remove")], [#cmd("UFS#REM")], [Directories],
    [#cmd("ufs_diropen")], [#cmd("UFS#DOPN")], [Directories],
    [#cmd("ufs_dirread")], [#cmd("UFS#DRD")], [Directories],
    [#cmd("ufs_dirclose")], [#cmd("UFS#DCLS")], [Directories],
    [#cmd("ufs_ldiropen")], [#cmd("UFS#DOPL")], [Directories],
    [#cmd("ufs_diropenat")], [#cmd("UFS#DOPA")], [Directories],
    [#cmd("ufs_removeat")], [#cmd("UFS#REMA")], [Directories],
    [#cmd("ufs_rmdirat")], [#cmd("UFS#RDA")], [Directories],
    [#cmd("ufs_stat")], [#cmd("UFS#STAT")], [Directories],
    [#cmd("ufs_lstat")], [#cmd("UFS#LSTA")], [Directories],
    [#cmd("ufs_symlink")], [#cmd("UFS#SYML")], [Directories],
    [#cmd("ufs_readlink")], [#cmd("UFS#RDLK")], [Directories],
    [#cmd("ufs_rename")], [#cmd("UFS#REN")], [Names and totals],
    [#cmd("ufs_link")], [#cmd("UFS#LNK")], [Names and totals],
    [#cmd("ufs_utime")], [#cmd("UFS#UTM")], [Names and totals],
    [#cmd("ufs_chmod")], [#cmd("UFS#CHM")], [Names and totals],
    [#cmd("ufs_chown")], [#cmd("UFS#CHO")], [Names and totals],
    [#cmd("ufs_statfs")], [#cmd("UFS#STFS")], [Names and totals],
    [#cmd("ufs_fopen")], [#cmd("UFS#FOPN")], [Files],
    [#cmd("ufs_fclose")], [#cmd("UFS#FCLS")], [Files],
    [#cmd("ufs_fsync")], [#cmd("UFS#FSYN")], [Files],
    [#cmd("ufs_fread")], [#cmd("UFS#FRD")], [Files],
    [#cmd("ufs_fwrite")], [#cmd("UFS#FWT")], [Files],
    [#cmd("ufs_fgets")], [#cmd("UFS#FGTS")], [Files],
    [#cmd("ufs_fgetc")], [#cmd("UFS#FGTC")], [Files],
    [#cmd("ufs_fputs")], [#cmd("UFS#FPTS")], [Files],
    [#cmd("ufs_fputc")], [#cmd("UFS#FPTC")], [Files],
    [#cmd("ufs_ftruncate")], [#cmd("UFS#FTRN")], [Files],
    [#cmd("ufs_flock")], [#cmd("UFS#FLCK")], [Files],
    [#cmd("ufs_feof")], [#cmd("UFS#FEOF")], [Files],
    [#cmd("ufs_ferror")], [#cmd("UFS#FERR")], [Files],
    [#cmd("ufs_clearerr")], [#cmd("UFS#CERR")], [Files],
    [#cmd("ufs_fseek")], [#cmd("UFS#FSEE")], [Files (not implemented)],
    [#cmd("ufs_sync")], [#cmd("UFS#SYNC")], [Files (does nothing)],
    [#cmd("ufs_get_cwd")], [#cmd("UFS#GCWD")], [Handle fields],
    [#cmd("ufs_set_cwd")], [#cmd("UFS#SCWD")], [Handle fields],
    [#cmd("ufs_get_acee"), #cmd("ufs_set_acee")], [#cmd("UFS#GACE"), #cmd("UFS#SACE")], [Handle fields],
    [#cmd("ufs_get_create_perm"), #cmd("ufs_set_create_perm")], [#cmd("UFS#GCRE"), #cmd("UFS#SCRE")], [Handle fields],
    [#cmd("ufs_get_sys"), #cmd("ufs_set_sys")], [#cmd("UFS#GSYS"), #cmd("UFS#SSYS")], [Stubs],
    [#cmd("ufs_sys_new"), #cmd("ufs_sys_term")], [#cmd("UFSSYNEW"), #cmd("UFSSYTRM")], [Stubs],
    [#cmd("ufs_signon"), #cmd("ufs_signoff")], [#cmd("UFS#SON"), #cmd("UFS#SOFF")], [Stubs],
  )
]

=== Types and Constants <ref-lib-types>

#tab(caption: [The types and constants of libufs.h])[
  #table(columns: (1.6in, 1fr),
    [Name], [Meaning],
    [#cmd("UFS")], [The session handle, returned by #cmd("ufsnew").],
    [#cmd("UFSFILE")], [The handle of an open file. It holds a buffer of 4096
      bytes for reading and one for writing, so it takes about 8 KB of the heap
      of the program.],
    [#cmd("UFSDDESC")], [The handle of an open directory.],
    [#cmd("UFSCWD")], [The working directory of a session; the field
      #cmd("path") has 256 characters.],
    [#cmd("UFSDLIST")], [One directory entry (below).],
    [#cmd("UFSSTATFS")], [The totals of a file system, filled by
      #cmd("ufs_statfs") (@ref-lib-statfs). Release 2.0.0 and later.],
    [#cmd("UFS_STFS_RDONLY"), #cmd("UFS_STFS_OWNER")], [The bits 0x01 and 0x02 of
      the field #cmd("flags") of #cmd("UFSSTATFS"). Release 2.0.0 and later.],
    [#cmd("UFS_USER")], [The identity of a session, filled by #cmd("ufs_getuser")
      (@ref-lib-getuser). Release 2.0.0 and later.],
    [#cmd("UFS_MAXGROUPS")], [16, the number of further groups that a session
      holds. Release 2.0.0 and later.],
    [#cmd("UFS_PATH_MAX")], [256, the size of a path buffer, the end mark
      included.],
    [#cmd("UFS_FNAME_MAX")], [255, the longest name of a directory entry, without
      its end mark. Release 2.0.0 and later. Every file system that UFSD 2.0.0
      mounts holds names of up to 255 characters (#cmd("ufs_statfs") gives the
      number of the file system). The server of an earlier release held names of
      up to 59.],
    [#cmd("UFS_EOF")], [-1, the end-of-file value of the functions that read a
      character.],
    [#cmd("UFS_SEEK_SET"), #cmd("UFS_SEEK_CUR"), #cmd("UFS_SEEK_END")], [0, 1 and 2.
      They are declared for #cmd("ufs_fseek"), which does not use them.],
  )
]

#tab(caption: [The fields of UFSDLIST])[
  #table(columns: (1.2in, 1.1in, 1fr),
    [Field], [Type], [Contents],
    [#cmd("inode_number")], [unsigned], [The number of the inode.],
    [#cmd("filesize")], [unsigned], [The size in bytes. A directory has the
      size of its entries. A symbolic link has the length of its target.],
    [#cmd("name")], [char[256]], [The name, ended by a null character. Before
      release 2.0.0 the field was #cmd("char[60]") and cut a name at 59
      characters. From release 2.0.0 it holds a name of up to 255 characters
      (#cmd("UFS_FNAME_MAX") + 1 bytes), so a #cmd("UFSDLIST") is 200 bytes larger.
      A name of 60 or more characters can occur from release 2.0.0.],
    [#cmd("attr")], [char[11]], [Ten characters and a null character. The first
      is #cmd("d") for a directory, #cmd("l") for a symbolic link (from release
      2.0.0) or #cmd("-") for anything else (no other type character occurs),
      then #cmd("rwx") for the owner, the group and the others, with #cmd("-")
      for a missing bit.],
    [#cmd("owner")], [char[9]], [The owner. From release 2.0.0 it is the number
      of the user that the inode holds, as decimal text, such as #cmd("1000") or
      #cmd("0"), and empty if the number has more than 8 digits. (Servers of
      earlier releases gave a name, empty for a file that was created without
      one.)],
    [#cmd("group")], [char[9]], [The group: the number of the group as decimal
      text, as for the owner.],
    [#cmd("nlink")], [unsigned short], [The number of links: for a file, the
      number of its names\; for a directory, 2 plus its subdirectories (release
      2.0.0 and later, see @ref-lib-mkdir).],
    [#cmd("mtime")], [mtime64_t], [The time of the last change, in milliseconds
      (type from #cmd("<ext/time64.h>") of LIBC/370).],
  )
]

== Session Functions <ref-lib-session>

=== ufsnew <ref-lib-ufsnew>

#idx("ufsnew")
#screen(```
UFS *ufsnew(void);
```)

Opens a session with UFSD and returns its handle. The session starts at the
root directory, with no user ID, and with the permission value 0755 in the
handle.

*Return value:* the handle, or NULL. There is no return code, and the library
of release 2.0.0 does not set #cmd("errno"). NULL means: there is no entry
#cmd("UFS2") (UFSD is not running, or it is a release before 2.0.0), the anchor
has another layout, UFSD is not active or has not taken its SVC, UFSD
answered with an error (for example, it has no free session: the limit is 64,
@ref-lim-limits, or no free request block: there are 32), or the library could not allocate the handle; in the last
case it closes the session again. The causes cannot be told apart by the
return value. The library of an earlier release set #cmd("errno") to 1 for a
task that was not authorised (LIBC/370 2.19.0 and later; earlier releases ended
the step with the abend S047). That does not happen from release 2.0.0.

=== ufsfree <ref-lib-ufsfree>

#idx("ufsfree")
#screen(```
void ufsfree(UFS **ufs);
```)

Closes the session and frees the handle. UFSD releases the files and directories
that the session still holds. The text that a file handle has collected is not
sent, and the memory of the file handles stays with the program. The pointer is
set to NULL. A NULL pointer or a
handle that is not one is ignored. A failure of the request is not reported.

=== ufs_setuser <ref-lib-setuser>

#idx("ufs_setuser")
#screen(```
int ufs_setuser(UFS *ufs, const char *userid, const char *group);
```)

Names the user of the session: the user ID against which UFSD checks the
#cmd("OWNER") of a mount (@ref-cfg-access), and the numbers that UFSD finds for it in
#cmd("/etc/passwd") and #cmd("/etc/group"). Only the first 8 characters of each name are
used. *Only an authorized caller may call it* (@ref-cfg-identity): from release
2.0.0, UFSD answers any other caller with #cmd("UFSD_RC_PERM") (84) and changes nothing.
Before release 2.0.0 every caller could name any user.

UFSD maps the user ID through the files: the session gets the uid, the gid and the
further groups of the line of #cmd("/etc/passwd") and the lines of #cmd("/etc/group") that name
it. A user ID that has no line in #cmd("/etc/passwd") gets the uid and the gid 65534 (#cmd("nobody")) and
no further group. The name stays the user ID in both cases. A NULL or empty
#cmd("group") leaves the group name of the session empty. UFSD does not
map a gid to a name, and does not look the group up: the name is only what the
session carries and what #cmd("ufs_getuser") returns.

The user ID and the group also become the owner and the group of the files and
directories that the session creates afterwards. A session of an authorized
program has no user ID, and an empty owner, until it calls #cmd("ufs_setuser") or
#cmd("ufs_setids"). The comparison with the #cmd("OWNER") of the mount is *case
sensitive*: #cmd("ufs_setuser(ufs, \"mike\", NULL)") against
#cmd("OWNER(MIKE)") gets #cmd("UFSD_RC_EACCES") when the session wants to write. UFSD checks
the right to write again at every #cmd("ufs_fwrite"), not only when the file is
opened: a file that is open for writing fails with #cmd("UFSD_RC_EACCES") after
#cmd("ufs_setuser") has named another user.

*Return value:* 0, or a return code. #cmd("UFSD_RC_INVALID") if #cmd("ufs") or
#cmd("userid") is NULL, and -1 if the request did not reach UFSD; both are
returned without being stored. Any other result is stored for
#cmd("ufs_last_rc"): #cmd("UFSD_RC_PERM") (84) for a caller that is not authorized,
#cmd("UFSD_RC_BADSESS") for a session that UFSD does not know. *The name is not
checked*: an authorized program may name any user, and a program that names the
owner of a mount passes the check of the mount.

=== ufs_setids <ref-lib-setids>

#idx("ufs_setids")
#screen(```
int ufs_setids(UFS *ufs, const char *userid, const char *group,
               unsigned uid, unsigned gid, const unsigned *groups,
               unsigned ngroups);
```)

Release 2.0.0 and later. As #cmd("ufs_setuser"), but UFSD does not look at the files:
the session gets the #cmd("uid"), the #cmd("gid") and the #cmd("ngroups") further groups
in #cmd("groups"), as they are given. #cmd("userid") and #cmd("group") are the names of
the session, as for #cmd("ufs_setuser"). For a caller that is not authorized the
answer is #cmd("UFSD_RC_PERM") (84), and the session stays what it was.

*Return value:* 0, or a return code. #cmd("UFSD_RC_INVALID") if #cmd("ufs") or #cmd("userid")
is NULL, if #cmd("ngroups") is more than #cmd("UFS_MAXGROUPS") (16), or if #cmd("ngroups") is above 0 and #cmd("groups") is NULL\;
the library sends nothing then, and stores nothing for #cmd("ufs_last_rc"). -1 if the
request did not reach UFSD. Any other result is stored.

=== ufs_getuser <ref-lib-getuser>

#idx("ufs_getuser")
#screen(```
int ufs_getuser(UFS *ufs, UFS_USER *out);
```)

Release 2.0.0 and later. Fills #cmd("out") with the identity of the session:

#tab(caption: [The fields of UFS_USER])[
  #table(columns: (1.2in, 1.3in, 1fr),
    [Field], [Type], [Contents],
    [#cmd("uid")], [unsigned], [The user number.],
    [#cmd("gid")], [unsigned], [The group number.],
    [#cmd("ngroups")], [unsigned], [How many of the entries of #cmd("groups") are in use,
      0 to 16.],
    [#cmd("source")], [unsigned], [Where the identity comes from: 0 for #cmd("nobody"),
      because the program has no ACEE or its user ID has no line in
      #cmd("/etc/passwd"), 1 for the user ID of the ACEE of a program that is not
      authorized, mapped through the files, 2 for what #cmd("ufs_setuser") or
      #cmd("ufs_setids") of an authorized program set.],
    [#cmd("groups")], [unsigned[16]], [The further groups, not the gid.],
    [#cmd("owner")], [char[9]], [The user ID of the session, which the #cmd("OWNER") of a
      mount is compared with. Empty for a program without ACEE, and for an authorized
      program that has not named a user.],
    [#cmd("group")], [char[9]], [The group name that an authorized program gave
      #cmd("ufs_setuser") or #cmd("ufs_setids"). Empty otherwise.],
  )
]

*Return value:* 0, or a return code. #cmd("UFSD_RC_INVALID") if #cmd("ufs") or #cmd("out") is
NULL (nothing is sent and nothing stored), #cmd("UFSD_RC_BADSESS") for a session that UFSD does
not know, and -1 if the request did not reach UFSD. Any other result is stored for
#cmd("ufs_last_rc"). A reply that is shorter than the structure gives #cmd("UFSD_RC_INVALID").

=== ufs_last_rc <ref-lib-lastrc>

#idx("ufs_last_rc")
#screen(```
int ufs_last_rc(UFS *ufs);
```)

Returns the code that a function stored in the session handle last, or -1 if
#cmd("ufs") is NULL. The functions that store it are #cmd("ufs_chgdir"),
#cmd("ufs_mkdir"), #cmd("ufs_rmdir"), #cmd("ufs_remove"), #cmd("ufs_stat"),
#cmd("ufs_fopen"), #cmd("ufs_setuser"), from release 2.0.0 #cmd("ufs_lstat"),
#cmd("ufs_symlink"), #cmd("ufs_readlink"), #cmd("ufs_rename"),
#cmd("ufs_link"), #cmd("ufs_utime"), #cmd("ufs_statfs"), #cmd("ufs_setids") and
#cmd("ufs_getuser"), and from release 2.1.0 #cmd("ufs_removeat") and
#cmd("ufs_rmdirat"). They store 0 on
success.
#cmd("ufs_diropen"), #cmd("ufs_ldiropen") and #cmd("ufs_diropenat") store the
code of a failure and nothing on success. No other function stores it. #cmd("ufs_rename"), #cmd("ufs_link"),
#cmd("ufs_utime") and #cmd("ufs_statfs") store the code in every case,
#cmd("UFSD_RC_INVALID") for a refused argument and -1 if the request did not
reach UFSD, except that a NULL #cmd("ufs") stores nothing. A
function that fails before it sends the request stores nothing in these cases:
a NULL #cmd("ufs") (the other arguments, too, for #cmd("ufs_stat"),
#cmd("ufs_lstat"), #cmd("ufs_fopen"), #cmd("ufs_setuser"), #cmd("ufs_setids") and
#cmd("ufs_getuser")), an empty path or
a path of 256 characters or more for #cmd("ufs_stat") and #cmd("ufs_lstat"), a
path of 256 characters or more for #cmd("ufs_fopen") (252 or more before release 2.0.0). #cmd("ufs_setuser"),
#cmd("ufs_setids") and #cmd("ufs_getuser") store nothing for -1 either. #cmd("ufs_chgdir"), #cmd("ufs_mkdir"),
#cmd("ufs_rmdir"), #cmd("ufs_remove"), #cmd("ufs_symlink") and
#cmd("ufs_readlink") do store #cmd("UFSD_RC_INVALID") when the library refuses
an empty path or a path of 256 characters or more (for #cmd("ufs_symlink"), an
empty target or a target and a path of 255 characters or more together).

== The Permission Check <ref-lib-perm>

#idx("permissions")
#idx("access control", "mode bits")
Release 2.0.0 and later. UFSD holds a call to the mode bits of what it touches,
with the identity that it gave the session (@ref-lib-getuser): the uid, the gid
and the other groups. Before this release the mode bits, the owner and the group
of a file were information and no check read them. The rules are those of Unix,
and one module of the server applies them:

- *The user 0 passes every check.* The only exception: it may not execute a file
  that has no execute bit at all.
- *Anybody else is held to the owner bits if its uid is the owner of the file,
  otherwise to the group bits if its gid or one of its other groups is the group
  of the file, otherwise to the other bits.* Only one of the three sets counts:
  an owner who has no access in the owner bits is not given the access of the
  group or of the others.
- *The owner or the group of an inode that is not a number of up to eight digits
  matches nobody.* A check fails closed. A session whose identity is
  #cmd("nobody") (uid 65534) is an ordinary user: it owns what #cmd("nobody") created.
- *Search.* Every directory on the way of a path needs the execute bit for the
  session: the start of the walk, each directory that is entered, and the root
  again after an absolute target of a symbolic link. A symbolic link does not open
  a directory that the session could not search. The directory that the path
  names is not searched for the call that names it, so #cmd("ufs_stat") of a
  directory needs search on the directories above it and nothing on the directory
  itself.

#tab(caption: [What each call needs, for the session that makes it])[
  #table(columns: (2.1in, 1fr),
    [Call], [What it needs],
    [#cmd("ufs_fopen") for reading], [Read on the file.],
    [#cmd("ufs_fopen") for writing, the file exists], [Write on the file (the call
      empties it).],
    [#cmd("ufs_fopen") for writing, the file is new], [Write and search on the
      directory that will hold it.],
    [#cmd("ufs_diropen"), #cmd("ufs_ldiropen")], [Read on the directory.],
    [#cmd("ufs_diropenat")], [Search on the open directory, read on the
      directory that is opened (release 2.1.0).],
    [#cmd("ufs_chgdir")], [Search on the directory.],
    [#cmd("ufs_mkdir"), #cmd("ufs_symlink"), #cmd("ufs_link"), #cmd("ufs_remove"),
      #cmd("ufs_rmdir"), #cmd("ufs_rename"), and from release 2.1.0
      #cmd("ufs_removeat"), #cmd("ufs_rmdirat")], [Write and search on every directory
      whose entries change. #cmd("ufs_link") asks nothing of the file. A directory
      that is moved to another parent needs write on itself, too.],
    [A directory with the sticky bit (#cmd("01000"))], [An entry may be removed or
      replaced only by the owner of the entry, the owner of the directory, or the
      user 0. Any other caller gets #cmd("UFSD_RC_PERM"), although it may write
      the directory.],
    [#cmd("ufs_utime") with times], [The owner of the file, or the user 0
      (#cmd("UFSD_RC_PERM")).],
    [#cmd("ufs_utime") without times (the current time)], [The owner, the user 0, or
      write on the file.],
    [#cmd("ufs_chmod"), #cmd("ufs_chown")], [The rules of their entries.],
    [#cmd("ufs_stat"), #cmd("ufs_lstat"), #cmd("ufs_statfs"),
      #cmd("ufs_readlink")], [Search on the directories of the path, and nothing on
      the object.],
    [#cmd("ufs_fread"), #cmd("ufs_fwrite"), #cmd("ufs_dirread") and the other
      calls on an open file], [Nothing more. The open was the check. The mode and
      the #cmd("OWNER()") of the mount are still checked at every write
      (@ref-lib-setuser).],
  )
]

The refusal is #cmd("UFSD_RC_EACCES") (72) for a missing bit and
#cmd("UFSD_RC_PERM") (84) for an operation that only an owner may do. The check of
the mount comes on top of these, and it too has to pass: a file system that is
mounted read only refuses every write with #cmd("UFSD_RC_ROFS"), and
the #cmd("OWNER()") of a mount (@ref-cfg-access) refuses a session of another
user ID.

A file that a program creates belongs to the uid of the session, and to the
group of the directory in which it is made. Its mode is the value of
#cmd("ufs_set_create_perm") (@ref-lib-fields) if the program called it, and
#cmd("rw-r--r--") for a file and #cmd("rwxr-xr-x") for a directory if it did not.
A caller that is not the user 0, and is not in the group of the directory, does not
get the setgid bit that it asked for. A uid above 99 999 999 cannot be written to
an inode, and a session of such a user cannot create anything: it gets
#cmd("UFSD_RC_EACCES"). UFSD runs no programs, so the setuid and setgid bits
are stored and returned and have no other effect.

#note[The user 0 is whoever #cmd("/etc/passwd") says is 0. An MVS user that is
mapped to the uid 0 is root for UFSD, and so is an authorized program that calls
#cmd("ufs_setuser") or #cmd("ufs_setids") with 0. The files #cmd("/etc/passwd")
and #cmd("/etc/group") are protected by their mode and nothing else
(@ref-cfg-identity).]

== Directory Functions <ref-lib-dir>

A path is absolute if it begins with a slash. Otherwise UFSD takes it from the
working directory of the session. A name in a path has at most 255
characters (release 2.0.0 and later\; 59 before). How UFSD resolves a path, and what a symbolic link in it does, is in
@ref-lib-links.
A directory grows by one block when no entry is free, as a file does, and
has no fixed number of entries (@ref-lim-limits). The next #cmd("ufs_fopen")
that creates a file or #cmd("ufs_mkdir") gets #cmd("UFSD_RC_NOSPACE") when the
disk has no free block for it. UFSD releases before 2.0.0 held 1024 entries at the
block size of 4096, the entries #cmd(".") and #cmd("..") included, and gave
#cmd("UFSD_RC_NOSPACE") for the next one, also when the disk was empty.

#tab(caption: [The length of a path])[
  #table(columns: (2.3in, 0.9in, 1fr),
    [Function], [Guaranteed], [A longer path],
    [#cmd("ufs_chgdir"), #cmd("ufs_mkdir"), #cmd("ufs_rmdir"),
      #cmd("ufs_remove")], [255], [Return #cmd("UFSD_RC_INVALID") before a
      request is sent; the code is stored for #cmd("ufs_last_rc"). UFSD 1.5.0
      cut a path of 256 characters or more to 255 and sent it with its 256th
      character in place of the terminating null\; UFSD 1.5.1 and later refuse it.],
    [#cmd("ufs_diropen")], [255], [Returns NULL; #cmd("ufs_last_rc") is not set (a path of 256 characters or more is refused before a request is sent).],
    [#cmd("ufs_ldiropen")], [255], [Returns NULL for a path of 256 characters or
      more, before a request is sent; #cmd("UFSD_RC_INVALID") is stored for
      #cmd("ufs_last_rc") (release 2.1.0).],
    [#cmd("ufs_stat"), #cmd("ufs_lstat")], [255], [Return #cmd("UFSD_RC_INVALID")\;
      the code is not stored for #cmd("ufs_last_rc").],
    [#cmd("ufs_readlink")], [255], [Returns #cmd("UFSD_RC_INVALID") before a
      request is sent; the code is stored for #cmd("ufs_last_rc").],
    [#cmd("ufs_symlink")], [254 for target and path together], [Returns
      #cmd("UFSD_RC_INVALID") before a request is sent, if the target and the
      path have 255 characters or more together; the code is stored for
      #cmd("ufs_last_rc"). Target and path travel in one request of 256 bytes,
      each with its null character.],
    [#cmd("ufs_fopen")], [255], [Returns NULL for a path of 256 characters or more;
      #cmd("ufs_last_rc") is not set. Before release 2.0.0 the limit was 251: the
      request is the mode as a word and the path with its null character. From
      release 2.0.0 a path of 252 to 255 characters is sent with a mode of one byte
      and without the null character, which only a server of release 2.0.0 reads.],
    [#cmd("ufs_rename"), #cmd("ufs_link")], [254 together], [The two paths go in
      one request of 256 bytes, each with its end mark. A pair whose lengths add
      up to more than 254 characters gets #cmd("UFSD_RC_INVALID") before a
      request is sent\; the code is stored for #cmd("ufs_last_rc").],
    [#cmd("ufs_utime")], [235], [The request starts with 20 bytes of times and
      flags. A longer path gets #cmd("UFSD_RC_INVALID") before a request is
      sent\; the code is stored.],
    [#cmd("ufs_statfs")], [255], [A path of 256 characters or more gets
      #cmd("UFSD_RC_INVALID") before a request is sent\; the code is stored.],
  )
]

=== Paths and Symbolic Links <ref-lib-links>

#idx("symbolic link")
#idx("path resolution")
This section holds from release 2.0.0. Every call that takes a path hands it to
UFSD, and UFSD resolves it name by name:

+ *The start.* A path with a leading slash starts at the root of the tree. The
  file system is the one of the longest mount point that is a prefix of the
  path, by whole names; if there is none, it is the root file system. Any other
  path starts at the working directory of the session, on the file system that
  holds it. If that directory has been removed, or its file system unmounted,
  the path gives 28 (NOFILE) (@ref-lib-chgdir, @ref-lib-unmount).
+ *The names.* Repeated slashes count as one. A name has at most 255 characters
  (release 2.0.0 and later\; 59 before)\; a longer one gives 64
  (NAMETOOLONG). A directory of the path that does not
  exist gives 28 (NOFILE), one that is a file gives 36 (NOTDIR). Before release
  2.0.0 a longer name gave 28 (NOFILE). Releases before 1.5.4 read a file in
  the directory part as a directory: its data blocks were taken for entries.
+ *Mounts.* A mount point is the root of the file system that is mounted on it,
  also in the middle of a path. #cmd("..") in the root of a mounted file system
  is the directory that holds the mount point.
+ *A symbolic link* is replaced by its target, and the rest of the path is
  appended after a slash. A relative target starts in the directory that holds
  the link. An absolute target starts at the root of the tree and finds its file
  system through the mount points, so it may leave the file system of the link.
  #cmd("..") after a link is the parent of the directory that the link leads to.
+ *The limit.* One path may cross 8 links; the ninth gives 76 (LOOP). The
  links are counted over the whole path: those in the directory part and the one
  in the last name, and the links that a target crosses in turn. If the path
  grows to 512 characters or more while the links are replaced, the call gets
  64 (NAMETOOLONG). The links are not cached: each costs one read of a block.

The last name is followed or not as the call needs:

#tab(caption: [The calls and a link in the last name])[
  #table(columns: (2.3in, 0.9in, 1fr),
    [Call], [Followed], [Result for a link],
    [#cmd("ufs_stat")], [yes], [Describes what the link leads to; 28 (NOFILE)
      if that does not exist.],
    [#cmd("ufs_fopen")], [yes], [Opens what the link leads to. For reading, 28
      (NOFILE) if that does not exist. For writing, a link that leads nowhere
      creates the name it points at, if its directory exists, as #cmd("open")
      does in Unix. 40 (ISDIR) for a directory.],
    [#cmd("ufs_chgdir"), #cmd("ufs_diropen")], [yes], [Act on the directory that
      the link leads to; 36 (NOTDIR) if that is a file, 28 (NOFILE) if it does
      not exist.],
    [#cmd("ufs_utime")], [yes], [Sets the times of what the link leads to; 28
      (NOFILE) if that does not exist.],
    [#cmd("ufs_statfs")], [yes], [Gives the totals of the file system of what the
      link leads to; 28 (NOFILE) if that does not exist.],
    [#cmd("ufs_lstat")], [no], [Describes the link.],
    [#cmd("ufs_ldiropen")], [no], [36 (NOTDIR). Release 2.1.0.],
    [#cmd("ufs_readlink")], [no], [Reads the link.],
    [#cmd("ufs_remove")], [no], [Removes the link and gives its inode and its
      block back. What the link leads to is not touched.],
    [#cmd("ufs_symlink")], [no], [A name that exists is 32 (EXIST), whatever it
      is.],
    [#cmd("ufs_rename")], [no], [The old name may be a link: the link moves, and
      what it leads to is not touched. A link under the new name is a name that
      exists: it is replaced like a file, also one that leads to a directory.],
    [#cmd("ufs_link")], [no], [The old name may be a link: the link gets a
      second name, and the link count of the link goes up. A link under the new
      name is a name that exists: 32 (EXIST).],
    [#cmd("ufs_mkdir")], [no], [A link is a name that exists: 32 (EXIST). The
      call does not create the directory that a link without a target names.],
    [#cmd("ufs_rmdir")], [no], [36 (NOTDIR). The directory that the link leads
      to stays.],
  )
]

#cmd("ufs_diropenat"), #cmd("ufs_removeat") and #cmd("ufs_rmdirat") take no
path, but the name of one entry (@ref-lib-at). They never follow a link.

The codes 28, 36, 64 and 76 can come from the resolution of any call that takes
a path, in addition to the codes of its entry. So can 52 (IO).

#idx("UFSD_RC_IO")
#idx("I/O error", "in a path")
UFSD answers 52 when it cannot read a directory or an
inode that it needs to resolve the path, or has no storage to read it. A name
counts as not there only after UFSD has read its whole directory, so a call that
gets 52 here has created no name. 52 comes also if a link on the disk is
damaged: its size is more than 255 or more than a block, its block is missing or
cannot be read, or its target holds a null character. A link of the size 0 gives
28 (NOFILE). Releases 1.5.3 and earlier, and the release candidate 2.0.0-rc1,
took a directory that could not be read for one without the name, and could
create the name a second time.

A link is an inode of its own and holds its target in one data block
(@ref-lim-format). A target is stored as it was given and is not checked when
the link is made.

=== ufs_chgdir <ref-lib-chgdir>

#idx("ufs_chgdir")
#screen(```
int ufs_chgdir(UFS *ufs, const char *path);
```)

Changes the working directory of the session. On success the library copies
#cmd("path") as it is, not as a resolved path, into the field #cmd("path") of
#cmd("ufs_get_cwd")\; after #cmd("ufs_chgdir(ufs, \"..\")") that field reads
#cmd("..").

*Return value:* 0, or a return code, or -1 (NULL #cmd("ufs") or no delivery).
#cmd("UFSD_RC_INVALID") for an empty or NULL path or one of 256 characters or more, #cmd("UFSD_RC_NOFILE") if the path does
not exist, #cmd("UFSD_RC_NOTDIR") if it is not a directory,
#cmd("UFSD_RC_IO") if the file system cannot be read.

#idx("directory", "current, removed")
Release 2.0.0 and later: the working directory can be removed, by
#cmd("ufs_rmdir") or by a #cmd("ufs_rename") onto it while it is empty, by this
session or by another one. After that, every request of the session with a
relative path ends with #cmd("UFSD_RC_NOFILE") (28) and changes nothing. This
holds also for #cmd(".") and #cmd(".."), so #cmd("ufs_chgdir(ufs, \"..\")")
does not lead out. Absolute paths work. After a #cmd("ufs_chgdir") with an
absolute path to a directory that exists, relative paths work again. The field
#cmd("path") of #cmd("ufs_get_cwd") keeps its text. A working directory that is
renamed or moved stays the working directory. Releases before 2.0.0 went on
using the removed directory: once a new directory had taken its inode, relative
paths started in the new one.

The session loses its working directory in the same way when the file system
that holds it is unmounted (@ref-lib-unmount).

=== ufs_mkdir <ref-lib-mkdir>

#idx("ufs_mkdir")
#screen(```
int ufs_mkdir(UFS *ufs, const char *path);
```)

Creates a directory. The parent has to exist. The directory is created with the
mode that #cmd("ufs_set_create_perm") gave the handle, and with #cmd("rwxr-xr-x")
if the program never called it. It belongs to the uid of the session and to the
group of its parent directory (@ref-lib-perm). Release 2.0.0 and later: the number of links of the
parent goes up by 1, for the #cmd("..") of the new directory. A directory has
2 links and one more for each subdirectory\; #cmd("ufs_mkdir"),
#cmd("ufs_rmdir") and #cmd("ufs_rename") of a directory keep the count. A
directory that an earlier release made does not count its subdirectories: its
count stays what it was, and a removal never lowers a count below 2.

*Return value:* 0, or a return code, or -1. Codes: #cmd("UFSD_RC_EXIST"),
#cmd("UFSD_RC_NOFILE") (also if an intermediate directory is missing),
#cmd("UFSD_RC_ROFS"), #cmd("UFSD_RC_EACCES"), #cmd("UFSD_RC_NOINODES"),
#cmd("UFSD_RC_NOSPACE"), #cmd("UFSD_RC_IO") and #cmd("UFSD_RC_INVALID") for an
empty or NULL path or one of 256 characters or more.

=== ufs_rmdir <ref-lib-rmdir>

#idx("ufs_rmdir")
#screen(```
int ufs_rmdir(UFS *ufs, const char *path);
```)

Removes an empty directory. A symbolic link is not removed by this call, not
even one that leads to a directory: use #cmd("ufs_remove"). #cmd("path") ends
with the name of the directory.
A path whose last name is #cmd(".") or #cmd("..") is
refused with #cmd("UFSD_RC_INVALID"), also with a slash at its end, and nothing
is changed. A path that does not exist gives #cmd("UFSD_RC_NOFILE"). In releases
before 1.5.4 a path that ends in #cmd(".") could succeed and damage the file
system.
Release 2.0.0 and later: the number of links of the parent goes down by 1, but
not below 2. A handle that is open on the directory does not stop the removal
(@ref-lib-diropen). Nor does a session that has it as its working directory:
that session loses it (@ref-lib-chgdir).
Release 2.0.0 and later: a directory with a damaged block pointer can give
#cmd("UFSD_RC_NOTEMPTY") although it shows no entries (@ref-lim-badptr).

*Return value:* 0, or a return code, or -1. Codes: #cmd("UFSD_RC_NOFILE"),
#cmd("UFSD_RC_NOTDIR"), #cmd("UFSD_RC_NOTEMPTY"), #cmd("UFSD_RC_INVALID") (the
root, a last name of #cmd(".") or #cmd(".."), an empty path, or a path of 256
characters or more), #cmd("UFSD_RC_ROFS"), #cmd("UFSD_RC_EACCES"),
#cmd("UFSD_RC_IO").

=== ufs_remove <ref-lib-remove>

#idx("ufs_remove")
#screen(```
int ufs_remove(UFS *ufs, const char *path);
```)

Removes a file. A directory is removed by #cmd("ufs_rmdir"). A symbolic link is
removed by this call, also one that leads to a directory or nowhere, and only
the link: what it leads to stays (from release 2.0.0). The call takes one
name away, and the file goes when its last name goes\; a file with more than one
name (@ref-lib-link) stays under the others.

Release 2.0.0 and later: if any session has a file open on the inode when its
last name is removed, the inode stays, with a link count of 0, and so do its
blocks, until the last close of the file. The name is free at once. The
open handles go on reading and writing. The blocks are freed at the last
#cmd("ufs_fclose") of the file, when the session of the last handle ends with
#cmd("ufsfree"), when UFSD releases the session of a client that is gone
(@ref-cmd-sessions), and at an unmount of the file system or a stop of UFSD.
After an abend or a cancel of UFSD they stay taken until #cmd("UFSFSCK") frees
them (@ref-stc-unlinked). Only open files count, those of all sessions
together\; an open directory does not. The same holds for a
#cmd("ufs_rename") that replaces a file. Release 1.5.4 keeps such a
file until its last close, too. Releases before 1.5.4 freed the blocks at the
removal, also for a file that was open.

#note[The session of a batch program that ends without #cmd("ufs_fclose") and
#cmd("ufsfree"), or of a cancelled or abended batch job, is not released at the
moment the job ends. #cmd("SESSIONS PRUNE") releases it, and so does the next
session open from the same initiator under another job
(@ref-cmd-sessions). The blocks of a removed file that was open stay held until
then.]

#idx("ufs_remove", "interrupted")
#idx("ufs_rmdir", "interrupted")
#idx("ufs_rename", "interrupted")
Release 2.0.0 and later: UFSD writes to the disk first that the name is gone,
then the cleared inode, and only then frees the blocks and the inode. After a
failed read or write, or an end of the server, no file on the disk names a free
block and no name leads to a free inode. A call that returns
#cmd("UFSD_RC_IO") can have removed the name all the same, and blocks and
inodes can stay taken until #cmd("UFSFSCK") with #cmd("REPAIR") frees them
(@ref-fsck-repair). The same holds for #cmd("ufs_rmdir"), for a
#cmd("ufs_rename") onto an existing name, for the last close of a removed file,
and for a #cmd("ufs_mkdir") or #cmd("ufs_symlink") that fails.

*Return value:* 0, or a return code, or -1. Codes: #cmd("UFSD_RC_NOFILE"),
#cmd("UFSD_RC_ISDIR"), #cmd("UFSD_RC_ROFS"), #cmd("UFSD_RC_EACCES"),
#cmd("UFSD_RC_IO"), #cmd("UFSD_RC_INVALID") for an empty path, a path of 256
characters or more, or the root.

=== ufs_diropen <ref-lib-diropen>

#idx("ufs_diropen")
#screen(```
UFSDDESC *ufs_diropen(UFS *ufs, const char *path,
                      const char *pattern);
```)

Opens a directory and reads all its entries into the memory of the program, sorted
by name with #cmd("strcmp"), the entries #cmd("."), #cmd("..") first. A change
made later is not seen by the handle. Each entry takes 48 bytes of the heap and
its name with the null character (release 2.0.0 and later\; earlier releases
took about 112 bytes for each entry, whatever the name). The names are kept
in one buffer. #cmd("pattern") is accepted and *ignored*: all entries are
returned.

An entry whose name has more than 59 characters comes from UFSD cut at 59, and
#cmd("ufs_diropen") asks for the whole name with one more request, #cmd("DIRNAME")
(@ref-lib-codes). If that request fails, #cmd("ufs_diropen") fails, so that a
name is never shown cut. This holds from release 2.0.0.

The table of entries starts with room for 32 entries and doubles when it is
full, and the buffer of the names starts with 512 bytes and doubles in the same
way. While one grows, the old and the new one exist together, which is one
and a half times the size of the new one. An open directory takes one of the 64
files of the session (@ref-lim-limits).

#idx("directory", "removed while open")
An open handle does not keep a directory: #cmd("ufs_rmdir"), or a
#cmd("ufs_rename") onto an empty directory, removes it at once. Release 2.0.0
and later: UFSD then reads nothing more for the handle. The request
#cmd("DIRREAD") reports the end of the directory, and #cmd("DIRNAME") ends with
#cmd("UFSD_RC_NOFILE") (28). The handle stays open, and counts as a file of
the session, until #cmd("ufs_dirclose"). A listing that #cmd("ufs_diropen") has
returned does not change. If the directory goes while #cmd("ufs_diropen") is still
reading, the listing ends there, without an error. The exception is a name of
more than 59 characters that was read, but whose rest was not yet asked for:
then #cmd("DIRNAME") fails, and #cmd("ufs_diropen") returns NULL with
#cmd("UFSD_RC_IO").

*Return value:* the handle, or NULL if the path is 256 characters or longer, the
directory cannot be read or the program has no memory for the handle or the
entries. Release 2.0.0 and later: #cmd("ufs_last_rc") holds the code that UFSD
answered when it refused the open (#cmd("UFSD_RC_NOFILE"),
#cmd("UFSD_RC_NOTDIR"), #cmd("UFSD_RC_EACCES") for a directory without read or
on a path without search, #cmd("UFSD_RC_NOREQ") when the 64 files of the session
or the 256 files of the system are open, #cmd("UFSD_RC_IO") when a directory of
the path cannot be read), or -1 if the request did not reach UFSD,
and #cmd("UFSD_RC_IO") if UFSD accepted the open and the allocation or a read
failed. A path of 256 characters or more, and a NULL argument, return NULL before a
request is sent, and leave #cmd("ufs_last_rc") as it was. Releases before 2.0.0
stored the code only for #cmd("UFSD_RC_IO"): after a refused open it still held
the code of an earlier call.

=== ufs_dirread <ref-lib-dirread>

#idx("ufs_dirread")
#screen(```
UFSDLIST *ufs_dirread(UFSDDESC *ddesc);
```)

Returns the next entry, or NULL after the last. The pointer is that of one
structure in the handle that the next call overwrites; copy what you need.

=== ufs_dirclose <ref-lib-dirclose>

#idx("ufs_dirclose")
#screen(```
void ufs_dirclose(UFSDDESC **pddesc);
```)

Closes the directory, frees the entries and the handle, and sets the pointer to
NULL.

=== ufs_ldiropen <ref-lib-ldiropen>

#idx("ufs_ldiropen")
#screen(```
UFSDDESC *ufs_ldiropen(UFS *ufs, const char *path);
```)

Release 2.1.0 and later. Opens a directory as #cmd("ufs_diropen") does, but does
not follow a symbolic link in the last component of #cmd("path"). The links in
the other components are followed. The handle is read and closed with
#cmd("ufs_dirread") and #cmd("ufs_dirclose"). There is no pattern argument.

A slash at the end of the path changes nothing: #cmd("link/") is refused like
#cmd("link"). In #cmd("link/.") the link is not the last component, so it is
followed, and the call opens the directory that it leads to.

*Return value:* the handle, or NULL. The codes in #cmd("ufs_last_rc") are those
of #cmd("ufs_diropen"), and in addition #cmd("UFSD_RC_NOTDIR") for a symbolic
link, #cmd("UFSD_RC_INVALID") for an empty path or one of 256 characters or
more, and #cmd("UFSD_RC_NOTIMPL") from a server before release 2.1.0. A NULL
argument returns NULL and stores nothing. A success stores nothing.

=== ufs_diropenat, ufs_removeat and ufs_rmdirat <ref-lib-at>

#idx("ufs_diropenat")
#idx("ufs_removeat")
#idx("ufs_rmdirat")
#idx("directory", "calls on one entry")
#screen(```
UFSDDESC *ufs_diropenat(UFS *ufs, const UFSDDESC *dir,
                        const char *name);
int       ufs_removeat(UFS *ufs, const UFSDDESC *dir,
                       const char *name);
int       ufs_rmdirat(UFS *ufs, const UFSDDESC *dir,
                      const char *name);
```)

Release 2.1.0 and later. Each call works on one entry of a directory that is
open. The entry is named by the handle of its directory and its name, so what
the call acts on does not change when that directory, or one above it, is
renamed and something else takes its name.

#tab(caption: [The parameters])[
  #table(columns: (0.9in, 1fr),
    [Parameter], [Meaning],
    [#cmd("ufs")], [The session.],
    [#cmd("dir")], [An open directory of the same session, from
      #cmd("ufs_diropen"), #cmd("ufs_ldiropen") or #cmd("ufs_diropenat"). The
      call does not close it.],
    [#cmd("name")], [The name of one entry, not a path: 1 to 255 characters
      without a #cmd("/"), and not #cmd(".") or #cmd("..").],
  )
]

#cmd("ufs_diropenat") opens the directory #cmd("name") and reads its entries, as
#cmd("ufs_diropen") does. The handle that it returns is used and closed like any
other. #cmd("ufs_removeat") removes a file or a symbolic link, as
#cmd("ufs_remove") does (@ref-lib-remove). #cmd("ufs_rmdirat") removes an empty
directory, as #cmd("ufs_rmdir") does (@ref-lib-rmdir). What those entries say
about open files, the number of links and a removal that fails holds for the
two calls too.

A symbolic link is never followed. The permission bits and the mount are checked
at every call, the search right on #cmd("dir") included (@ref-lib-perm).

The handle stays with the directory that was opened. If a file system is mounted
over that directory afterwards, the three calls go on working in the directory
under the mount, while a path to it leads to the mounted file system.

#tab(caption: [A mount point as the name])[
  #table(columns: (1.6in, 1fr),
    [Call], [Result],
    [#cmd("ufs_diropenat")], [#cmd("UFSD_RC_XDEV") (80)],
    [#cmd("ufs_removeat")], [#cmd("UFSD_RC_ISDIR") (40)],
    [#cmd("ufs_rmdirat")], [#cmd("UFSD_RC_INVALID") (20)],
  )
]

*Return value:* #cmd("ufs_diropenat") returns the handle, or NULL with the code
in #cmd("ufs_last_rc")\; a success stores nothing. #cmd("ufs_removeat") and
#cmd("ufs_rmdirat") return 0 or a code, and store it for #cmd("ufs_last_rc").
With a NULL #cmd("ufs"), #cmd("ufs_diropenat") returns NULL, the other two return
-1, and nothing is stored.

#tab(caption: [The return codes of the three calls])[
  #table(columns: (2.1in, 1fr),
    [Code], [Cause],
    [#cmd("UFSD_RC_INVALID") (20)], [#cmd("dir") or #cmd("name") is NULL, which
      includes a handle that #cmd("ufs_dirclose") has closed; #cmd("dir") is not a
      directory handle; the name is empty, #cmd("."), #cmd("..") or has a
      #cmd("/")\; #cmd("ufs_rmdirat") of a mount point.],
    [#cmd("UFSD_RC_BADFD") (56)], [#cmd("dir") was opened with another session.],
    [#cmd("UFSD_RC_NAMETOOLONG") (64)], [The name has more than 255
      characters.],
    [#cmd("UFSD_RC_NOFILE") (28)], [There is no such entry, or the open directory
      has been removed.],
    [#cmd("UFSD_RC_NOTDIR") (36)], [#cmd("ufs_diropenat") and
      #cmd("ufs_rmdirat"): the entry is not a directory, a symbolic link
      included.],
    [#cmd("UFSD_RC_ISDIR") (40)], [#cmd("ufs_removeat"): the entry is a
      directory.],
    [#cmd("UFSD_RC_NOTEMPTY") (60)], [#cmd("ufs_rmdirat"): the directory is not
      empty.],
    [#cmd("UFSD_RC_XDEV") (80)], [#cmd("ufs_diropenat") of a mount point.],
    [#cmd("UFSD_RC_EACCES") (72)], [A permission bit is missing, or, for a
      removal, the #cmd("OWNER()") of the mount is another user.],
    [#cmd("UFSD_RC_PERM") (84)], [A removal in a directory with the sticky bit by
      a caller that owns neither the entry nor the directory.],
    [#cmd("UFSD_RC_ROFS") (68)], [A removal on a file system that is mounted read
      only.],
    [#cmd("UFSD_RC_NOREQ") (4)], [#cmd("ufs_diropenat"): the session or the system
      has no free file.],
    [#cmd("UFSD_RC_IO") (52)], [The file system of #cmd("dir") has been
      unmounted, or a read or write failed.],
    [#cmd("UFSD_RC_NOTIMPL") (24)], [The server is of a release before 2.1.0.
      Nothing is changed.],
    [-1], [The request did not reach UFSD.],
  )
]

=== ufs_stat <ref-lib-stat>

#idx("ufs_stat")
#screen(```
int ufs_stat(UFS *ufs, const char *path, UFSDLIST *out);
```)

Fills #cmd("out") with the entry of a path, as #cmd("ufs_dirread") gives it.
The field #cmd("nlink") is the number of names of a file, and for a directory
2 plus its subdirectories (see @ref-lib-mkdir for what that means on a directory
that an earlier release made).

From release 2.0.0 a symbolic link in the last name of the path is followed:
#cmd("out") describes what the link leads to, with its name. #cmd("ufs_lstat")
describes the link. For the root of a file system and for a mount point the
name is #cmd("/").

Release 2.0.0 and later: a name of more than 59
characters does not come with the answer of UFSD, which marks it. The library
then fills #cmd("name") with the last name of the path that was passed (up to
255 characters, the part after the last slash). That is the name of the entry,
except when a symbolic link was followed on the way: then it is the name of the
link. #cmd("ufs_dirread") has the whole name always.

*Return value:* 0, or a return code, or -1. #cmd("UFSD_RC_NOFILE") if the path
does not exist, #cmd("UFSD_RC_IO") if the file system cannot be read.
#cmd("UFSD_RC_INVALID") if an argument is NULL, the path is empty, or the path
is 256 characters or longer. None of these three cases stores the code for
#cmd("ufs_last_rc"), because the library refuses them before it sends a request.
From release 2.0.0 also the codes of @ref-lib-links.

=== ufs_lstat <ref-lib-lstat>

#idx("ufs_lstat")
#screen(```
int ufs_lstat(UFS *ufs, const char *path, UFSDLIST *out);
```)

From release 2.0.0. As #cmd("ufs_stat"), but a symbolic link in the last name of
the path is not followed. #cmd("out") describes the link: #cmd("attr[0]") is
#cmd("l"), #cmd("filesize") is the length of the target and #cmd("name") is the
name of the link. The links in the other names of the path are followed. For
anything that is not a link the answer is that of #cmd("ufs_stat").

*Return value:* as #cmd("ufs_stat"), and the code is stored or not under the
same conditions. A server of an earlier release answers
#cmd("UFSD_RC_NOTIMPL").

=== ufs_symlink <ref-lib-symlink>

#idx("ufs_symlink")
#screen(```
int ufs_symlink(UFS *ufs, const char *target, const char *path);
```)

From release 2.0.0. Creates the symbolic link #cmd("path") with the content
#cmd("target"). The target is any text of at least one character. It is stored
as given and is not looked at: it need not exist, and it may name the link
itself. The parent directory of #cmd("path") has to exist. A link has the mode
#cmd("rwxrwxrwx")\; its owner and its group are those of the session, as for a
file. It takes one inode and one data block of the file system, whatever the
length of the target. The last name of #cmd("path") is not followed: a name that
exists, a file, a directory, a link, a link that leads nowhere, the root or a
mount point, is not replaced.

#cmd("target") and #cmd("path") together have at most 254 characters, because
they travel in one request of 256 bytes, each with its null character. The
target of a link that this call has made has therefore at most 253.

*Return value:* 0, or a return code, or -1. Codes: #cmd("UFSD_RC_EXIST"),
#cmd("UFSD_RC_NOFILE") (the directory of the path does not exist),
#cmd("UFSD_RC_NOTDIR"), #cmd("UFSD_RC_NAMETOOLONG"), #cmd("UFSD_RC_LOOP"),
#cmd("UFSD_RC_ROFS"), #cmd("UFSD_RC_EACCES"), #cmd("UFSD_RC_NOINODES"),
#cmd("UFSD_RC_NOSPACE"), #cmd("UFSD_RC_IO") and #cmd("UFSD_RC_INVALID") (a NULL or
empty target or path, or 255 characters or more together; the library refuses
these before it sends a request). A path that fails (28, 36, 52, 64, 76) and a name
that exists (32) are reported before 68 and 72. The code is stored for
#cmd("ufs_last_rc"). A server of an earlier release answers
#cmd("UFSD_RC_NOTIMPL").

=== ufs_readlink <ref-lib-readlink>

#idx("ufs_readlink")
#screen(```
int ufs_readlink(UFS *ufs, const char *path, char *buf, unsigned size);
```)

From release 2.0.0. Copies the target of the symbolic link #cmd("path") into
#cmd("buf"), with its null character. The last name of the path is not
followed. #cmd("size") is the size of #cmd("buf"). If it is less than the length
of the target plus one, the call returns #cmd("UFSD_RC_NAMETOOLONG") and writes
nothing, because a cut-off target is another path. A target of the longest
possible length, 255 characters, needs 256 bytes.

*Return value:* 0, or a return code, or -1. Codes: #cmd("UFSD_RC_NOFILE"),
#cmd("UFSD_RC_NOTDIR"), #cmd("UFSD_RC_LOOP"), #cmd("UFSD_RC_NAMETOOLONG") (a
name of the path longer than 255 characters, or a buffer that is too small),
#cmd("UFSD_RC_IO") (a directory of the path that cannot be read, or a link that
is damaged on the disk) and
#cmd("UFSD_RC_INVALID"): the path is not a symbolic link (a file, a directory,
the root or a mount point), or a NULL or empty path, a NULL #cmd("buf"), a
#cmd("size") of 0, a path of 256 characters or more, or an answer that is not a
target. The code is stored for #cmd("ufs_last_rc"). A path that is not a link
gives 20, and UFSD counts 20 as an error in the counter #cmd("ERRORS") of
#cmd("STATS") (@ref-cmd-stats). A server of an earlier release answers
#cmd("UFSD_RC_NOTIMPL").

== Name and Time Functions <ref-lib-nam>

Release 2.0.0 and later. The four functions of this section work on names and
times of objects that exist, and on the totals of a file system. A server of an
earlier release answers each of them with #cmd("UFSD_RC_NOTIMPL") (24). Each
stores its code for #cmd("ufs_last_rc") (@ref-lib-lastrc). Paths are those of
@ref-lib-dir: absolute, or from the working directory of the session, with names
of at most 255 characters, and the length limits of the table there. UFSD
resolves them as @ref-lib-links says, so the codes 28, 36, 52, 64 and 76 can come
from any of them, in addition to the codes of the entry.

=== ufs_rename <ref-lib-rename>

#idx("ufs_rename")
#idx("rename")
#screen(```
int ufs_rename(UFS *ufs, const char *oldpath, const char *newpath);
```)

Gives the file or the directory at #cmd("oldpath") the name #cmd("newpath"). Both
names are on one file system. The directory of the new name has to exist.

#tab(caption: [What #cmd("ufs_rename") does with the new name])[
  #table(columns: (2.1in, 1fr),
    [The new name], [Effect],
    [Free], [The object gets the name and loses the old one.],
    [Another name of the same file], [Nothing happens, and the call returns 0.
      Both names stay.],
    [A file, and the old name is a file], [The file replaces it. The replaced file
      loses a name\; its blocks are freed with its last name, or at the last close
      if a file is open on it (@ref-lib-remove).],
    [An empty directory, and the old name is a directory], [The directory
      replaces it.],
    [A directory that is not empty, and the old name is a directory],
      [#cmd("UFSD_RC_NOTEMPTY").],
    [A directory, and the old name is a file], [#cmd("UFSD_RC_ISDIR").],
    [A file, and the old name is a directory], [#cmd("UFSD_RC_NOTDIR").],
  )
]

An empty directory that is replaced is removed, also when it is the working
directory of a session (@ref-lib-chgdir). A working directory that only gets
another name or another parent stays the working directory.

A directory that moves to another parent gets its entry #cmd("..") rewritten,
and the number of links of the new parent goes up by 1 and that of the old parent
down by 1. The order of the writes is that a link count is raised before the name
that needs it and lowered after the name it no longer needs is gone. A stop of
UFSD between two of the writes leaves a count that is too high, and never a name
that points at a free inode or a count below the number of names. A directory
moved to another parent may stay under two names after such a stop, as on classic
Unix file systems.

*Return value:* 0, or a return code, or -1. Codes:
#cmd("UFSD_RC_INVALID") for a NULL or empty path, for two paths longer than 254
characters together, for the root of the tree (the path #cmd("/")) as the old
name or as the new name of an existing object, for #cmd(".") or #cmd("..") as
the last component of either path, and for a directory that is to go below
itself\; #cmd("UFSD_RC_NOFILE") (the old name, or a directory of the new name,
does not exist), #cmd("UFSD_RC_NAMETOOLONG") (the last component of the new name
has more than 255 characters), #cmd("UFSD_RC_NOTDIR") (a directory of the new
name is a file, or see the table), #cmd("UFSD_RC_XDEV") (the two names are on
different file systems), #cmd("UFSD_RC_ROFS"), #cmd("UFSD_RC_EACCES"),
#cmd("UFSD_RC_BUSY") (a directory with a file system mounted on it is the object
or is to be replaced, also when the path is the mount point and so names the root
of the mounted file system), #cmd("UFSD_RC_NOTEMPTY"), #cmd("UFSD_RC_ISDIR"),
#cmd("UFSD_RC_NOSPACE") (the directory of the new name is full) and
#cmd("UFSD_RC_IO").

=== ufs_link <ref-lib-link>

#idx("ufs_link")
#idx("hard link")
#screen(```
int ufs_link(UFS *ufs, const char *oldpath, const char *newpath);
```)

Gives the file at #cmd("oldpath") a second name, #cmd("newpath"). Both names
lead to one file: the same inode, the same blocks, and the number of links is
one more. The file is removed when its last name is removed
(@ref-lib-remove). The two names are on one file system, and the new name must
not exist. The order of the writes is that the count is raised before the name is
added.

*Return value:* 0, or a return code, or -1. Codes, in the order of the checks:
#cmd("UFSD_RC_INVALID") (a NULL or empty path, or two paths longer than 254
characters together), #cmd("UFSD_RC_NOFILE") (the old name, or a directory of the
new name, does not exist), #cmd("UFSD_RC_NAMETOOLONG") (the last component of the
new name has more than 255 characters), #cmd("UFSD_RC_NOTDIR") (a directory of the
new name is a file), #cmd("UFSD_RC_EXIST") (the new name exists, also when it is
the old one), #cmd("UFSD_RC_XDEV"), #cmd("UFSD_RC_ROFS"), #cmd("UFSD_RC_EACCES"),
#cmd("UFSD_RC_PERM") (the old name is a directory: a directory gets no second
name), #cmd("UFSD_RC_MLINK") (the file has 65535 links already),
#cmd("UFSD_RC_NOSPACE") (the directory of the new name is full) and
#cmd("UFSD_RC_IO").

=== ufs_utime <ref-lib-utime>

#idx("ufs_utime")
#idx("times", "setting")
#screen(```
int ufs_utime(UFS *ufs, const char *path, const mtime64_t *atime,
              const mtime64_t *mtime);
```)

Sets the time of the last access and the time of the last change of a file or a
directory. The times are in milliseconds since 1 January 1970, as in the field
#cmd("mtime") of #cmd("UFSDLIST") (@ref-lib-types). A NULL pointer for a time
means the current time of UFSD for it, so
#cmd("ufs_utime(ufs, path, NULL, NULL)") touches the object. The time of the
last change is the one that #cmd("ufs_stat") and #cmd("ufs_dirread") report. The
call changes no other field of the inode. Release 2.0.0 and later: times that
the program gives are for the owner of the file and for the user 0, and
the current time (a NULL for both) is also for a caller that may write the file
(@ref-lib-perm).

*Return value:* 0, or a return code, or -1. Codes: #cmd("UFSD_RC_INVALID") (a
NULL or empty path, or a path longer than 235 characters),
#cmd("UFSD_RC_NOFILE"), #cmd("UFSD_RC_ROFS"), #cmd("UFSD_RC_EACCES"),
#cmd("UFSD_RC_PERM") (release 2.0.0 and later: times given by a caller that is
neither the owner nor the user 0) and
#cmd("UFSD_RC_IO"). The mount is checked for the right to write after the path,
so a path that does not exist gets #cmd("UFSD_RC_NOFILE") also on a read only file
system.

=== ufs_chmod <ref-lib-chmod>

#idx("ufs_chmod")
#idx("permissions", "changing")
#screen(```
int ufs_chmod(UFS *ufs, const char *path, UINT32 mode);
```)

Release 2.0.0 and later. Sets the permission bits of the file or the directory
that the path names. A symbolic link in the last component is followed, so the
call acts on what the link leads to. #cmd("mode") has twelve bits: the setuid bit
(#cmd("04000")), the setgid bit (#cmd("02000")), the sticky bit (#cmd("01000")) and
#cmd("rwx") for the owner, the group and the others (#cmd("0777")). UFSD stores
and returns all twelve. #cmd("ufs_stat") and #cmd("ufs_dirread") show the nine
#cmd("rwx") bits in #cmd("attr") and no more (@ref-lib-types). UFSD runs no
programs, so the setuid and the setgid bit have no effect but being stored.

*Who may call it:* the owner of the file and the user 0, and nobody else. A caller
that is not the user 0 and not in the group of the file does not get the setgid bit
that it asks for: the bit is dropped, and the call succeeds with the other bits.
The time of the last change of the inode is set.

*Return value:* 0, or a return code, or -1 if the request did not reach UFSD.
The result is stored for #cmd("ufs_last_rc"). Codes: #cmd("UFSD_RC_INVALID") (a NULL
or empty path, a path of 252 characters or more, or a #cmd("mode") above
#cmd("07777")), #cmd("UFSD_RC_NOFILE"), #cmd("UFSD_RC_PERM") (the caller is not the
owner), #cmd("UFSD_RC_EACCES") (a directory of the path cannot be searched, or the
#cmd("OWNER()") of the mount is another user), #cmd("UFSD_RC_ROFS") and
#cmd("UFSD_RC_IO"). A file system that is mounted read only refuses it, as it
refuses every change.

=== ufs_chown <ref-lib-chown>

#idx("ufs_chown")
#idx("UFS_NOID")
#screen(```
#define UFS_NOID 0xFFFFFFFFU
int ufs_chown(UFS *ufs, const char *path, UINT32 uid, UINT32 gid);
```)

Release 2.0.0 and later. Sets the owner and the group of the file or the directory
that the path names, a symbolic link in the last component followed. The owner and
the group are numbers. #cmd("UFS_NOID") in place of one of them leaves it as it is.

*Who may call it:* the user 0 may set any owner and any group. The owner of the
file may give it to a group that the session is in (its #cmd("gid") or one of
its other groups, @ref-lib-getuser) and may name itself as the owner. Anybody else
gets #cmd("UFSD_RC_PERM"). When the owner or the group of a regular file changes,
UFSD takes the setuid and the setgid bit off the file, also when the user 0 makes
the change.

*Return value:* as for #cmd("ufs_chmod"), with these differences: a path of 248
characters or more is #cmd("UFSD_RC_INVALID"), and so is a number above 99 999 999
(it cannot be written to an inode).

=== ufs_statfs <ref-lib-statfs>

#idx("ufs_statfs")
#idx("UFSSTATFS")
#idx("file system", "totals")
#screen(```
int ufs_statfs(UFS *ufs, const char *path, UFSSTATFS *out);
```)

Fills #cmd("out") with the totals of the file system that holds what the path
names: the root file system, or the one that is mounted there (@ref-lib-links).
A symbolic link in the last name is followed. The path must exist. The call needs no right to write and also works on a file system that
is mounted read only.

#tab(caption: [The fields of UFSSTATFS])[
  #table(columns: (1.2in, 1.1in, 1fr),
    [Field], [Type], [Contents],
    [#cmd("bsize")], [unsigned], [The block size in bytes.],
    [#cmd("blocks")], [unsigned], [The data blocks of the file system, that is
      the blocks of the data set without the boot block, the superblock and the
      inode list.],
    [#cmd("bfree")], [unsigned], [The free data blocks, as the second number
      after #cmd("FREEBLK=") in #cmd("UFSD018I") (@ref-cmd-stats). The blocks of a
      file that has lost its last name and is still open are not free. These are
      the whole free blocks, with the part that a
      write may not use (@ref-lim-format2-write), and a free fragment is not a
      block.],
    [#cmd("files")], [unsigned], [The inodes that the file system can hold. The
      inode 1 is reserved and not counted, the inode of the root directory is.],
    [#cmd("ffree")], [unsigned], [The free inodes.],
    [#cmd("namemax")], [unsigned], [The longest name of the file system: 255 (release 2.0.0
      and later\; a server of an earlier release said 59).],
    [#cmd("flags")], [unsigned], [#cmd("UFS_STFS_RDONLY") (0x01), the file system
      is mounted read only, and #cmd("UFS_STFS_OWNER") (0x02), the mount has an
      #cmd("OWNER()") (@ref-cfg-access). Other bits are 0.],
  )
]

*Return value:* 0, or a return code, or -1. Codes: #cmd("UFSD_RC_INVALID") (an
argument is NULL, the path is empty or has 256 characters or more),
#cmd("UFSD_RC_NOFILE") and #cmd("UFSD_RC_IO"). If the answer of UFSD is shorter
than the structure needs, the call returns #cmd("UFSD_RC_INVALID"), and
#cmd("out") is not changed.

== File Functions <ref-lib-file>

=== ufs_fopen <ref-lib-fopen>

#idx("ufs_fopen")
#screen(```
UFSFILE *ufs_fopen(UFS *ufs, const char *path, const char *mode);
```)

Opens a file. If the first character of #cmd("mode") is #cmd("r") or
#cmd("R"), the file is opened for reading. *Every other mode opens for writing*,
creates the file if it is missing and empties it if it exists. There is no
append mode, no mode for both directions, and the other characters of
#cmd("mode") are not read: #cmd("\"a\""), #cmd("\"w+\"") and #cmd("\"wb\"") are
the same. A file that is created has the mode that #cmd("ufs_set_create_perm") gave the
handle, and #cmd("rw-r--r--") if the program never called it (before release 2.0.0
the value was not sent to UFSD, and the mode was always #cmd("rw-r--r--")). The
file belongs to the uid of the session (@ref-lib-perm).

*Return value:* the handle, or NULL with the code in #cmd("ufs_last_rc"):
#cmd("UFSD_RC_ISDIR"), #cmd("UFSD_RC_NOFILE") (also if a directory of the path
is missing\; a name longer than 59 characters gave this code before release 2.0.0,
and a name longer than 255 characters gives 64 from release 2.0.0, @ref-lib-links), #cmd("UFSD_RC_ROFS"),
#cmd("UFSD_RC_EACCES") (also for a missing permission bit, @ref-lib-perm), #cmd("UFSD_RC_NOINODES"), #cmd("UFSD_RC_NOSPACE") (no free block\; UFSD releases
before 2.0.0 also when the directory held 1024 entries already), #cmd("UFSD_RC_NOREQ") (the session
has 64 files open, open directories included, or all sessions together have
256), #cmd("UFSD_RC_INVALID"), and #cmd("UFSD_RC_IO") if the file system cannot
be read or the program has no memory for the handle. A path of 256 characters or more,
or a NULL argument, returns NULL and leaves #cmd("ufs_last_rc") as it was (a path
of 252 characters or more before release 2.0.0).

#idx("memory for the handle")
*No memory for the handle.* #cmd("ufs_fopen") takes the
storage for the handle before it sends the request. Without it, the call returns
NULL with #cmd("UFSD_RC_IO") and sends nothing: an existing file is unchanged,
and no file is created. The code is #cmd("UFSD_RC_IO") also where UFSD would
have refused the open: a missing file in mode #cmd("r") then gives
#cmd("UFSD_RC_IO"), not #cmd("UFSD_RC_NOFILE"). This is part of #cmd("libufs"):
a program has it once it is linked with the #cmd("libufs") of release 2.0.0. A
program that is linked with that of 2.0.0-rc1 has to be linked again.

#idx("open for writing", "failed")
#idx("unused blocks")
*A failed open for writing.* When an open for writing of an
existing file fails, the file is either as it was or empty. No other file can
get a block that it names.

It is as it was in these cases, and a missing file is not created:

- A code that UFSD finds before it touches the file, such as
  #cmd("UFSD_RC_ISDIR"), #cmd("UFSD_RC_ROFS") and #cmd("UFSD_RC_EACCES").
- #cmd("UFSD_RC_NOREQ"), for example with 64 files open in the session, or 256
  in all sessions.
- No memory for the handle (#cmd("UFSD_RC_IO"), see above).
- A request that is not valid (#cmd("UFSD_RC_INVALID")).

It can be empty after these:

- #cmd("UFSD_RC_IO"): a block could not be read or written, or UFSD ran short of
  storage.
- #cmd("UFSD_RC_CORRUPT"): UFSD ended while the call waited for its answer, or
  UFSD found the disk damaged while it freed the old blocks.

Check a damaged disk with #cmd("UFSFSCK") (@ref-fsck).

After a failed read or write, a shortage of storage, or a damaged block
pointer in the middle of the request, blocks can stay allocated that belong to no
file. They stay unused until
#cmd("UFSFSCK") with #cmd("REPAIR") frees them, on a disk that UFSD does not
have mounted (@ref-fsck-repair). Releases 1.5.3 and earlier, and the release
candidate 2.0.0-rc1, could leave the blocks free while the file still named
them, and files written later overwrote it. They also emptied an existing file,
or created a missing one, when the open then failed because too many files were
open or because the program had no memory for the handle.

=== ufs_fclose <ref-lib-fclose>

#idx("ufs_fclose")
#screen(```
void ufs_fclose(UFSFILE **file);
```)

Sends the text that #cmd("ufs_fputs") and #cmd("ufs_fputc") have collected,
closes the file, frees the handle and sets the pointer to NULL. A failure of
the send or of the close is *not reported*. To learn about it, call
#cmd("ufs_fsync") and #cmd("ufs_ferror") before. A NULL pointer, a pointer to
NULL, or a handle without the eye catcher of a file handle is ignored without a
message, and the pointer keeps its value. If the file has lost its last name
(@ref-lib-remove), the close of its last handle frees its blocks. When that
fails (an input/output error, for instance), UFSD still closes the file, the
call still frees the handle, and nothing is reported\; what is not freed yet,
the inode or its blocks, stays taken until #cmd("UFSFSCK") frees it
(@ref-stc-unlinked).

=== ufs_fsync <ref-lib-fsync>

#idx("ufs_fsync")
#screen(```
void ufs_fsync(UFSFILE *file);
```)

Sends the collected text of #cmd("ufs_fputs") and #cmd("ufs_fputc"). It does
not ask UFSD to write blocks to the disk, and it returns nothing: a failure
shows in #cmd("ufs_ferror").

=== ufs_fread <ref-lib-fread>

#idx("ufs_fread")
#screen(```
UINT32 ufs_fread(void *ptr, UINT32 size, UINT32 nitems, UFSFILE *fp);
```)

Reads up to #cmd("size × nitems") bytes. The library asks UFSD in pieces of up
to 4096 bytes. If the common storage has no free buffer for such a piece, UFSD
answers with at most 252 bytes inline and the library asks for the rest in the
next piece. The library of release 1.5.0 took that short answer for the end of
the file: it returned a short count and set the end-of-file flag although the
file went on. Releases 1.5.1 and 1.5.2 do not. This was checked against the source of
the library, not run.

*Return value:* the number of whole items, which is smaller than #cmd("nitems")
at the end of the file and on an error, and 0 for a NULL argument, a size of 0,
or a handle with the end-of-file or error flag set. An incomplete last item is
consumed from the file but not counted: a file of 10 bytes, read with a size of 4
and 3 items asked for, gives 2 items, and the last 2 bytes are gone. At the end of the file the
flag #cmd("ufs_feof") is set; on an error the code is stored for
#cmd("ufs_ferror"): #cmd("UFSD_RC_BADFD"), #cmd("UFSD_RC_INVALID") (also if
the file was opened for writing) and #cmd("UFSD_RC_IO"). Reading a file that was
opened for writing sets the error flag, and it stays set until
#cmd("ufs_clearerr") (@ref-lib-feof).

*Do not mix with #cmd("ufs_fgets") or #cmd("ufs_fgetc") on one handle:* they
read ahead 4096 bytes into the handle, which #cmd("ufs_fread") does not look at.

From release 2.0.0 a hole in the file (@ref-lim-hole) reads as zeros up to the
size of the file. UFSD releases before 2.0.0 ended the read at the first block that
the file does not hold.

=== ufs_fwrite <ref-lib-fwrite>

#idx("ufs_fwrite")
#screen(```
UINT32 ufs_fwrite(void *ptr, UINT32 size, UINT32 nitems, UFSFILE *fp);
```)

Writes #cmd("size × nitems") bytes, in pieces of up to 4096 bytes (of 248 bytes
inline, if the common storage has no free buffer). It sends at once and does
*not* first send the text that #cmd("ufs_fputs") and #cmd("ufs_fputc") have
collected, so mixing the two on one handle changes the order of the text in the
file.

*Return value:* the number of whole items written. A short count means an
error, stored for #cmd("ufs_ferror"): #cmd("UFSD_RC_NOSPACE") (the disk is full,
or the file is at its largest size, @ref-lim-file; a piece of up to 4096 bytes
that would pass 4 GB − 1 is refused whole), #cmd("UFSD_RC_BADFD"),
#cmd("UFSD_RC_INVALID") (also if the file was opened for reading),
#cmd("UFSD_RC_IO"), #cmd("UFSD_RC_ROFS") and #cmd("UFSD_RC_EACCES"). The last two
come from the check of the right to write, which UFSD makes at every call, so
they also stop a write in the middle of a file that was opened with success
(@ref-lib-setuser). 0 for a NULL argument, a size of 0, or a handle with the
error flag set.

A long write takes several requests to UFSD. What earlier requests of the call
have written stays counted. When the data of a request cannot be written, or the
disk is full, the bytes of that request that were written count too.

If UFSD then cannot write the inode, or cannot complete the request on the disk
(bitmaps, superblock, buffered blocks), the code is #cmd("UFSD_RC_IO"), also if
the disk was full. No byte of that request counts, although its data may be on
the disk in whole or in part, and the file position stays where the request
began. UFSD releases before 1.5.4 reported such a write as successful.

When a file has to grow and a read or a write fails, or storage runs short,
blocks can stay allocated that belong to no file. #cmd("UFSFSCK") with
#cmd("REPAIR") frees them, on a disk that UFSD does not have mounted
(@ref-fsck-repair).

=== ufs_fgets <ref-lib-fgets>

#idx("ufs_fgets")
#screen(```
char *ufs_fgets(char *str, int num, UFSFILE *fp);
```)

Reads a line of at most #cmd("num - 1") characters, including the line end
character, and ends it with a null character. It reads from the buffer of 4096
bytes that it fills from UFSD.

*Return value:* #cmd("str"), or NULL if nothing could be read: at the end of the
file, on an error, or for #cmd("num") of 0 or less. A last line without a
line end is returned.

From release 2.0.0, #cmd("ufs_ftruncate") (@ref-lib-ftruncate) drops the bytes
that this function has read ahead and not yet returned.

=== ufs_fgetc <ref-lib-fgetc>

#idx("ufs_fgetc")
#screen(```
INT32 ufs_fgetc(UFSFILE *file);
```)

Returns the next byte as a value from 0 to 255, or #cmd("UFS_EOF") at the end of
the file or on an error.

From release 2.0.0, #cmd("ufs_ftruncate") (@ref-lib-ftruncate) drops the bytes
that this function has read ahead and not yet returned.

=== ufs_fputs and ufs_fputc <ref-lib-fputs>

#idx("ufs_fputs")
#idx("ufs_fputc")
#screen(```
INT32 ufs_fputs(const char *str, UFSFILE *file);
INT32 ufs_fputc(INT32 c, UFSFILE *file);
```)

Collect text in a buffer of the handle and send it when the buffer holds 4096
bytes, at #cmd("ufs_fsync") and at #cmd("ufs_fclose"). #cmd("ufs_fputs") writes
the string without its null character and adds no line end.

*Return value:* #cmd("ufs_fputs") returns the length of the string.
#cmd("ufs_fputc") returns the byte. Both return #cmd("UFS_EOF") for a NULL
argument, a handle with the error flag set, or if sending a full buffer failed.
A handle that was opened for reading fails at the first send; the text is lost.
*A partial write is reported as success.* If UFSD stores only a part of the
buffer, for example because the disk is full, the library empties the buffer
all the same and the rest is lost. The calls then return the length or the byte
as if all had been written. #cmd("ufs_ferror") shows the failure if UFSD
answered with a code; call it after #cmd("ufs_fsync").

=== ufs_ftruncate <ref-lib-ftruncate>

#idx("ufs_ftruncate")
#idx("file size", "ufs_ftruncate")
#idx("hole")
#screen(```
int ufs_ftruncate(UFSFILE *fp, UINT32 length);
```)

Release 2.0.0 and later. Sets the size of a file that is open for writing to
#cmd("length") bytes. The handle must have been opened with a mode that
opens for writing (@ref-lib-fopen). #cmd("ufs_fopen") still empties the file
when it opens it for writing: there is no open for writing that keeps the data.

*A shorter size* gives back every block past the new end, with the single and
double indirect blocks that become empty. The blocks are free again, and
#cmd("ufs_statfs") (@ref-lib-statfs) shows them in #cmd("bfree"). When
#cmd("length") falls inside a block, UFSD sets the rest of that block to zeros,
so that a file made longer again reads zeros and not the data that was cut away.
The last block that is
kept can be a run of fragments: UFSD gives back the fragments past the new end
and keeps the ones before it.

*A longer size:* UFSD allocates the block that holds the new last byte (the
fragments up to that byte), and the range before it is a hole (@ref-lim-hole):
it takes no block and reads as zeros. A later write into the hole takes a block
for each block that it touches. #cmd("bfree") goes down by what the block of the
new last byte takes, and the call can fail with #cmd("UFSD_RC_NOSPACE") when
there is no room.

When a longer size fails, read the size with #cmd("ufs_stat"): it can be the old
one, the end of the block that was the last one, or, with the code 52, also the
new one. After a failed read or write, or a shortage of storage, blocks can also
stay allocated that belong to no file. #cmd("UFSFSCK") with #cmd("REPAIR") frees them, on a
disk that UFSD does not have mounted (@ref-fsck-repair).

*The same size* does nothing. When the size changes, UFSD sets the three times
of the file to the current time.

*The position of the handle does not move.* UFSD holds the position, and
#cmd("libufs") has no function that sets it (@ref-lib-fseek). When the new end
lies before the position, the next #cmd("ufs_fwrite") starts at the position, and
the range between the new end and the position is a hole\; a read at the
position gets no data and the end of the file.

*What the library does first.* It sends the text that #cmd("ufs_fputs") and
#cmd("ufs_fputc") have collected, so that the size is set on what the program
has written. After the request has reached UFSD, whatever the answer is, the library drops
the bytes read ahead by #cmd("ufs_fgets") and #cmd("ufs_fgetc") and not yet returned
(the next read continues at the position that UFSD holds), and clears the
end-of-file flag of the handle, because the file may be longer now.

*Return value:* 0, or one of the codes below, or -1 if the request did not reach
UFSD. The code is returned and is *not* stored for #cmd("ufs_last_rc"). A refusal
by UFSD does not set the error flag of the handle, which stays usable.

#tab(caption: [The return codes of ufs_ftruncate])[
  #table(columns: (1.4in, 1fr),
    [Code], [Cause],
    [#cmd("UFSD_RC_BADFD") (56)], [A NULL pointer, a handle that is not a file
      handle, or a descriptor that UFSD does not know as open.],
    [#cmd("UFSD_RC_ISDIR") (40)], [The handle is a directory.],
    [#cmd("UFSD_RC_INVALID") (20)], [The file was opened for reading.],
    [#cmd("UFSD_RC_ROFS") (68), #cmd("UFSD_RC_EACCES") (72)], [The check of the
      right to write, which UFSD makes at every call, as for #cmd("ufs_fwrite")
      (@ref-lib-setuser).],
    [#cmd("UFSD_RC_NOSPACE") (44)], [#cmd("length") needs more blocks than the
      largest file of this file system has (@ref-lim-file). The size does not
      change. At the block size 4096 and above no #cmd("length") is refused
      for this reason, because the 32-bit size ends before the block map does.
      A longer size takes the block of the new last byte and gives this code
      when none is free above the reserve (@ref-lim-format2-write).],
    [#cmd("UFSD_RC_IO") (52)], [An input/output error, or the file system of the
      file has been unmounted (@ref-lib-unmount).],
  )
]

If the error flag of the handle is set from an earlier call (#cmd("ufs_ferror"),
@ref-lib-feof), the function returns that code and sends nothing\; call
#cmd("ufs_clearerr") first. If sending the collected text fails, the function
returns the code of that failure and does not send the request.

*When a shorter size fails:* before it changes anything, UFSD reads the inode,
every indirect block that names something which goes and, when the new end falls
inside a block, that block. When one of them cannot be read, or there is no
storage for the copies of the indirect blocks, the file stays as it was, with the
code 52. UFSD then writes the indirect blocks that stay and the new size to the
disk, and only then gives the old blocks back. After a later failure the call
returns 52 too, and the file has its old size or the new one\; read it with
#cmd("ufs_stat"). With the old size, what lay behind the new end can read as
zeros. When the disk is damaged and an old block cannot be given back, for
example because it is free already, the call returns 8 and the file has the new
size (@ref-lim-badptr).

A failed call, or a server that ends in the middle of one, can leave blocks
allocated that belong to no file. #cmd("UFSFSCK") with #cmd("REPAIR") frees
them, on a disk that UFSD does not have mounted (@ref-fsck-repair). No file can
get a block that another file still names. The release candidate 2.0.0-rc1 gave
blocks back before it had written the new size. When a call failed there, or the
server ended in the middle of it, the file could be left naming free blocks, and
a file that was written later could get them.

=== ufs_flock <ref-lib-flock>

#idx("ufs_flock")
#idx("locks", "file")
#screen(```
#define UFS_LOCK_SH 1U
#define UFS_LOCK_EX 2U
#define UFS_LOCK_NB 4U
#define UFS_LOCK_UN 8U
int ufs_flock(UFSFILE *fp, unsigned op);
```)

Release 2.0.0 and later. Locks the whole of an open file, or releases the lock.
The lock is *advisory*: only a program that calls #cmd("ufs_flock") is held back by
it, and a program that does not is not stopped, and may read and write the file.
There are no locks on a part of a file. #cmd("op") is one of:

#tab(caption: [The operations of ufs_flock])[
  #table(columns: (1.9in, 1fr),
    [#cmd("op")], [Effect],
    [#cmd("UFS_LOCK_SH")], [A shared lock. Any number of handles may hold it
      together.],
    [#cmd("UFS_LOCK_EX")], [An exclusive lock. One handle holds it, and no shared
      lock is held beside it.],
    [#cmd("UFS_LOCK_UN")], [Releases the lock.],
    [#cmd("UFS_LOCK_NB") added to #cmd("SH") or #cmd("EX")], [Does not wait: if
      another handle holds a lock that conflicts, the call returns at once with
      #cmd("UFSD_RC_WOULDBLOCK").],
  )
]

*The lock belongs to the handle*, not to the program. Two handles of one file
conflict, also in one program and in one session. A lock ends with
#cmd("UFS_LOCK_UN"), with #cmd("ufs_fclose") of the handle, with #cmd("ufsfree"),
when the file system of the file is unmounted (@ref-lib-unmount), and
when the address space of the program ends (the end of the job, a cancel, an
abend): a program that abends leaves nothing locked. A handle that holds a lock and
asks again converts it: without #cmd("UFS_LOCK_NB") the old lock is given up while
the call waits, and with it a refusal leaves the old lock as it was.

*A call that must wait* parks the caller, not the server: UFSD goes on serving
other clients. The call returns when the lock is granted. The waiting calls are
served oldest first among those that can be granted: a call for a shared lock may
be granted while an older call for an exclusive lock still waits, if only shared
locks are held. At most 16 calls wait at the same time, for all clients together, and
at most 4 for one session. The fifth call of a session gets #cmd("UFSD_RC_NOREQ"),
also when fewer than 16 calls wait. The text that the program has collected for the handle
with #cmd("ufs_fputs") or #cmd("ufs_fputc") goes to UFSD before the call, so that
the next holder sees it. What #cmd("ufs_fgetc") has read ahead is not read again
after the lock. A call that waits when UFSD stops returns
#cmd("UFSD_RC_CORRUPT").

UFSD finds out that the job of a client has ended when a lock conflicts, and every 5
seconds while a call waits. It then releases the session as #cmd("SESSIONS PRUNE")
does (@ref-cmd-sessions), with #cmd("UFSD052I"), and with it the locks. The lock
table is one allocation of 216 bytes at the start (#cmd("UFSD180E") if it
fails).

*Return value:* 0, or a return code. #cmd("UFSD_RC_WOULDBLOCK") (96): #cmd("UFS_LOCK_NB")
was given and another handle holds a conflicting lock. #cmd("UFSD_RC_NOREQ") (4):
16 calls wait already, or 4 of this session. #cmd("UFSD_RC_BUSY") (92): another call of this handle waits.
#cmd("UFSD_RC_BADFD") (56): the handle is not an open file, or it was closed while
the call waited. #cmd("UFSD_RC_IO") (52): the file system of the file has been
unmounted, before the call or while it waited (@ref-lib-unmount).
#cmd("UFSD_RC_INVALID") (20): #cmd("op") is not one of the values
above. -1 means that the request did not reach UFSD. The code of the handle's error flag is returned if the handle has failed
before.

=== ufs_feof, ufs_ferror and ufs_clearerr <ref-lib-feof>

#idx("ufs_feof")
#idx("ufs_ferror")
#idx("ufs_clearerr")
#screen(```
INT32 ufs_feof(UFSFILE *file);
INT32 ufs_ferror(UFSFILE *file);
void  ufs_clearerr(UFSFILE *file);
```)

#cmd("ufs_feof") returns 1 if the end of the file has been reached by the
request to UFSD, and 0 otherwise. This happens when the last block is read ahead,
not when the program has consumed the last byte; lines may still be in the
buffer. Use the return value of #cmd("ufs_fgets") or #cmd("ufs_fgetc") as the
test of the end. #cmd("ufs_ferror") returns the code of the last error of the
handle (never 0 then), or 0. Both return 1 for a NULL handle.
#cmd("ufs_clearerr") resets both flags. After the end of the file or an
error, #cmd("ufs_fread") returns 0 until the flags are cleared, and after an
error #cmd("ufs_fwrite") does so. A handle that is used in the other
direction (a read on a file opened for writing, or a write on a file opened for
reading) gets the error #cmd("UFSD_RC_INVALID") from UFSD. The error flag
stays set until the program calls #cmd("ufs_clearerr").

=== ufs_fseek and ufs_sync <ref-lib-fseek>

#idx("ufs_fseek")
#idx("ufs_sync")
#screen(```
INT32 ufs_fseek(UFSFILE *fp, INT32 offset, INT32 whence);
void  ufs_sync(UFS *ufs);
```)

#cmd("ufs_fseek") always returns -1 and does nothing. There is no function that
returns the position. #cmd("ufs_sync") does nothing.

=== After an UNMOUNT <ref-lib-unmount>

#idx("UNMOUNT", "open handles")
#idx("directory", "current, unmounted")
Release 2.0.0 and later. The operator can unmount a file system while programs
use it, and UFSD does not refuse the command (@ref-cmd-umount). Handles, locks
and working directories on the file systems that stay mounted are not affected.
For a handle on the unmounted file system the table applies.

#tab(caption: [A handle on a file system that has been unmounted])[
  #table(columns: (2.1in, 1fr),
    [Function], [Result],
    [#cmd("ufs_fread"), #cmd("ufs_fgets"), #cmd("ufs_fgetc")], [No more data
      from UFSD, and #cmd("ufs_ferror") gives 52. #cmd("ufs_fgets") and
      #cmd("ufs_fgetc") first return the bytes that they have read ahead.],
    [#cmd("ufs_fwrite")], [Writes nothing, and #cmd("ufs_ferror") gives 52.],
    [#cmd("ufs_fputs"), #cmd("ufs_fputc"), #cmd("ufs_fsync")], [Text that the
      program has collected and not yet sent is lost. #cmd("ufs_fputs") and
      #cmd("ufs_fputc") can succeed until the text is sent\; then
      #cmd("ufs_ferror") gives 52. #cmd("ufs_fclose") does not report it.],
    [#cmd("ufs_ftruncate")], [Returns 52.],
    [#cmd("ufs_flock")], [Returns 52, also for #cmd("UFS_LOCK_UN")\: UFSD has
      given up the locks of the file system. A call that was waiting returns 52.],
    [#cmd("ufs_dirread")], [Not affected. The list was read by
      #cmd("ufs_diropen") and is in the memory of the program.],
    [#cmd("ufs_diropenat"), #cmd("ufs_removeat"), #cmd("ufs_rmdirat")], [On the
      handle of the directory they get 52 (release 2.1.0).],
    [#cmd("ufs_fclose"), #cmd("ufs_dirclose")], [Work, and release the handle.],
  )
]

A file whose last name had been removed while it was open is freed by the
unmount, as by its last close.

A later #cmd("MOUNT"), also of the same data set, does not bring a handle back.
Close it and open the file again. Until it is closed, the handle counts as an
open file of the session.

A session whose working directory was on the unmounted file system has none, as
after the removal of that directory (@ref-lib-chgdir): a relative path ends with
#cmd("UFSD_RC_NOFILE") (28), also #cmd(".") and #cmd(".."), until a
#cmd("ufs_chgdir") with an absolute path to a directory that exists. Absolute
paths work. #cmd("ufs_get_cwd") keeps its text.

== Handle Fields and Stubs <ref-lib-fields>

These functions read and write fields of the handle in the memory of the
program. They send nothing to UFSD.

#tab(caption: [The handle functions])[
  #table(columns: (2.3in, 1fr),
    [Function], [Effect],
    [#cmd("UFSCWD *ufs_get_cwd(UFS *)")], [Returns the #cmd("UFSCWD") of the
      handle: the text that the last successful #cmd("ufs_chgdir") was given,
      or #cmd("/"). NULL for a NULL handle.],
    [#cmd("UFSCWD *ufs_set_cwd(UFS *, UFSCWD *)")], [Copies the text into the
      handle only. UFSD does not change its directory; use #cmd("ufs_chgdir").],
    [#cmd("UINT32 ufs_get_create_perm(UFS *)"), #cmd("UINT32 ufs_set_create_perm(UFS *, UINT32)")],
      [Read and set a value of the handle (0755 at the start; the setter returns
      the old value). Release 2.0.0 and later: from the first call of the setter
      the value, twelve bits, is sent with every create, and it is the mode of every
      file and directory that the handle makes afterwards. Before the first call a
      file is created #cmd("rw-r--r--") and a directory #cmd("rwxr-xr-x"). The
      value is the mode asked for, not a mask. A call of the setter with 0755
      after an earlier call is read as the restore of the value that the handle
      started with: the handle goes back to the defaults, and nothing is sent again
      (so a program that sets 0755 twice gets the defaults, not 0755). A path of 252 to 255 characters for
      #cmd("ufs_fopen") creates the file with the default mode. In releases before
      2.0.0 UFSD never received the value.],
    [#cmd("void *ufs_get_acee(UFS *)"), #cmd("void *ufs_set_acee(UFS *, void *)")],
      [Read and set a pointer in the handle that nothing uses.],
    [#cmd("UFSSYS *ufs_get_sys"), #cmd("ufs_set_sys"), #cmd("ufs_sys_new"),
      #cmd("ufs_sys_term")], [A system handle for programs that were written
      for ufs370. It holds nothing.],
    [#cmd("int ufs_signon(UFS *, const char *, const char *, const char *)"),
      #cmd("void ufs_signoff(UFS *)")], [Do nothing. #cmd("ufs_signon") always
      returns 0 and does not check the password. Use #cmd("ufs_setuser").],
  )
]

== Function Codes <ref-lib-codes>

#idx("function codes")
#idx("libufs", "function codes")
Each request that #cmd("libufs") sends to UFSD carries a function code. The
trace (#cmd("TRACE DUMP"), @ref-cmd-trace) shows it in the field #cmd("RC=") of
the event 0001, and #cmd("UFSD151E") names a code that UFSD does not know. The
table gives the code of each request and the functions that send it.

#tab(caption: [The function codes of the requests])[
  #table(columns: (0.8in, 1.1in, 1fr),
    [Code], [Request], [Sent by],
    [0010], [SESS_OPEN], [#cmd("ufsnew")],
    [0011], [SESS_CLOSE], [#cmd("ufsfree")],
    [0012], [SETUSER], [#cmd("ufs_setuser"), and #cmd("ufs_setids") (from release 2.0.0)],
    [0013], [GETUSER], [#cmd("ufs_getuser") (from release 2.0.0)],
    [0020], [FOPEN], [#cmd("ufs_fopen")],
    [0021], [FCLOSE], [#cmd("ufs_fclose")],
    [0022], [FREAD], [#cmd("ufs_fread"), and #cmd("ufs_fgets") and
      #cmd("ufs_fgetc") when they refill their buffer],
    [0023], [FWRITE], [#cmd("ufs_fwrite"), and #cmd("ufs_fputs"),
      #cmd("ufs_fputc"), #cmd("ufs_fsync") and #cmd("ufs_fclose") when they send
      the collected text],
    [0025], [FTRUNCATE], [#cmd("ufs_ftruncate") (from release 2.0.0)],
    [0026], [FLOCK], [#cmd("ufs_flock") (from release 2.0.0)],
    [0030], [MKDIR], [#cmd("ufs_mkdir")],
    [0031], [CHGDIR], [#cmd("ufs_chgdir")],
    [0032], [RMDIR], [#cmd("ufs_rmdir")],
    [0033], [REMOVE], [#cmd("ufs_remove")],
    [0034], [RENAME], [#cmd("ufs_rename") (from release 2.0.0)],
    [0035], [LINK], [#cmd("ufs_link") (from release 2.0.0)],
    [0036], [SYMLINK], [#cmd("ufs_symlink") (from release 2.0.0)],
    [0037], [REMOVEAT], [#cmd("ufs_removeat") (from release 2.1.0)],
    [0038], [RMDIRAT], [#cmd("ufs_rmdirat") (from release 2.1.0)],
    [0040], [DIROPEN], [#cmd("ufs_diropen")],
    [0041], [DIRREAD], [#cmd("ufs_diropen"), #cmd("ufs_ldiropen") and
      #cmd("ufs_diropenat"), once for each entry. #cmd("ufs_dirread")
      sends nothing: the entries are in the memory of the program.],
    [0042], [DIRCLOSE], [#cmd("ufs_dirclose")],
    [0043], [DIRNAME], [The same three, once more for each entry whose name has
      more than 59 characters (release 2.0.0 and later).],
    [0044], [LDIROPEN], [#cmd("ufs_ldiropen") (from release 2.1.0)],
    [0045], [DIROPENAT], [#cmd("ufs_diropenat") (from release 2.1.0)],
    [0060], [STAT], [#cmd("ufs_stat")],
    [0061], [READLINK], [#cmd("ufs_readlink") (from release 2.0.0)],
    [0062], [LSTAT], [#cmd("ufs_lstat") (from release 2.0.0)],
    [0063], [UTIME], [#cmd("ufs_utime") (from release 2.0.0)],
    [0064], [STATFS], [#cmd("ufs_statfs") (from release 2.0.0)],
    [0065], [CHMOD], [#cmd("ufs_chmod") (from release 2.0.0)],
    [0066], [CHOWN], [#cmd("ufs_chown") (from release 2.0.0)],
  )
]

Release 2.0.0 and later: FREAD on the handle of a directory, which only a
program that builds its own requests can send, ends with
#cmd("UFSD_RC_ISDIR") (40).

The codes 0001 (a round trip without work), 0024 (seek), and 0050 (the working
directory) are known to the header, but no function of #cmd("libufs") sends
them. UFSD answers a
code that it has no handler for, in the range 0001 to 00FF, with
#cmd("UFSD_RC_NOTIMPL"), and a code outside that range with
#cmd("UFSD_RC_BADFUNC") and #cmd("UFSD151E"). So a server before release 2.1.0
answers the requests 0037, 0038, 0044 and 0045 with #cmd("UFSD_RC_NOTIMPL").

== Limits of the Library <ref-lib-limits>

The limits of UFSD are in @ref-lim-limits. These come from the library or
from the way the program uses it:

#tab(caption: [Limits that come from libufs])[
  #table(columns: (2.4in, 1fr),
    [Item], [Notes],
    [Memory for each open file], [About 8 KB of the heap of the program, for
      the two buffers of 4096 bytes. If the region is too small, #cmd("ufs_fopen")
      returns NULL with #cmd("UFSD_RC_IO"), before the 64 files of the session
      are reached (37 in a batch step with the default region of the test
      system).],
    [Memory for each directory entry], [Release 2.0.0 and later: 48 bytes of the
      heap and the name with its null character, while the directory is open. About
      112 bytes before release 2.0.0.],
    [Name in a directory entry], [255 characters (release 2.0.0 and later\; 59
      before).],
    [Path], [255 characters; 254 for the two paths of
      #cmd("ufs_rename") and #cmd("ufs_link") together; 235 for
      #cmd("ufs_utime"). The table in @ref-lib-dir says what a longer path
      does.],
    [Files of a session], [64, the open directories of #cmd("ufs_diropen"),
      #cmd("ufs_ldiropen") and #cmd("ufs_diropenat") included. All sessions together have 256 (@ref-lim-limits).],
    [Entries in a directory], [No fixed number; 1024 at the block size of 4096
      in UFSD releases before 2.0.0 (@ref-lim-limits).],
    [Bytes for each request], [4096 (the 4K path). Writing sends a piece of
      248 bytes inline if the common storage has no free buffer.],
  )
]
