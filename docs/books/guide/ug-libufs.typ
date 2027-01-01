#import "../bookmaster/bookmaster.typ": *

= Programming with libufs <ug-libufs>

#idx("libufs")
#idx("client library")
This chapter is for the programmer who wants a C or assembler program of their
own to use the file systems of UFSD (ufsd): to create a directory, write a
file, read it back and list what is there. It takes you from the library file
to a program that runs as a batch job, and it says what to do when a call
fails. Every function in full, with its parameters, its return value and its
return codes, is in the _UFSD Reference_.

The client library is called #cmd("libufs"). A program that is linked with it
does not touch a disk. It sends each request to the started task UFSD, as
described in @ug-intro-how, and UFSD does the work.

The programs in this chapter are real. They were built on a host with CC/370
(cc370), LIBC/370 (libc370) 2.25.1 and MBT (mbt) 3, with the library of the
release 1.5.0, and they ran as batch jobs on TK5 in a test system. The server
there was the one of the TK5 image, whose banner is #cmd("UFSD001I UFSD 1.4.0 READY"). So the book covers the functions that were measured, not the server of
release 1.5.2 (or of 2.0.0, except in the sections named below), and the library of release 1.5.2 (which is the library of
release 1.5.1) differs from the one measured in two places (a path of 256
characters or more, and a read answered inline in #cmd("ufs_fread")); those
two were checked against the source and not run. The
output shown is what the programs printed. Nothing else was tried: where the
text says that something was not run, it was not run. The programs of the
first program (@ug-libufs-first), of the section on symbolic links
(@ug-libufs-symlink) and of the section on names, times and totals
(@ug-libufs-names), and the program of the limits (@ug-libufs-limits), are the
exception to the version above: they were built and run again with the library
and the server of the source tree of release 2.0.0, as batch jobs on MVS/CE in a
test system whose #cmd("/tmp") is a file system of format 2, and the output shown
is that of this run. The section on disks of format 2
(@ug-libufs-f2) is another, and so is the section on writing them
(@ug-libufs-f2-write): their programs were built and run with the library and the server
of the code of release 2.0.0.
The program of the section on an open directory (@ug-libufs-dirat) was built
with the library of the source tree of release 2.1.0 and run, as a batch job on
MVS/CE in a test system, against the server of that tree and once more against
UFSD 2.0.0.
The sections on the authority (@ug-libufs-auth), on the identity (@ug-libufs-who), on the causes of a NULL from
#cmd("ufsnew") (@ug-libufs-newnull) and on compiling and linking again (@ug-libufs-relink)
are the last exception: their programs were built and run with the library and
the server of the source tree of release 2.0.0.
The row for #cmd("ufs_ftruncate") in @ug-libufs-stdio follows the source of the tree that was
1.7.0-dev then and was not run in a program of this chapter. The program #cmd("UFSPERM")
(@ug-libufs-auth) was run again on release 2.0.0 in the same test system, and the output is the one shown. #cmd("UFSPERM")
was run once more on the build that has the identity of a session (@ug-libufs-who),
on a test system with the mount #cmd("/u/mvsce01") and #cmd("OWNER(MVSCE01)") in place of
#cmd("/u/herc01") and #cmd("OWNER(HERC01)"), and gave the same return codes in the same order.

*What release 2.0.0 changed for these programs.* UFSD of 2.0.0 asks no authority of a
client, and it holds every call to the permission bits of the file (@ug-libufs-perm). A
program that calls #cmd("clib_apf_setup") is authorized, and an authorized program is
#cmd("nobody") until it names a user (@ug-libufs-who). It then cannot write in a
directory that belongs to somebody else. Run against the UFSD of 2.0.0, the first
program of the chapter, as it was written for the earlier releases, ended with
#cmd("FAILED  mkdir        rc=72"). The programs therefore do not call
#cmd("clib_apf_setup") any more and run as the user of the job. The exceptions are
#cmd("UFSWHO"), #cmd("UFSMODE"), #cmd("UFSROOT") and #cmd("UFSPERM"), which need the
authority to name other users, and #cmd("UFSF2") and #cmd("UFSF2W")
(@ug-libufs-f2), which were not changed. The programs #cmd("UFSDEMO"),
#cmd("UFSSYM"), #cmd("UFSPIT"), #cmd("UFSASMA"), #cmd("UFSASMB") and #cmd("UFSASMD") were
built and run again with the library and the server of the source tree of release
2.0.0 (the banner reads 2.0.0-DEV) in a job of #cmd("IBMUSER"), uid 1000, and their output
is shown. It differs from the earlier output in the owner column of
#cmd("UFSDEMO") and #cmd("UFSSYM"), which is 1000 where it was 0, and in the code that
#cmd("ufs_last_rc") holds after a refused #cmd("ufs_diropen") (@ug-libufs-errors).
#cmd("UFSNAMES"), #cmd("UFSLIM") and #cmd("UFSREL") ran again as well. Their lines are
the same, apart from the numbers of the disk and the mount #cmd("/u/herc01"),
which the second system did not have, so their output is the one of the first
measurements.

== What You Need <ug-libufs-need>

#idx("libufs", "prerequisites")
- *A running UFSD* with at least one file system that you may write to. The
  examples use #cmd("/tmp"), the read/write mount of the sample member
  #cmd("UFSDPRM0") (@ug-config). If you mount nothing else, UFSD is ready when
  #cmd("UFSD001I") has appeared (@ug-ops-start).
- *No authority.* A program needs none to call UFSD of release 2.0.0 and later. It
  is the user of its job, and the permission bits of the files decide what it may
  do (@ug-libufs-perm). The directories that it writes in must belong to that user,
  or be open to the group or to everybody (@ug-config-perm).
- *A build host* with CC/370 and LIBC/370, and a way to bring a load module to
  MVS. The examples use MBT, which also fetches the library (@ug-libufs-get).

== Getting the Library <ug-libufs-get>

#idx("libufs", "package")
#idx("ufsd-2.0.0-lib.tar.gz")
The library is not part of the installation package. It is the file
#cmd("ufsd-2.0.0-lib.tar.gz") of the release (@ug-intro-package). Its
checksum is in the #cmd("SHA256SUMS") of the release. It holds three files:

#tab(caption: [The contents of ufsd-2.0.0-lib.tar.gz])[
  #table(columns: (2.2in, 1fr),
    [File], [What it is],
    [#cmd("ufsd-2.0.0/include/libufs.h")], [The declarations of all functions and
      the structures that your program receives.],
    [#cmd("ufsd-2.0.0/include/ufsdrc.h")], [The return codes, as
      #cmd("UFSD_RC_*"). #cmd("libufs.h") includes it.],
    [#cmd("ufsd-2.0.0/lib/libufs.a")], [The library, an archive for the
      linkage editor of CC/370.],
  )
]

With MBT, you do not unpack the archive. A project names UFSD as a dependency,
and #cmd("mbt deps") fetches the archive of the release, checks its checksum
against #cmd("mbt.lock") and stages the headers and the library. The modules
of the project are linked with #cmd("libufs.a") without further
configuration. This is the complete project file of the examples:

#code(read("../ex/ug-libufs/mbt.toml"))

#v(0.6em)
The line #cmd("libc370 = \"2.24.1\"") names the lowest LIBC/370 that MBT
accepts for the project; the build used 2.25.1, the version on the host.
Other versions were not tried. #cmd("rent = false") and
#cmd("reus = false") make the programs plain load modules that run without
the reentrant and reusable attributes. #cmd("libufs") keeps no state of its own
outside the handles that you hold, but this chapter did not test running it
reentrant.

Then fetch the dependency. #cmd("mbt deps") needs no further configuration:

#screen(```
mbt deps
```)

#screen(raw(read("../ex/ug-libufs/deps.txt")))

You can also build without MBT: put the #cmd("include") directory on the
include path and give the linkage editor the archive. Only the MBT route was
run for this book.

Take the header and the library of the same release as the UFSD that runs. The way
#cmd("libufs") reaches UFSD changed in release 2.0.0 (@ug-libufs-relink): a
program linked with the library of an earlier release does not find a UFSD of
2.0.0, and a program linked with the library of 2.0.0 does not find an earlier
UFSD. The request
format between #cmd("libufs") and UFSD is not a documented interface. The
programs of this chapter ran with the library of the release 1.5.0 against a
server of the release 1.4.0, except those that the introduction of the chapter
names, which ran with the library and the server of release 2.0.0; no other
combination was tried.

== A First Program <ug-libufs-first>

#idx("libufs", "first program")
The program below does what most programs with files do. It opens a session,
creates a directory, writes a file, reads it back, lists the directory, asks
for the data of the file, makes one call fail on purpose to show the error,
and cleans up. The directory #cmd("/tmp/ufsdemo") does not exist before and
does not exist after.

#code(read("../ex/ug-libufs/ufsdemo.c"), numbers: true)

=== Build and Deploy <ug-libufs-build>

Build the project, then send the load modules to MVS:

#screen(raw(read("../ex/ug-libufs/build.txt")))

#screen(```
mbt deploy --target env --reallocate
```)

#screen(raw(read("../ex/ug-libufs/deploy.txt")))

The project file also lists the three assembler modules of @ug-libufs-asm,
which is why the deploy sends four modules; the build output above shows the
first program only. #cmd("env") is the name of the target in the #cmd("targets.toml") of the build
host; use your own. The library #cmd("UFSDEMO.DEV.LINKLIB") is a data set of
the test system. #cmd("--reallocate") deleted it and allocated it again;
leave it out on a system where the library holds other programs. By MBT
convention a development library is not the library of a product, and it has
no place on a production system.

=== Run the Program <ug-libufs-run>

The program is a batch step. The #cmd("STEPLIB") names the library that
#cmd("mbt deploy") filled. It need not be an APF-authorised library. Since
release 2.0.0 the program needs no authority at all (@ug-libufs-auth).

#screen(raw(read("../ex/ug-libufs/run-job.txt")))

The step ended with the condition code 0, and the output of the program, in
the #cmd("SYSPRINT") data set of the job, is:

#screen(raw(read("../ex/ug-libufs/run.txt")))

The two lines of the directory with the names #cmd(".") and #cmd("..") are
part of every listing. The size of 512 bytes of a directory is one chunk of
entries on a disk of format 2 (the chapter "Limits and Disk Format" of the
_UFSD Reference_). The owner is 1000 for the three entries, the uid of
#cmd("IBMUSER"). The program is not authorized, so its session is the user of the
job (@ug-libufs-who), and the file that it created belongs to that uid. The
owner of #cmd(".") and #cmd("..") is the owner of #cmd("/tmp").

=== What the Program Does <ug-libufs-steps>

#idx("libufs", "session")
#tab(caption: [The steps of the first program])[
  #table(columns: (1.9in, 1fr),
    [Call], [What it does and what to check],
    [#cmd("ufsnew()")], [Opens a session with UFSD and returns the handle that
      every later call takes, or NULL (@ug-libufs-errors). The session belongs to
      the job that opened it, in its address space.],
    [#cmd("ufs_mkdir")], [Creates the directory. It returns 0, or a return code.
      The program accepts #cmd("UFSD_RC_EXIST"), a directory left by an earlier
      run, and takes any other code as failure.],
    [#cmd("ufs_fopen(...\"w\")")], [Creates the file, or empties an existing one,
      and opens it for writing. It returns NULL if it fails, and
      #cmd("ufs_last_rc") tells why.],
    [#cmd("ufs_fputs"), #cmd("ufs_fsync"), #cmd("ufs_ferror")], [Writes two lines.
      The text is held in the program until #cmd("ufs_fsync") sends it. A
      write error is visible only through #cmd("ufs_ferror"), so the program
      asks before it closes.],
    [#cmd("ufs_fclose(&fp)")], [Closes the file, frees the handle and sets
      #cmd("fp") to NULL. It returns nothing.],
    [#cmd("ufs_fopen(...\"r\")"), #cmd("ufs_fgets")], [Opens for reading and reads
      line by line until #cmd("ufs_fgets") returns NULL.],
    [#cmd("ufs_diropen"), #cmd("ufs_dirread"), #cmd("ufs_dirclose")], [Lists the
      directory. #cmd("ufs_dirread") returns one entry after the other, then
      NULL.],
    [#cmd("ufs_stat")], [Returns the data of one path in the same structure as
      a directory entry, without opening it.],
    [#cmd("ufs_remove"), #cmd("ufs_rmdir")], [Remove the file and then the
      directory, which must be empty.],
    [#cmd("ufsfree(&ufs)")], [Closes the session and frees the handle.],
  )
]

The program calls #cmd("ufsfree") also when a step failed. A session that is
not closed holds one of the 64 sessions of UFSD after the program has ended.
UFSD does not notice the end at once. The operator releases the session with
#cmd("SESSIONS PRUNE") (@ug-ops-stats), or the next session that a job opens from
the same initiator releases it, or UFSD is restarted. This holds for a batch job
that ended without #cmd("ufsfree") and for one that was cancelled or abended.
Close files and sessions on every path out of the program.

== Symbolic Links <ug-libufs-symlink>

#idx("symbolic link")
#idx("ufs_symlink")
#idx("ufs_readlink")
#idx("ufs_lstat")
A symbolic link is a name that holds the text of another path, its _target_.
A path that crosses the link goes on at the target. Use a link to give a file
or a directory a second name, or a stable name to something that you move.
UFSD stores symbolic links from release 2.0.0. The calls are
#cmd("ufs_symlink") (make a link), #cmd("ufs_readlink") (read its target) and
#cmd("ufs_lstat") (describe the link itself). A server of an earlier release
does not know these requests and answers 24 (NOTIMPL) (checked in the source of
the releases 1.5.0 and later). A program that uses them needs the library of
release 2.0.0 or later and a server of release 2.0.0 or later.

The program below makes four links in a directory, lists the directory, reads
a target, follows the links, and removes them again. It is built and deployed
as the first program was (@ug-libufs-build). The library and the server were
built from the source tree of release 2.0.0, with CC/370 (cc370) 1.6.5
and LIBC/370 (libc370) 2.30.0. The banner of that server reads
#cmd("UFSD 2.0.0-DEV"). The program ran as a batch job in a test system whose
#cmd("/tmp") is a file system of format 2, with the same JCL as the first
program.

#code(read("../ex/ug-libufs/ufssym.c"), numbers: true)

The output of the program, in the #cmd("SYSPRINT") data set of the job, is:

#screen(raw(read("../ex/ug-libufs/sym.txt")))

#tab(caption: [What the output shows])[
  #table(columns: (2.2in, 1fr),
    [Lines], [What happened],
    [The first four #cmd("symlink") lines], [#cmd("ufs_symlink(ufs, target, path)")
      makes the link #cmd("path") with the content #cmd("target"). It returns 0,
      or a return code. The target is stored as it is and is not looked at: the
      third link names a file that does not exist, and the fourth names itself.
      A relative target (#cmd("data.txt")) is read from the directory that
      holds the link, not from the working directory of the session. An
      absolute target (#cmd("/tmp/symdemo")) starts at the root of the tree,
      and the mount table decides which file system it is on.],
    [#cmd("symlink short again"), rc=32], [The name exists. #cmd("ufs_symlink")
      never replaces a name, whatever it is: a file, a directory, a link or a
      link that leads nowhere. Remove it first.],
    [The five #cmd("entry") lines after #cmd(".") and #cmd("..")], [A link has the
      type character #cmd("l") in #cmd("attr[0]") and the mode
      #cmd("rwxrwxrwx"). Its size is the length of its target in characters:
      #cmd("short") has 8, the length of #cmd("data.txt"). The owner is 0,
      as in the first program (@ug-libufs-auth).],
    [#cmd("readlink short"), rc=0], [#cmd("ufs_readlink") copies the target into
      your buffer with its terminating null character. It returns 0, or a
      return code.],
    [#cmd("readlink home, 8 bytes"), rc=64], [The buffer of 8 bytes cannot hold
      #cmd("/tmp/symdemo") and its null character. #cmd("ufs_readlink") then
      returns 64 (NAMETOOLONG) and writes nothing, because a cut-off target is
      another path. Give it a buffer that has room for the longest target you
      expect and one byte more.],
    [#cmd("readlink data.txt"), rc=20], [A path that is not a link gives 20
      (INVALID).],
    [#cmd("stat") and #cmd("lstat")], [#cmd("ufs_stat") follows the link and
      describes #cmd("data.txt"): the type #cmd("-"), 21 bytes, and the name of
      the file that the link leads to. #cmd("ufs_lstat") describes the link
      itself: the type #cmd("l"), 8 bytes, the name #cmd("short").],
    [The two #cmd("open") lines], [#cmd("ufs_fopen") follows a link in the last
      component, and every link in the other components. The second path
      crosses three links in a row (#cmd("home") leads to the directory that
      holds #cmd("home")) and reaches the file.],
    [#cmd("stat dangling"), rc=28, and #cmd("lstat dangling"), rc=0],
      [A link that leads nowhere is a link all the same. #cmd("ufs_stat") on it
      gives 28 (NOFILE), #cmd("ufs_lstat") describes it.],
    [#cmd("stat loop"), rc=76], [A path may cross at most 8 links. The link
      that points to itself exhausts them, and #cmd("ufs_stat") returns 76
      (LOOP).],
    [#cmd("remove short"), rc=0], [#cmd("ufs_remove") removes the link and not
      what it leads to: #cmd("data.txt") is still there. The link gives its
      inode back, and its block if the target did not fit into the inode.],
  )
]

=== Which Calls Follow a Link <ug-libufs-follow>

#idx("symbolic link", "following")
Every call that takes a path follows the links in all components but the last.
For the last component it depends on what the call does:

#tab(caption: [A link in the last component of a path])[
  #table(columns: (2.6in, 1fr),
    [Call], [A link in the last component],
    [#cmd("ufs_stat"), #cmd("ufs_fopen"), #cmd("ufs_chgdir"),
      #cmd("ufs_diropen")], [Is followed. The call acts on what the link leads
      to. #cmd("ufs_chgdir") and #cmd("ufs_diropen") on a link to a file get 36
      (NOTDIR), #cmd("ufs_fopen") on a link to a directory gets 40 (ISDIR).],
    [#cmd("ufs_ldiropen") (release 2.1.0)], [Is not followed. The call opens a
      directory only, and a link gets 36 (NOTDIR), also with a slash after its
      name (#cmd("link/")). In #cmd("link/.") the link is not the last component:
      it is followed, and the call opens the directory that it leads to.],
    [#cmd("ufs_utime"), #cmd("ufs_statfs")], [Is followed. The call acts on
      what the link leads to.],
    [#cmd("ufs_lstat"), #cmd("ufs_readlink"), #cmd("ufs_remove")], [Is not
      followed. The call acts on the link.],
    [#cmd("ufs_rename"), #cmd("ufs_link")], [Is not followed, in either name.
      #cmd("ufs_rename") moves the link, and #cmd("ufs_link") gives the link a
      second name. A link under the new name is a name that exists:
      #cmd("ufs_rename") replaces it, or gets 36 (NOTDIR) if the old name is a
      directory, and #cmd("ufs_link") gets 32 (EXIST).],
    [#cmd("ufs_symlink"), #cmd("ufs_mkdir")], [Is not followed. A link is a name
      that exists, whatever it leads to: the call gets 32 (EXIST).
      #cmd("ufs_mkdir") on a link that leads nowhere does not create the
      directory that the link names.],
    [#cmd("ufs_rmdir")], [Is not followed. A link is not a directory: the call
      gets 36 (NOTDIR), and the directory that the link leads to stays.],
  )
]

#cmd("ufs_diropenat"), #cmd("ufs_removeat") and #cmd("ufs_rmdirat") take the
name of one entry and no path (@ug-libufs-dirat). They never follow a link.

#cmd("ufs_fopen") for writing on a link that leads nowhere creates the file
that the link names, as #cmd("open") does in Unix, if the directory of that
name exists. If it does not, the call returns NULL with 28 (NOFILE). For
reading, a link that leads nowhere gives 28.

A path is read one name at a time, and a link in it is replaced by its target
and the rest of the path. The eight links are counted over the whole path: a
link to a link counts twice. The ninth link gives 76 (LOOP). A name of more
than 255 characters in a path gives 64 (NAMETOOLONG). A path of 256 characters
or more never reaches UFSD: the library refuses it with 20 (INVALID), so such a
name comes into a path only through the target of a link. A name in the
directory part of a path that is a file and not a directory gives 36
(NOTDIR). A path that is longer than 511 characters after its links have been
replaced gives 64, too. The _UFSD Reference_ has the rules in full (the chapter
"The Client Library libufs").

A link may leave its file system. A path that crosses the mount point of
another file system goes on there, in the middle of the path as well as at its
end, and #cmd("..") in the root of a mounted file system is the directory that
holds the mount point. Links follow the same rules, so an absolute target can
lead into another mount, and a relative target can climb out of one mount and
into another.

Each link takes one inode and one block of its file system, however short its
target is. #cmd("ufs_symlink") sends the target and the path in one request of
256 bytes, so the two together have at most 254 characters, and a link has a
target of up to 253. #cmd("ufs_symlink") refuses a longer pair with 20
(INVALID) before it sends anything.

== Names, Times and Totals <ug-libufs-names>

#idx("libufs", "names and links")
#idx("ufs_rename")
#idx("ufs_link")
#idx("ufs_utime")
#idx("ufs_statfs")
Release 2.0.0 adds four calls that work on names and times of files that
exist: #cmd("ufs_rename") gives a file or a directory another name,
#cmd("ufs_link") gives a file a second name, #cmd("ufs_utime") sets the times
of a file or directory, and #cmd("ufs_statfs") reports the size and the free
space of the file system that holds a path. The program below uses all four,
shows what a directory reports as its number of links, and removes a file while
it is open.

The calls need libufs 2.0.0 or later, and a UFSD of the same release. A program
that is linked with this library and runs against an older UFSD gets the return
code 24 (NOTIMPL) from each of the four calls. To build the program, name the
release in the project file of @ug-libufs-get, and add the module:

#screen(```
[dependencies]
"mvslovers/ufsd" = "^2.0"

[module.UFSNAMES]
sources = ["src/ufsnames.c"]
rent = false
reus = false
```)

#code(read("../ex/ug-libufs/ufsnames.c"), numbers: true)

Build and deploy as in @ug-libufs-build. The job is that of the first program
with the name of the new module:

#screen(raw(read("../ex/ug-libufs/names-job.txt")))

The library and the server were built from the same source, the tree of
release 2.0.0, and the banner of that server reads #cmd("UFSD 2.0.0-DEV"). The
file system on #cmd("/tmp") is a disk of format 2 of 1280 blocks, and the file
that the program makes has four blocks of 4096 bytes, so that the free blocks
change when it is freed. The output of the step, in #cmd("SYSPRINT"), is:

#screen(raw(read("../ex/ug-libufs/names.txt")))

The lines in order:

#tab(caption: [The output of the program])[
  #table(columns: (1.7in, 1fr),
    [Lines], [What they show],
    [#cmd("statfs")], [#cmd("ufs_statfs") of the directory in #cmd("/tmp"). The
      numbers are those of the file system that holds the path, here the one
      mounted on #cmd("/tmp"): a block of 4096 bytes, the number of data blocks
      and of free data blocks, the inodes it can hold and the free ones, and the
      longest name, 255 (@ug-libufs-f2). The free blocks are 1204 and not
      1208 because the program has made its file of four blocks already. The two
      flags are 0: the file system is read/write and has no owner.],
    [#cmd("link"), #cmd("stat")], [#cmd("ufs_link") gives #cmd("a.txt") a second
      name, #cmd("b.txt"). There is still one file, now with 2 links: the
      call of #cmd("ufs_stat") shows #cmd("nlink=2").],
    [#cmd("rename"), #cmd("stat")], [#cmd("ufs_rename") gives the name
      #cmd("b.txt") the name #cmd("c.txt"). The old name is gone (28, NOFILE),
      and the number of links is still 2: #cmd("a.txt") and #cmd("c.txt").],
    [#cmd("utime"), #cmd("mtime")], [#cmd("ufs_utime") sets the time of the last
      change to the given time, in milliseconds since 1970, and the access time
      to the current time, because the program passes NULL for it. #cmd("ufs_stat")
      reports the time of the last change, and #cmd("mctime64") prints it. The
      text of the date depends on the time zone of the system.],
    [#cmd("rename ... 80"), #cmd("link ... 84")], [A name stays on one file
      system: #cmd("/tmp") and #cmd("/u/herc01") are two, so #cmd("ufs_rename")
      gives 80 (XDEV). A directory gets no second name: #cmd("ufs_link") gives
      84 (PERM).],
    [#cmd("rename over itself")], [#cmd("c.txt") and #cmd("a.txt") are two names
      of one file. A rename of one onto the other does nothing and succeeds
      with 0. Both names are still there.],
    [#cmd("stat /tmp/ufsnames")], [The number of links of a directory is 2 plus
      its subdirectories: 2 for the empty directory, 3 while it holds #cmd("sub"),
      2 again after #cmd("ufs_rmdir").],
    [#cmd("remove"), #cmd("blocks")], [The program opens #cmd("a.txt") and
      removes both names. #cmd("ufs_stat") of the name gives 28, but the file is
      not gone: the free blocks of the file system are the same as before the
      removal (1204), and the program reads both lines through its open handle.
      After #cmd("ufs_fclose") the free blocks are 1208, four more: the blocks
      of the file.],
  )
]

=== A File Outlives Its Last Name <ug-libufs-open>

#idx("open file", "removed")
#idx("ufs_remove", "open file")
A file that is open keeps its data after its last name has gone. This holds
for #cmd("ufs_remove"), for #cmd("ufs_removeat") (release 2.1.0) and for a
#cmd("ufs_rename") that replaces the file with another. The name is free at once, but UFSD keeps the
inode, with no link, and its blocks for as long as any session has a file open
on it. The blocks are freed

- at the last #cmd("ufs_fclose") of the file,
- at an unmount of its file system and at a stop of UFSD, and
- when the session ends, with #cmd("ufsfree"), or when UFSD releases the
  session of a client that is gone: the operator enters #cmd("SESSIONS PRUNE")
  for a session whose address space is gone or whose job or step has ended (see
  the note below).

If UFSD abends or is cancelled while the file is open, the inode and its blocks
stay in use until #cmd("UFSFSCK") frees them (@ug-recover-f2-unlinked). The
next mount does not free them.

A handle that is open on the file goes on reading it, and a handle that is open
for writing goes on writing to it. No name leads to the file any more, and the
free blocks of the file system do not count its blocks as free until the last
close. A program can use this for a temporary file that disappears when it
ends: open the file, remove its name, use the handle, and close the file with
#cmd("ufs_fclose") and the session with #cmd("ufsfree") at the end. Release
1.5.4 keeps a removed file until its last close, too. Releases before 1.5.4
freed the blocks at the removal, also when a file was open, and a read through
the open handle then read blocks that might belong to another file.

#note[A batch program that ends without #cmd("ufs_fclose") and #cmd("ufsfree"),
or a batch job that is cancelled or abends, leaves its session behind, and so
the file stays open. The blocks of a removed file are not freed at the moment
the job ends. They come free when UFSD releases the session: at the next
#cmd("SESSIONS PRUNE"), or when a later job opens a session from the same
initiator (@ug-ops-stats). Until then the free blocks of the file system do
not count them. Close every file and the session in every path out of a batch
program.]

#note[Only open files count, those of all sessions together. An open directory
(#cmd("ufs_diropen")) does not keep a removed directory. #cmd("ufs_rmdir"),
#cmd("ufs_rmdirat") (release 2.1.0) or a #cmd("ufs_rename") onto an empty
directory removes it at once.

#cmd("ufs_diropen") has read the whole listing when it returns, so a listing
that your program holds does not change, and #cmd("ufs_dirread") goes on
returning its entries. If the directory goes while #cmd("ufs_diropen") is still
reading, the listing ends there, without an error (the _UFSD Reference_ names
one rare exception under #cmd("ufs_diropen")). Close the handle with
#cmd("ufs_dirclose") as usual.]

=== The Number of Links <ug-libufs-nlink>

#idx("nlink")
#idx("links", "number of")
#cmd("ufs_stat") and #cmd("ufs_dirread") report the number of links in the field
#cmd("nlink") of #cmd("UFSDLIST"). For a file it is the number of names that the
file has: 1 after #cmd("ufs_fopen") creates it, one more for each
#cmd("ufs_link"). For a directory it is 2 plus the number of its
subdirectories, as on Unix: the entry in its parent and its own #cmd(".") make
2, and the #cmd("..") of each subdirectory adds 1. #cmd("ufs_mkdir"),
#cmd("ufs_rmdir") and #cmd("ufs_rename") of a directory to another parent keep
the count of the parents.

== Working in an Open Directory <ug-libufs-dirat>

#idx("directory", "calls on one entry")
#idx("ufs_ldiropen")
#idx("ufs_diropenat")
#idx("ufs_removeat")
#idx("ufs_rmdirat")
A path is looked up again at every call. If a directory of the path is renamed
between two calls of your program, and something else takes its name, the second
call acts on what has the name now. Release 2.1.0 adds calls that name an entry
by the handle of its directory and the name of the entry. They act in the
directory that you opened, also after it, or a directory above it, has been
renamed. Use them when your program works through the entries of a directory
that others may rename, such as a job that processes the files of an input
directory while another job sets the directory aside and makes a new one.

#tab(caption: [The calls of release 2.1.0])[
  #table(columns: (2.4in, 1fr),
    [Call], [What it does],
    [#cmd("ufs_ldiropen(ufs, path)")], [Opens a directory as #cmd("ufs_diropen")
      does, but does not follow a symbolic link in the last component of the
      path.],
    [#cmd("ufs_diropenat(ufs, dir, name)")], [Opens a directory that is an entry
      of #cmd("dir"). Returns a handle, or NULL.],
    [#cmd("ufs_removeat(ufs, dir, name)")], [Removes a file or a symbolic link
      that is an entry of #cmd("dir").],
    [#cmd("ufs_rmdirat(ufs, dir, name)")], [Removes an empty directory that is an
      entry of #cmd("dir").],
  )
]

#cmd("dir") is a handle that #cmd("ufs_diropen"), #cmd("ufs_ldiropen") or
#cmd("ufs_diropenat") returned for the same session. #cmd("name") is the name of
one entry, not a path. The handle is closed with #cmd("ufs_dirclose") as usual.

The calls need the library and the server of release 2.1.0 or later. Name the
release in the project file of @ug-libufs-get, and add the module:

#screen(```
[dependencies]
"mvslovers/ufsd" = "^2.1"

[module.UFSDIRAT]
sources = ["src/ufsdirat.c"]
rent = false
reus = false
```)

The program below makes a directory #cmd("inbox") and opens it. Then it renames
the directory and makes a new #cmd("inbox") in its place, as another program
could, and goes on working with the handle. It removes what it made at the end.

#code(read("../ex/ug-libufs/ufsdirat.c"), numbers: true)

Build and deploy as in @ug-libufs-build. The job is that of the first program
with the name of the new module:

#screen(raw(read("../ex/ug-libufs/dirat-job.txt")))

The step ended with the condition code 0 and this output:

#screen(raw(read("../ex/ug-libufs/dirat.txt")))

#tab(caption: [The output of the program])[
  #table(columns: (1.9in, 1fr),
    [Lines], [What they show],
    [#cmd("ldiropen to-inbox"), #cmd("diropen to-inbox")], [#cmd("to-inbox") is a
      symbolic link to #cmd("inbox"). #cmd("ufs_ldiropen") does not follow it and
      gets 36 (NOTDIR). #cmd("ufs_diropen") follows it and lists the directory.],
    [#cmd("removeat a.txt"), #cmd("lstat")], [The directory is #cmd("inbox.old")
      by now. The file #cmd("a.txt") is removed there (28, NOFILE), and the
      #cmd("a.txt") of the new #cmd("inbox") stays (0).],
    [#cmd("diropenat empty")], [A subdirectory of the open directory is opened. It
      holds #cmd(".") and #cmd("..") only.],
    [#cmd("diropenat link"), #cmd("rmdirat link")], [#cmd("link") is a symbolic
      link to the directory #cmd("empty"). Neither call follows it: 36 (NOTDIR).],
    [#cmd("removeat link"), #cmd("lstat")], [The link is removed, and the
      directory that it led to is still there.],
    [#cmd("removeat empty"), #cmd("rmdirat empty")], [#cmd("ufs_removeat") does
      not remove a directory: 40 (ISDIR). #cmd("ufs_rmdirat") does.],
    [#cmd("removeat ../inbox/a.txt")], [A name with a #cmd("/") is refused with 20
      (INVALID). So are an empty name, #cmd(".") and #cmd("..").],
    [#cmd("diropenat / tmp"), #cmd("rmdirat / tmp")], [#cmd("/tmp") is a mount
      point. #cmd("ufs_diropenat") gets 80 (XDEV) and #cmd("ufs_rmdirat") gets 20
      (INVALID). #cmd("ufs_removeat") gets 40 (ISDIR), as for any directory. To
      open the file system mounted there, use the path.],
    [#cmd("removeat, other session")], [A handle belongs to the session that
      opened it: 56 (BADFD).],
    [#cmd("removeat, closed handle")], [#cmd("ufs_dirclose") has set the pointer
      to NULL, and a NULL handle gets 20 (INVALID).],
  )
]

Keep the following in mind:

- UFSD checks the permission bits at every call, as it does for
  #cmd("ufs_diropen"), #cmd("ufs_remove") and #cmd("ufs_rmdir")
  (@ug-libufs-perm). To remove an entry, the session needs write and search on the
  open directory. That it could open the directory is not enough. A read only mount refuses the
  removal with 68 (ROFS).
- If a file system is mounted over the directory after you have opened it, the
  three calls that take the handle go on working in the directory that you
  opened. A path to it then leads to the mounted file system.
- If the open directory itself has been removed, the calls get 28 (NOFILE). If
  its file system has been unmounted, they get 52 (IO).
- The listing of a handle is read when the directory is opened. An entry that you
  remove through the handle stays in that listing.
- #cmd("ufs_diropenat") and #cmd("ufs_ldiropen") store a code for
  #cmd("ufs_last_rc") when they fail, and none when they succeed. Read it only
  after a NULL.

=== A Server Before 2.1.0

#idx("UFSD_RC_NOTIMPL")
A UFSD of release 2.0.0 does not know the four requests. It answers each with 24
(NOTIMPL) and changes nothing. The same load module, run against UFSD 2.0.0,
ended with the condition code 8:

#screen(raw(read("../ex/ug-libufs/dirat-old.txt")))

#cmd("ufs_diropen") works there as before. A program that has to run against both
releases tests for #cmd("UFSD_RC_NOTIMPL") and falls back to the calls that take
a path. A UFSD before 2.0.0 is not reached at all (@ug-libufs-relink).

== Reading a Disk of Format 2 <ug-libufs-f2>

#idx("libufs", "format 2")
#idx("format 2", "reading")
#idx("UFS_FNAME_MAX")
#idx("DIRNAME")
This section is for release 2.0.0 and later. Every file system of UFSD is of
format 2 (@ug-disks-f2). It is read with the calls that you already know:
#cmd("ufs_diropen"), #cmd("ufs_dirread"), #cmd("ufs_stat"), #cmd("ufs_fopen")
and #cmd("ufs_fread"), #cmd("ufs_readlink") and #cmd("ufs_statfs"). Four things
are new for a program that was written for a release before 2.0.0:

- *A name has up to 255 characters.* The field #cmd("name") of #cmd("UFSDLIST")
  has 256 bytes, #cmd("UFS_FNAME_MAX") + 1 with #cmd("UFS_FNAME_MAX") of 255, where
  it had 60. A #cmd("UFSDLIST") on the stack of your program is 200 bytes larger
  than before release 2.0.0, and a program that holds one in a table of its own
  grows with it. #cmd("ufs_diropen") needs no change from you for the long
  names: it asks the server for the whole name of each entry that is longer than
  59 characters, with one more request for each (the request #cmd("DIRNAME"),
  in the section "Function Codes" of the _UFSD Reference_), and keeps the names
  in one buffer, so a directory costs less memory than before (the entry
  #cmd("ufs_diropen") of the _UFSD Reference_ has the numbers).
- *A disk that is mounted read only is not written.* Every call that writes gets
  68 (ROFS). A disk that is mounted read/write is written with the calls of
  @ug-libufs-f2-write.
- *The owner and the group are numbers* in decimal, as text (@ug-disks-f2-see).
- *A path has at most 255 characters,* as before. A file with a name of 255
  characters cannot be reached by an absolute path then. The program goes to the
  directory with #cmd("ufs_chgdir") and uses the name alone.

The program #cmd("UFSF2") lists the root directory of the disk mounted on
#cmd("/f2") (@ug-disks-f2-mount), reads two files, opens the directory that holds
a file with a name of 255 characters, and tries two calls that write. The disk
of the example is mounted read only, because the image that #cmd("makefs") wrote
has cluster maps (@ug-disks-f2-mount), so both calls fail:

#code(read("../ex/ug-libufs/ufsf2.c"), numbers: true)

It is built and deployed as the first program (@ug-libufs-build): add the module
to the project file, and name the release 2.0 of UFSD as the dependency, for the
program uses #cmd("UFS_FNAME_MAX").

#screen(```
[dependencies]
"mvslovers/ufsd" = "^2.0"

[module.UFSF2]
sources = ["src/ufsf2.c"]
rent = false
reus = false
```)

Run it with the job of @ug-libufs-run, with #cmd("PGM=UFSF2"). The program of
this section was built with the library of the code of release 2.0.0 and ran
against a server built from the same code, on a test system with the disk of
the example (the data set of @ug-disks-f2-load, mounted by the member of
@ug-disks-f2-mount). The output is:

#screen(raw(read("../ex/ug-libufs/f2-run.txt")))

The lines in order:

#tab(caption: [The output of UFSF2])[
  #table(columns: (1.5in, 1fr),
    [Lines], [What they show],
    [#cmd("statfs")], [The file system of the disk: blocks of 4096 bytes, 2029 data
      blocks of which 845 are free, the longest name 255, and #cmd("rdonly=1"). The
      free blocks are the whole blocks that the superblock of the disk counts.],
    [#cmd("entry")], [The root directory of the disk. The listing has no #cmd(".")
      and #cmd("..") because the program skips them. The owner and the group are
      #cmd("1000") and #cmd("100"). The size of a directory is the size that the
      disk holds for it. The two links show #cmd("l") and the length of their
      target.],
    [#cmd("stat")], [#cmd("hello.txt") has 28 bytes. Its time is the second
      1 700 000 000 of the epoch, that is 22:13:20 on 14 November 2023 in UTC,
      shown in the local time of the system, which was five hours behind.],
    [#cmd("read")], [The bytes of #cmd("hello.txt") are 28, and the first is
      #cmd("48"), the letter H in ASCII, because the host wrote the text in ASCII
      and UFSD does not convert it. #cmd("huge.bin") of 4 400 000 bytes is read
      whole, through its double indirect block.],
    [#cmd("long")], [The directory #cmd("/f2/long") holds a file whose name has 255
      characters. #cmd("ufs_dirread") gave the whole name.],
    [#cmd("stat"), relative], [After #cmd("ufs_chgdir") to the directory,
      #cmd("ufs_stat") of the name finds the file, 23 bytes.],
    [#cmd("stat"), absolute], [The whole path has 264 characters. The library
      refuses it before it asks UFSD: 20 (INVALID).],
    [#cmd("fopen w"), #cmd("mkdir")], [Both give 68 (ROFS), the first from
      #cmd("ufs_last_rc") and the second as the return value.],
  )
]

When the name of a file has more than 59 characters, the server does not send
it with the answer of #cmd("ufs_stat"). The library then fills #cmd("name") with
the last name of the path that you passed. That is the name of the file, unless a
symbolic link was followed on the way: then it is the name of the link (the entry
#cmd("ufs_stat") of the _UFSD Reference_).

== Writing a Disk of Format 2 <ug-libufs-f2-write>

#idx("libufs", "format 2")
#idx("format 2", "writing")
This section is for release 2.0.0 and later. A disk of format 2 that is mounted
read/write (@ug-disks-f2-mount) is written with the calls of the other sections:
#cmd("ufs_mkdir"), #cmd("ufs_fopen") with the mode #cmd("w"), #cmd("ufs_fwrite")
and #cmd("ufs_fputs"), #cmd("ufs_ftruncate"), #cmd("ufs_rename"),
#cmd("ufs_symlink"), #cmd("ufs_link"), #cmd("ufs_utime"), #cmd("ufs_remove") and
#cmd("ufs_rmdir"). Three things differ from the releases before 2.0.0:

- A name can have up to 255 characters, and a file or a directory can be made
  with one.
- The owner and the group of a new object are numbers on the disk. A user ID that
  is not a number is stored as 0 (@ug-disks-f2-see). The program below ran
  under #cmd("IBMUSER"), authorized, before the release checked permissions, and its session had no user ID
  (@ug-libufs-auth). The entries show #cmd("0") and #cmd("0"). Run on the
  released UFSD, an authorized program is #cmd("nobody"), and its objects get the
  uid 65534. The directory must then allow the others to write, or the program names a
  user with #cmd("ufs_setuser").
- A write stops with 44 (NOSPACE) when the free space has reached the reserve
  of the disk, though blocks are free.

The program #cmd("UFSF2W") makes a directory and a file in it, makes a file with a
name of 100 characters, renames the first file, makes a symbolic link, lists the
directory, writes a file and makes it shorter with #cmd("ufs_ftruncate"), then
writes a file of blocks of 4096 bytes until the disk says no, and removes it. It
prints the totals of the disk with #cmd("ufs_statfs") before, at the end of the
write, and after the file is removed:

#code(read("../ex/ug-libufs/ufsf2w.c"), numbers: true)

Add it to the project file like the other programs (@ug-libufs-build), and name
release 2.0 of UFSD as the dependency. The disk of the example is the disk of
4 MB of @ug-disks-format-f2, formatted and not written before. The member of
the configuration mounts it:

#screen(```
MOUNT    DSN(IBMUSER.DOC.HOME)   PATH(/F2W)          MODE(RW)
```)

The path is in upper case because the console command #cmd("UNMOUNT") folds its
path to upper case (@ug-ops-mount). Run the program with the job of
@ug-libufs-run, with #cmd("PGM=UFSF2W"). It was built with the library of the
code of release 2.0.0 and ran against a server built from the same code, on a
test system. The output is:

#screen(raw(read("../ex/ug-libufs/f2w-run.txt")))

The lines in order:

#tab(caption: [The output of UFSF2W])[
  #table(columns: (1.5in, 1fr),
    [Lines], [What they show],
    [#cmd("statfs start")], [The disk before the first write: 952 data blocks, 951
      of them free, and 2046 inodes of which 2042 are free. The root directory,
      #cmd("/etc") and its two files (@ug-config-idfiles) use the four inodes and a
      part of the block that is not free. #cmd("rdonly=0"): the disk is mounted
      read/write.],
    [#cmd("mkdir"), #cmd("stat")], [The directory #cmd("docs") has the mode
      #cmd("drwxr-xr-x") and 512 bytes, one chunk. The file
      #cmd("hello.txt") has 30 bytes, the two lines that the program wrote. Owner
      and group are 0.],
    [#cmd("fopen w long name")], [The file with the name of 100 characters is
      made, without data.],
    [#cmd("rename"), #cmd("symlink")], [Both return 0. The link #cmd("latest") has
      the length of its target, #cmd("greeting.txt"), 12 characters.],
    [#cmd("entry")], [The directory lists the renamed file, the link and the file
      with the long name, of which the program prints the first 20 characters.],
    [#cmd("ftrunc"), #cmd("stat")], [The file of 29 bytes is made 5 bytes long.],
    [#cmd("fill")], [The program wrote 3 698 688 bytes, which are 903 blocks, and
      the next write gave 44 (NOSPACE).],
    [#cmd("statfs full")], [47 blocks of 952 were still free. The reserve of the
      disk, #cmd("fs_minfree") of 5 per cent, is 47.6 blocks: UFSD gives out no
      more once the free space has reached it. Five inodes are used by the
      objects that the program made, and the file that it is writing is the
      sixth.],
    [#cmd("remove"), #cmd("statfs removed")], [The file is removed, and its blocks
      are free again: 951, as at the start. The five inodes of the objects that
      remain are still used.],
  )
]

The calls that return a code give 0 when they succeed. A call that the
disk refuses gives the codes of the section "Return Codes of the Requests" of the
_UFSD Reference_, 32 (EXIST) for
#cmd("ufs_mkdir") of a directory that is there, for instance. The program
finds #cmd("docs") again when it runs a second time and the disk was not formatted
in between: #cmd("mkdir") then gives 32, and the rest goes on.

== Handling Errors <ug-libufs-errors>

#idx("libufs", "errors")
#idx("return codes", "libufs")
The calls report failure in three different ways, and a program has to read
each in its own way:

#tab(caption: [How the calls report a failure])[
  #table(columns: (2.2in, 1fr),
    [Calls], [A failure shows as],
    [#cmd("ufs_mkdir"), #cmd("ufs_rmdir"), #cmd("ufs_remove"),
      #cmd("ufs_chgdir"), #cmd("ufs_stat"), #cmd("ufs_lstat"),
      #cmd("ufs_symlink"), #cmd("ufs_readlink"), #cmd("ufs_setuser"), and from
      release 2.0.0 #cmd("ufs_rename"), #cmd("ufs_link"), #cmd("ufs_utime"),
      #cmd("ufs_statfs"), #cmd("ufs_setids"), #cmd("ufs_getuser"), and from
      release 2.1.0 #cmd("ufs_removeat"), #cmd("ufs_rmdirat")],
      [A return value other than 0. It is the return code of UFSD (28, 32, 68, \...),
      or -1 if the request did not reach UFSD at all. The calls for symbolic
      links (from release 2.0.0) can give 76 (LOOP) as well.],
    [#cmd("ufs_fopen")], [NULL. The return code is in #cmd("ufs_last_rc").],
    [#cmd("ufs_fread"), #cmd("ufs_fwrite"), #cmd("ufs_fputs"),
      #cmd("ufs_fgets")], [Fewer items than asked for, or NULL, or the end-of-file
      value. #cmd("ufs_ferror") on the handle gives the cause.],
    [#cmd("ufs_diropen"), and from release 2.1.0 #cmd("ufs_ldiropen"), #cmd("ufs_diropenat")], [NULL. From release 2.0.0 the return code is in #cmd("ufs_last_rc"), apart from the cases named below.],
    [#cmd("ufsnew")], [NULL, and no return code.],
  )
]

The return codes are the numbers in the table of return codes in the chapter
"Limits and Disk Format" of the _UFSD Reference_, and the
header #cmd("ufsdrc.h") names them as #cmd("UFSD_RC_*"). A program compares
with the names, never with the numbers.

#cmd("ufs_last_rc(ufs)") returns the code of the last call that sets it. The
calls of the first two rows of the table above set it on success as well as on
failure, except #cmd("ufs_setuser") and #cmd("ufs_setids") when they return -1 or
when #cmd("ufs") or #cmd("userid") is NULL (they return 20 and send nothing, and
so does #cmd("ufs_setids") for more than 16 groups, or for a count above 0 and a
NULL list), #cmd("ufs_getuser") when it returns -1 or when #cmd("ufs") or the
result is NULL (20 again), and #cmd("ufs_stat")
and #cmd("ufs_lstat") when the library refuses the call before it sends a
request (a NULL argument, an empty path, a path of 256 characters or more).
#cmd("ufs_chgdir"), #cmd("ufs_mkdir"), #cmd("ufs_rmdir"), #cmd("ufs_remove"),
#cmd("ufs_symlink") and #cmd("ufs_readlink") store 20 (INVALID) for an empty path
or a path of 256 characters or more. #cmd("ufs_rmdir") also gives 20 (INVALID) for a path whose last name is
#cmd(".") or #cmd(".."), with or without a slash at its end, and removes
nothing. Name the directory as its parent lists it. #cmd("ufs_rename"), #cmd("ufs_link"),
#cmd("ufs_utime") and #cmd("ufs_statfs") store the code in every case, also 20
(INVALID) for a NULL or empty path and for paths that do not fit one request
(@ug-libufs-limits), and -1 if the request did not reach UFSD\; only a NULL
#cmd("ufs") stores nothing. The same holds for #cmd("ufs_removeat") and
#cmd("ufs_rmdirat") (release 2.1.0). The calls on
a file handle never set it; they use #cmd("ufs_ferror"), and a call that is
refused before it is sent (for example a path that is too long for
#cmd("ufs_fopen")) leaves it as it was. Read it right after the call.
#cmd("ufs_diropen") sets it to the code that UFSD answered, from release 2.0.0 on,
and to 52 (IO) if UFSD accepted the open and then the memory for the entries or a
read failed. Releases before 2.0.0 did so only for the 52: after a refused open
the value stayed as it was. A path of 256 characters or more is refused before a
request is sent, and leaves the value as it was. #cmd("ufs_ldiropen") and
#cmd("ufs_diropenat") (release 2.1.0) set it for a failure in the same way, with
two differences: #cmd("ufs_ldiropen") stores 20 (INVALID) for a path of 256
characters or more, and #cmd("ufs_diropenat") stores the code also when the
library refuses the call before it sends a request.

#screen(raw(read("../ex/ug-libufs/pit.txt")))

Lines 2 to 4 of this output are the case: the existing directory gives 32, the missing
directory gives NULL, and the code is 28 (NOFILE), the answer of UFSD. (On a
release before 2.0.0 it was still 32, from the call before, and a program
that reported it named the wrong error.) The output is the run of the program
#cmd("ufspit.c") of the examples of this book. The other lines are explained in
@ug-libufs-stdio.

=== When UFSD Ends During a Call <ug-libufs-gone>

#idx("UFSD_RC_CORRUPT")
A call that waits for its answer when UFSD stops, is cancelled or abends fails
with #cmd("UFSD_RC_CORRUPT") (8). The program gets it as the table above shows.
The code does not say that nothing happened: UFSD may have carried out the
request, in whole or in part. A file may have been created, or data written.
Look before you repeat such a request. What an operator sees, and the cases in
which a call waits until the next start, are in @ug-recover-ends.

#idx("session", "after a restart of UFSD")
The session ended with the server, and so did its open files and directories.
Their handles are still in the program. Release them in this order:

+ Close every file and directory of the old session that is still open, with
  #cmd("ufs_fclose") and #cmd("ufs_dirclose"). Data that is still in the write
  buffer of such a file is lost.
+ Release the session with #cmd("ufsfree"). It does not free the handles of
  files and directories.
+ After UFSD has been started again, get a new session with #cmd("ufsnew").

A program with more than one session does the first two steps for all of them
before it opens the first new one.

#idx("UFSD_RC_BADSESS", "after a restart of UFSD")
The server that was started again refuses a request that still carries the old
session with #cmd("UFSD_RC_BADSESS") (16), also when the program has its new
session by then. UFSD tells the two sessions apart by their tokens, and at every
start it takes part of the token from the clock. The same token again is
therefore unlikely, but not impossible: that part has 16 bits. If
the new session does get the token of the old one, a handle of the old session
that is used or closed after #cmd("ufsnew") can reach a file of the new session,
and write its old buffer into it. So keep the order above.

=== When ufsnew Returns NULL <ug-libufs-newnull>

#cmd("ufsnew") returns no return code. #cmd("errno") shows the two common causes, if the program set
#cmd("errno = 0") before the call (the programs of this chapter do). Without
that, an old value of #cmd("errno") can stand there:

#tab(caption: [The causes of a NULL from ufsnew])[
  #table(columns: (1.1in, 1fr),
    [errno], [Cause],
    [0], [UFSD is not running (or is stopped), or all 64 sessions are in use,
      or all 32 request blocks are in use, or the program was linked with the library of an earlier release than
      2.0.0 (@ug-libufs-relink).],
    [1], [Release before 2.0.0 only: the task is not authorised. The program
      did not call #cmd("clib_apf_setup"), or the call failed. The job ended
      with the condition code 12. UFSD of release 2.0.0 does not refuse a
      caller for that reason.],
  )
]

#cmd("ufsnew") has no return code, and the library of release 2.0.0 sets
#cmd("errno") on none of these paths. A program that sets it to 0 before the
call reads 0 afterwards (the programs of this chapter do). A program without
authority, measured with the library of release 2.0.0 and a program that does
not call #cmd("clib_apf_setup"), gets its session:

#screen(raw(read("../ex/ug-libufs/noapf.txt")))

With UFSD stopped with #cmd("P UFSD"), the same library gives NULL:

#screen(raw(read("../ex/ug-libufs/down.txt")))

The causes of a NULL cannot be told apart through #cmd("errno"): a stopped UFSD
and a full session table look the same. Look at the console (@ug-ops-stats) to
decide. The #cmd("errno") of 1 for an unauthorised caller was what LIBC/370
2.19.0 and later gave a program linked with the library of a release before
2.0.0. Earlier LIBC/370 releases ended the step with a system abend S047
instead. The programs of this chapter were built with 2.25.1.

=== When the Disk Is Damaged <ug-libufs-damaged>

#idx("UFSD_RC_CORRUPT", "damaged disk")
#idx("damaged disk")
From release 2.0.0, a call that changes the file system (one that creates,
writes, truncates, renames or removes) also gets #cmd("UFSD_RC_CORRUPT") (8)
when UFSD finds that the file system on the disk is damaged: what the disk says
about its blocks and inodes does not add up. UFSD goes on running, which tells
this case from the one above. UFSD writes no message for it. (A damaged request
block gives 8 as well, and then the console has #cmd("UFSD150E").)

Part of the work of such a call can be done. A write can have stored the data
before the damaged block: #cmd("ufs_fwrite") returns the number of items that it
wrote, and #cmd("ufs_ferror") gives 8. A #cmd("ufs_rename") can leave the old
name and the new name. A #cmd("ufs_remove"), a #cmd("ufs_rmdir") or a
#cmd("ufs_rename") onto an existing name can return 8 and have removed the old
file or directory all the same. A #cmd("ufs_fopen") for writing on a file that
exists can fail and leave the file empty. The section "A Damaged Block Pointer"
of the _UFSD Reference_ says what each call leaves.

A #cmd("ufs_rmdir"), or a #cmd("ufs_rename") onto a directory, can also return
#cmd("UFSD_RC_NOTEMPTY") (60) for a directory that shows no entries: UFSD does
not remove a directory that it cannot read safely. Treat that like the 8 and
have the disk checked.

Do not repeat the call. Have the operator do this:

+ Stop UFSD, or unmount the disk that holds the file or directory of the call.
  The root cannot be unmounted, so for the root stop UFSD.
+ Run #cmd("UFSFSCK") with #cmd("CHECK") on the disk (@ug-recover-f2). A block
  pointer that leads out of the data area shows as #cmd("UFSFSC212W"), which
  #cmd("REPAIR") does not repair. Restore the data set from a copy, or copy off
  the files that you need and format the disk again. When the call removed or
  emptied the file or directory, that pointer is gone with it, and
  #cmd("REPAIR") frees the blocks that the call left marked as used.

#idx("damaged disk", "removing a file")
When a #cmd("ufs_ftruncate") to a shorter size returned 8, the file is still
there. Read its size with #cmd("ufs_stat"). The size tells what is left to do:

- *The file has the new size.* The file was cut, and the call failed while it
  gave the old blocks back, for example because one of them was free already.
  You need not remove the file or restore the disk. Stop UFSD, or unmount the
  disk, and run #cmd("UFSFSCK") with #cmd("REPAIR"), then with #cmd("CHECK").
- *The file has the old size.* The damaged pointer is still there. You can
  remove this one file in place of restoring or formatting the disk, as follows.

In both cases, check what the file holds, because a read does not check a
pointer. To remove a file that has the old size:

+ Have the disk mounted again. Copy what you still need from the file, and check
  the copy.
+ Remove the file with #cmd("ufs_remove"). If the file has more than one name
  (#cmd("ufs_link")), remove every one. The removal of the last name returns 8
  when no program has the file open, and 0 when one has. The name is gone in
  both cases.
+ Stop UFSD, or unmount the disk, and run #cmd("UFSFSCK") with
  #cmd("REPAIR"). Then run it with #cmd("CHECK").

#note[*A defect* (ufsd\#506): UFSD can mark a disk clean although a call on it
ended at a damaged block pointer. Do not take the mark as a sign that the disk
is sound: run #cmd("UFSFSCK") after such a call.]

A damaged disk does not always show as 8. A call that only reads can get 52
(IO) on such a disk. A call that changes the file system can also get another
code, or succeed.

#note[*A defect* (ufsd\#391): a call that creates a file, a directory or a
symbolic link gets 48 (NOINODES) when UFSD cannot take an inode for it, also
when the reason is a damaged disk and inodes are free.]

== Compiling and Linking Again After an Upgrade <ug-libufs-relink>

#idx("libufs", "compile again")
#idx("libufs", "relink")
#idx("recompile")
#idx("relink")
#idx("mbt clean")
The transport between #cmd("libufs") and UFSD changed in release 2.0.0.
A program of release 1.x calls UFSD through the subsystem interface of MVS and
asks for the subsystem #cmd("UFS1"). UFSD of 2.0.0 registers #cmd("UFS2") and is
reached through an SVC (@ug-intro-how). The two do not meet:

- A program linked with the library of a release before 2.0.0, run against UFSD
  of 2.0.0, finds no #cmd("UFS1"). #cmd("ufsnew") returns NULL, the program
  ends as it does when UFSD is stopped, and UFSD is not affected. The program
  of @ug-libufs-first, linked with the library of release 1.5.2 and run
  against the UFSD of the source tree of 2.0.0, ended like this, with the
  condition code 12:

#screen(raw(read("../ex/ug-libufs/oldclient.txt")))

- A program linked with the library of 2.0.0, run against an earlier UFSD, finds
  no #cmd("UFS2") and gets NULL from #cmd("ufsnew") in the same way. (A test with
  the library of 2.0.0 against a 1.x server gave exactly this: NULL, and the
  server was not affected.)

Every program, every product and every module that is linked with #cmd("libufs")
therefore has to be compiled again with the #cmd("libufs.h") of 2.0.0 and then
linked with the #cmd("libufs.a") of 2.0.0, at the same time as UFSD is
upgraded. Linking its old object modules again is not enough, because
#cmd("UFSDLIST") (@ug-libufs-names) has another layout. The field #cmd("name")
has 256 bytes where it had 60, so the structure is 200 bytes larger:

- #cmd("ufs_stat") clears and fills the whole structure. In an object module
  compiled with the header of 1.x, it returns 0 and overwrites 200 bytes of the
  storage of the program behind the structure.
- #cmd("attr"), #cmd("owner"), #cmd("group"), #cmd("nlink") and #cmd("mtime")
  follow #cmd("name") and have moved. An old object module looks for them in the
  wrong place in an entry of #cmd("ufs_dirread").

Take the header and the library from the file #cmd("ufsd-2.0.0-lib.tar.gz") of
the release (@ug-libufs-get), and compile every source of the program again,
not only those that you changed. A project that names UFSD as a dependency
changes the version of the dependency and runs these commands:

#screen(```
mbt deps --update
mbt clean
mbt build
```)

Do not leave out #cmd("mbt clean"). #cmd("mbt deps") keeps the dates of the
files of the release, and they can be older than your object modules and your
load module. #cmd("mbt build") alone then takes these for current: it compiles
and links nothing, and the module keeps the old library.

For this, the source of a program does not change: the calls of the library are
the same. A program that copies the name of an entry into storage of its own
needs room for 256 bytes there (@ug-libufs-names). All this holds for every
program that includes #cmd("libufs.h"), the products that use UFSD as a client
(HTTPD and FTPD, for example) included. Ask the notes of each product which of
its releases is built for UFSD 2.0.0.

== Authority and Permissions <ug-libufs-auth>

#idx("libufs", "authority")
#idx("clib_apf_setup")
Three questions are separate: whether UFSD talks to the program, whether it
may write to the file system, and who UFSD thinks the program is.

*Whether UFSD talks to the program.* UFSD of release 2.0.0 and later serves
every program. The routine that the client calls (@ug-intro-how) copies the
request of the client into the common storage in the storage key of the
client, so that a program that may not store at an address cannot make UFSD do
it for it. If the program passes such an address, the program ends with the
system abend S0C4 in its own task, and UFSD is not affected.

UFSD of earlier releases served only authorised callers. The call
#cmd("clib_apf_setup") of the header #cmd("<mvs/apf.h>"), with the program name
as the argument, as the first thing in #cmd("main"), made the task
authorised:

#screen(```
#include <mvs/apf.h>
...
if (clib_apf_setup(argv[0]) != 0) {
    printf("not authorized: cannot call UFSD\n");
    return 12;
}
```)

It uses the SVC 244 of RAKF, which TK4- and TK5 have. A program of release 2.0.0
can leave it out, and then it also runs on a system without RAKF. Four programs
of this chapter keep it, because they need the authority to name other users:
#cmd("UFSWHO"), #cmd("UFSMODE"), #cmd("UFSROOT") and #cmd("UFSPERM").

*Whether it may write.* A write is held to the mode and the owner of the mount
(@ug-config-access) and, from release 2.0.0, to the permission bits of the
directory and the file (@ug-libufs-perm). A program meets all of it as a return
code. This is the output of #cmd("UFSPERM") on a system of the first
measurements, with the mounts of that system, and a session that has just been
opened (the program is authorized, so the session is #cmd("nobody"), and the mount
of #cmd("/u/herc01") has an owner):

#screen(raw(read("../ex/ug-libufs/perm.txt")))

The root is mounted read only, so creating #cmd("/newdir") fails with 68
(ROFS). #cmd("/u/herc01") is mounted with #cmd("OWNER=HERC01"), and the
session has no user ID yet, so the same call gets 72 (EACCES). Reading is never
refused.

*Who UFSD thinks the program is.* @ug-libufs-who has the details. A program that
is not authorized is the user whose ACEE its address space has, and it cannot
say otherwise: #cmd("ufs_setuser") gets 84 (PERM). An authorized program, the one
that called #cmd("clib_apf_setup") as #cmd("UFSPERM") does, is nobody and has
no user ID until it names one with #cmd("ufs_setuser"), and from then on the write
check compares that name with the #cmd("OWNER") of the mount. That is the case of the
output above: the session has just been opened and has no user ID, so #cmd("/u/herc01") refuses
the write with 72 (EACCES), and after #cmd("ufs_setuser") it accepts it. The comparison is case
sensitive: #cmd("\"mike\"") against #cmd("OWNER(MIKE)") gets 72 (EACCES). UFSD makes the
check at every #cmd("ufs_fwrite") and not only when the file is opened, so a file that is open
for writing fails with 72 after #cmd("ufs_setuser") has named another user. The third and fourth line
of the output above show the effect: after the call the same #cmd("ufs_mkdir") returns 0.

An authorized program may name any user, and UFSD does not check the name. The
fifth line shows it accepting #cmd("MALORY"), which is not a user of the system, with
the return code 0, and the sixth shows that the owner check then does its job and
refuses the write. An authorized program is trusted: the checks keep out a program that is not
authorized and has another user ID, and they do not keep out a program that can
authorize itself (@ug-config-idtrust).

A new file or directory belongs to the uid of the session and to the group of the
directory that holds it. Its permission bits are #cmd("rw-r--r--") for a file and
#cmd("rwxr-xr-x") for a directory, unless the program has called
#cmd("ufs_set_create_perm") (@ug-libufs-perm).

== Who the Program Is <ug-libufs-who>

#idx("libufs", "identity")
#idx("ufs_getuser")
#idx("ufs_setids")
This section is for release 2.0.0 and later. UFSD gives each session an identity:
a uid, a gid, up to 16 further groups, and the user ID of the session. The call
#cmd("ufs_getuser(ufs, &user)") returns it in a #cmd("UFS_USER"). Where it comes from, and the files that map a user ID to numbers,
are in @ug-config-identity. The program #cmd("UFSWHO") asks for it, makes a
directory in the file system of #cmd("IBMUSER") and in the one of #cmd("MVSCE01"),
names #cmd("IBMUSER") with #cmd("ufs_setuser"), makes another directory, and gives the
numbers with #cmd("ufs_setids"):

#code(read("../ex/ug-libufs/ufswho.c"), numbers: true)

Add it to the project file like the other programs (@ug-libufs-build). It takes the
parameter #cmd("AUTH"), and without it the program is not authorized. The first
run is a program that is not authorized, in a job of #cmd("IBMUSER"). The root of the test
system has #cmd("IBMUSER") as uid 1000 and gid 100 in its files
(@ug-config-idsetup):

#screen(raw(read("../ex/ug-libufs/who-plain.txt")))

#tab(caption: [The output of UFSWHO])[
  #table(columns: (1.5in, 1fr),
    [Line], [What it shows],
    [#cmd("open getuser")], [The session is the user of the ACEE: uid 1000, gid 100, the
      user ID #cmd("IBMUSER"). #cmd("source=1") says that the numbers come from the
      ACEE and the files. The other values of #cmd("source") are 0, for #cmd("nobody"),
      and 2, for what an authorized program set. #cmd("groups=-"): no further
      group.],
    [#cmd("mkdir")], [The program may make a directory in the file system with
      #cmd("OWNER(IBMUSER)") and may not make one in the file system with
      #cmd("OWNER(MVSCE01)"), which gives 72 (EACCES).],
    [#cmd("setuser"), #cmd("setids")], [Both are refused with 84 (PERM), and the
      session stays what it was.],
  )
]

The same program with #cmd("PARM=AUTH") calls #cmd("clib_apf_setup") first, so it is
authorized:

#screen(raw(read("../ex/ug-libufs/who-auth.txt")))

An authorized program is #cmd("nobody") when the session is opened, with no user ID
(#cmd("owner=-"), #cmd("source=0")), and it may make no directory in either file system.
#cmd("ufs_setuser(ufs, \"IBMUSER\", NULL)") returns 0, and UFSD maps the user ID through the
files: the identity is the one of the unauthorized program above, with
#cmd("source=2"). #cmd("ufs_setids") gives numbers, and UFSD takes them as they are: it
looks at none of the files. The user ID, #cmd("IBMUSER") here, is still the one that the
owner check compares. The call #cmd("ufs_setids(ufs, userid, group, uid, gid, groups, n)")
takes 0 to #cmd("UFS_MAXGROUPS") (16) further groups. A #cmd("userid") that has no line in
#cmd("/etc/passwd") makes #cmd("ufs_setuser") set #cmd("nobody") (uid and gid 65534)
with the user ID given.

In the #cmd("UFS_USER") that #cmd("ufs_getuser") fills, #cmd("owner") is the user ID of the
session and #cmd("group") is the group name that #cmd("ufs_setuser") was given: empty
unless an authorized program gave one, because UFSD maps no gid to a name.
After the files have changed (@ug-ops-refresh), the output of the program
shows the new numbers, and a further group:

#screen(raw(read("../ex/ug-libufs/who-edited.txt")))

The first line is a new session. The running session of a long-lived program would not
change.

== Permissions and Owners <ug-libufs-perm>

#idx("libufs", "permissions")
#idx("ufs_chmod")
#idx("ufs_chown")
#idx("ufs_set_create_perm")
This section is for release 2.0.0 and later. UFSD holds every call to the permission
bits of the file or the directory that it touches, against the identity of the
session (@ug-libufs-who): the owner bits if the uid of the session owns the file,
else the group bits if the session is in the group of the file, else the bits of the
others. The user 0 passes every check. A directory is searched, with its
execute bit, on the way to a file, and a directory with the sticky bit lets only
the owner of an entry remove it. The rules are the ones of Unix, and the table of
what each call needs is in the section "The Permission Check" of the
_UFSD Reference_. A program meets a refusal as a return code: 72 (EACCES) for a
bit that is missing, and 84 (PERM) for an operation that is only for the owner.
The check of the mode and of the #cmd("OWNER()") of the mount (@ug-config-access)
comes in addition.

Three things belong to a program that makes files and directories. A new object
belongs to the uid of the session and to the group of its directory. Its bits are
#cmd("rw-r--r--") for a file and #cmd("rwxr-xr-x") for a directory, or the value that
the program gave with #cmd("ufs_set_create_perm"). And the owner can change them
afterwards with #cmd("ufs_chmod"), and give the file to a group that it is in
with #cmd("ufs_chown"). The program #cmd("UFSMODE") does all this in a directory of
its own and tries what is refused:

#code(read("../ex/ug-libufs/ufsmode.c"), numbers: true)

Add it to the project file like the other programs (@ug-libufs-build). It takes the
parameter #cmd("AUTH"), and without it the program is not authorized and is the user
of its job. Run without the parameter, in a job of #cmd("IBMUSER"), uid 1000 and gid
100:

#screen(raw(read("../ex/ug-libufs/mode-plain.txt")))

#tab(caption: [The output of UFSMODE, not authorized])[
  #table(columns: (1.5in, 1fr),
    [Line], [What it shows],
    [#cmd("stat")], [The file was made after #cmd("ufs_set_create_perm(ufs, 0640)"),
      so it is #cmd("rw-r-----"). It belongs to the uid 1000 and the group 100, the
      group of the directory #cmd("/tmp/ufsmode"). The listing shows nine bits: the
      setuid, the setgid and the sticky bit are stored and are not shown.],
    [#cmd("chmod 0000")], [The owner may change the bits of its file, also to none.
      With no bit at all, #cmd("fopen") of the file for reading gives 72, to its own
      owner as well: the owner is held to the owner bits alone, and not given
      what the group or the others may do.],
    [#cmd("chmod 0644")], [The owner opens the file again.],
    [#cmd("chown uid 2000")], [Refused with 84: only the user 0 may give a file to
      another user.],
    [#cmd("chown gid 999"), #cmd("chown gid 100")], [The owner may give the file to a
      group that the session is in, here 100, and not to another one (84).
      #cmd("UFS_NOID") leaves the owner as it is.],
  )
]

With #cmd("PARM=AUTH") the program calls #cmd("clib_apf_setup"), names
#cmd("IBMUSER") with #cmd("ufs_setuser"), does the same, and then plays three other
users with #cmd("ufs_setids") against the file, which has the mode #cmd("rw-r-----")
and the group 100:

#screen(raw(read("../ex/ug-libufs/mode-auth.txt")))

#cmd("ALICE"), uid 2000 and gid 200, is neither the owner nor in the group 100. The
bits of the others are none, so the open gives 72, and the #cmd("chmod") of a file that
is not hers gives 84. #cmd("BOB") has the uid 2001 and the further group 100: the group
bits let him read (0) and not write (72). #cmd("ROOT"), uid 0, opens a file with the
mode #cmd("0000") for reading. At the end the program is #cmd("IBMUSER") again and
removes its file and its directory.

Where the directory of your program is open to the users that should write in
it, is the business of the administrator (@ug-config-perm). A file system that
#cmd("UFSFMT") has formatted has a root directory that belongs to its #cmd("UID") and
#cmd("GID"), with the mode #cmd("rwxr-xr-x"). Only that user may make something in
it, until somebody with the authority gives it other bits.

== Locking a File <ug-libufs-lock>

#idx("libufs", "locking")
#idx("ufs_flock")
#idx("flock")
This section is for release 2.0.0 and later. Two programs that write one file must
agree who writes when (@ug-intro-limits). #cmd("ufs_flock") lets them agree on the
whole file: a program asks for a shared lock to read, or for an exclusive lock
to write, and it waits for the lock, or does not. The lock is advisory. UFSD does not
keep a program that never asks away from the file, and there is no lock on a part
of a file. A lock belongs to the open file, so two handles of one file conflict even in
one program. It ends when the program unlocks it, closes the file, ends the session,
or ends.

The program #cmd("UFSLOCK") creates a file, or opens it, and asks for the exclusive lock.
The parameter says how:

#code(read("../ex/ug-libufs/ufslock.c"), numbers: true)

Add it to the project file like the other programs. The three jobs differ only in
the #cmd("PARM") of the step, as in @ug-libufs-run. #cmd("HOLD 25") makes the file,
takes the lock, and keeps it for 25 seconds. A second job with #cmd("TRY") was submitted 6 seconds
after the first, and a third with #cmd("WAIT") 4 seconds after that:

#screen(```
//RUN      EXEC PGM=UFSLOCK,PARM='HOLD 25'
//RUN      EXEC PGM=UFSLOCK,PARM='TRY'
//RUN      EXEC PGM=UFSLOCK,PARM='WAIT'
```)

The output of the three jobs, in the order of the jobs above:

#screen(raw(read("../ex/ug-libufs/lock-hold.txt")))

#screen(raw(read("../ex/ug-libufs/lock-try.txt")))

#screen(raw(read("../ex/ug-libufs/lock-wait.txt")))

The first job got the lock at once. The second asked with #cmd("UFS_LOCK_NB"), did not
wait, and got 96 (WOULDBLOCK), and its step ended with the condition code 4 because
the program returns 4 when it has no lock. The third waited, 13 seconds, until the first job
unlocked, and then got 0. The wait is in UFSD, which went on serving other clients
meanwhile.

#tab(caption: [What to know when you use ufs_flock])[
  #table(columns: (1.9in, 1fr),
    [Subject], [What it does],
    [#cmd("UFS_LOCK_SH"), #cmd("UFS_LOCK_EX")], [Any number of handles hold a shared lock
      together. An exclusive lock is held by one handle, and no shared lock is held
      beside it.],
    [Asking again], [A handle that holds a lock and asks again converts it. Without
      #cmd("UFS_LOCK_NB") the old lock is given up while the call waits.],
    [The end of the lock], [#cmd("UFS_LOCK_UN"), #cmd("ufs_fclose"),
      #cmd("ufsfree"), the end of the address space, and an #cmd("UNMOUNT") of the
      file system, after which #cmd("ufs_flock") gives 52 (IO). A job that abends
      or is cancelled leaves nothing locked.],
    [Waiting calls], [At most 16 at a time, for all the programs of the system. The 17th
      gets 4 (NOREQ), and so does the 5th of one session. They are served oldest first among
      those that can be granted, so a shared lock can be granted before an older request
      for an exclusive lock.],
    [Text not sent yet], [The text that #cmd("ufs_fputs") has collected is sent
      before the call, so that the next holder sees it.],
    [Other codes], [92 (BUSY): another call of the same handle waits. 56 (BADFD):
      the handle was closed while the call waited, or is not an open file.],
    [UFSD stops], [A call that waits then returns 8 (CORRUPT).],
  )
]

== Where libufs Differs from stdio <ug-libufs-stdio>

#idx("libufs", "stdio")
The names of the file functions look like those of the C library, and the
differences are the ones a programmer finds by experience. The table lists the
ones that were measured in the output of @ug-libufs-errors (the program
#cmd("ufspit.c")) and the ones that follow from the source of the library.

#tab(caption: [Differences between libufs and stdio])[
  #table(columns: (1.5in, 1fr),
    [Subject], [What libufs does],
    [Mode of #cmd("ufs_fopen")], [Only a first character of #cmd("r") or
      #cmd("R") opens for reading. Every other mode opens for writing and
      creates the file or empties it. #cmd("\"r+\"") and #cmd("\"w+\"") do not
      give a handle for both: a handle is for reading or for writing.],
    [Mode #cmd("\"a\"")], [Is not append. The file was written with "first" and
      a new line, then opened with #cmd("\"a\""), and "second" and a new line
      written: the file held 7 bytes, the second line only. Write the whole
      file again, or keep your own copy.],
    [Wrong direction], [#cmd("ufs_fwrite") on a read handle and
      #cmd("ufs_fread") on a write handle return 0, and #cmd("ufs_ferror")
      gives 20 (INVALID). The error flag of the handle stays set, and every
      later read and write fails, until the program calls
      #cmd("ufs_clearerr").],
    [Incomplete item], [#cmd("ufs_fread") takes an incomplete last item from
      the file and does not count it: of 10 bytes, with a size of 4, it returns
      2 items and the last 2 bytes are gone.],
    [#cmd("ufs_fseek")], [Always returns -1 and does nothing. There is no
      #cmd("ftell"). A file is read from the beginning to the end. To read it
      again, close it and open it again.],
    [#cmd("ufs_feof")], [Becomes true when the read-ahead of 4096 bytes reaches
      the end of the file, while lines are still held in the buffer. A loop
      #cmd("while (!ufs_feof(fp))") read 1 of 3 lines of a short file. Use
      #cmd("while (ufs_fgets(...))") as the test.],
    [#cmd("ufs_fgets") and #cmd("ufs_fread")], [#cmd("ufs_fgets") and
      #cmd("ufs_fgetc") read ahead 4096 bytes and keep them in the handle;
      #cmd("ufs_fread") does not look there. After a #cmd("ufs_fgets"), a
      #cmd("ufs_fread") of 4 bytes of a short file returned 0. Do not mix the
      two on one handle.],
    [#cmd("ufs_fputs") and #cmd("ufs_fwrite")], [#cmd("ufs_fputs") and
      #cmd("ufs_fputc") collect the text in the handle (4096 bytes) and send it
      when the buffer is full, at #cmd("ufs_fsync") and at #cmd("ufs_fclose").
      #cmd("ufs_fwrite") sends at once and does not flush the collected text
      first. "AAA" by #cmd("ufs_fputs"), "BBB" by #cmd("ufs_fwrite") and "CCC"
      by #cmd("ufs_fputs") gave a file with "BBBAAACCC". Do not mix the two on
      one handle.],
    [Errors at close], [#cmd("ufs_fclose") ignores a failure of the last send,
      and a NULL pointer or a handle that is not a file handle without a
      message. Call #cmd("ufs_fsync") and look at #cmd("ufs_ferror") before it, as
      the first program does.],
    [A failed open for writing], [When #cmd("ufs_fopen") with the mode
      #cmd("w") returns NULL for a file that exists, the file can be empty, for
      example with the code 52 (IO). Do not count on the old content. It is
      either as it was or empty. It is as it was with the
      code 4 (NOREQ, too many open files), and when the program has no memory
      for the handle\; for the second, link the program with the #cmd("libufs")
      of 2.0.0. Releases 1.5.3 and earlier, and the release candidate 2.0.0-rc1,
      emptied the file in both cases, and could damage it. The entry of #cmd("ufs_fopen") in the _UFSD
      Reference_ has the codes. Blocks that stay unused after such a failure are
      freed by #cmd("UFSFSCK") (@ug-recover-f2-unused).],
    [Partial writes], [If UFSD takes only a part of the text that
      #cmd("ufs_fputs") or #cmd("ufs_fputc") has collected, for example because
      the disk is full, the rest of the text is lost, and the call
      still returns the length or the byte as for success. Look at
      #cmd("ufs_ferror") after #cmd("ufs_fsync").],
    [#cmd("ufs_sync")], [Does nothing.],
    [#cmd("ufs_ftruncate")], [From release 2.0.0. It takes a handle that is open
      for writing, not a path. There is no open for writing that keeps the data
      (every mode but #cmd("r") empties the file), so cut or lengthen a file
      through the handle that wrote it. A longer size makes a hole that reads as
      zeros and takes no block, and a shorter size gives the blocks back. The
      position of the handle does not move, and #cmd("ufs_fseek") does nothing:
      after a cut below the position, the next #cmd("ufs_fwrite") leaves a hole
      between the new end and the position. Bytes that #cmd("ufs_fgets") and
      #cmd("ufs_fgetc") have read ahead and not returned are lost. The entry of
      #cmd("ufs_ftruncate") and the section "Holes in a File" of the _UFSD
      Reference_ have the rest.],
    [#cmd("ufs_diropen")], [The pattern (the third argument) is ignored. A
      directory with three #cmd(".txt") files and one #cmd(".dat") file listed
      six entries for the pattern #cmd("*.txt"). The entries #cmd(".") and
      #cmd("..") are always listed. The list is read when the directory is
      opened, sorted by name (in the EBCDIC order, small letters before
      capitals before digits) and a later change is not seen. The handle
      counts as an open file of the session until #cmd("ufs_dirclose"), and
      while the list grows the program needs up to one and a half times the
      memory of the table.],
    [Relative paths], [Work. After #cmd("ufs_chgdir") a path without a leading
      slash starts in that directory. #cmd("ufs_get_cwd") returns the text
      that you gave to #cmd("ufs_chgdir"), as you gave it, and not a clean
      path.

      #idx("directory", "current, removed")
      Release 2.0.0 and later: the current directory can be removed, by
      #cmd("ufs_rmdir") or, while it is empty, by a #cmd("ufs_rename") onto it,
      also from another session. After that, a call with a relative path fails
      with 28 (NOFILE) and changes nothing, also for #cmd(".") and
      #cmd(".."). Absolute paths work. To use relative paths again, change to a
      directory that exists, with #cmd("ufs_chgdir") and an absolute path.
      #cmd("ufs_get_cwd") still returns the old text. A current directory that
      is renamed or moved stays the current one. Releases before 2.0.0 went on
      using the removed directory: once a new directory had taken its place on
      the disk, relative paths started in the new one. The same 28 (NOFILE) comes,
      from release 2.0.0, when the operator unmounts the file system of the
      current directory (@ug-ops-mount).],
    [Long paths], [Keep a path to 255 characters. The library refuses a longer
      path before it sends a request. #cmd("ufs_chgdir"), #cmd("ufs_mkdir"), #cmd("ufs_rmdir"),
      #cmd("ufs_remove") and #cmd("ufs_stat") return 20 (INVALID) for a path
      of 256 characters or more\; the first four also set #cmd("ufs_last_rc"),
      #cmd("ufs_stat") does not. From release 2.0.0 the same holds for
      #cmd("ufs_lstat") (like #cmd("ufs_stat")), #cmd("ufs_readlink") (like the
      first four) and #cmd("ufs_symlink"), which refuses a target and a path of
      255 characters or more together (@ug-libufs-symlink). #cmd("ufs_diropen") returns NULL, and
      #cmd("ufs_fopen") returns NULL for a path of 256 characters or more\;
      neither sets #cmd("ufs_last_rc"). #cmd("ufs_ldiropen") (release 2.1.0)
      returns NULL and sets it to 20. Release 2.0.0 and later: #cmd("ufs_fopen")
      sends a path of 252 to 255 characters in a form that the server of release
      2.0.0 reads\; before, the limit of #cmd("ufs_fopen") was 251. UFSD 1.5.0 cut a path of 256
      characters or more to 255 in #cmd("ufs_chgdir"), #cmd("ufs_mkdir"),
      #cmd("ufs_rmdir") and #cmd("ufs_remove") and sent it with its 256th
      character in place of the terminating null\; UFSD 1.5.1 and later refuse it.],
  )
]

== Limits to Plan For <ug-libufs-limits>

#idx("libufs", "limits")
The limits of UFSD are in the chapter "Limits and Disk Format" of the _UFSD
Reference_. These are the
ones a program meets, with what was measured on the test system:

#tab(caption: [The limits a program meets])[
  #table(columns: (1.8in, 1fr),
    [Limit], [What happens],
    [Length of a name: 255], [Every file system holds names of 255 characters
      (@ug-libufs-f2). A name of more than 255 characters in a path gives 64
      (NAMETOOLONG) for every call that takes a path, and a path of 256
      characters or more is refused by the library with 20 (INVALID). UFSD
      releases before 2.0.0 held names of 59 characters. For a name of 60 their
      #cmd("ufs_fopen") returned NULL with the code 28 (NOFILE), also when it
      should create the file.],
    [Sessions: 64], [The 65th #cmd("ufsnew") returns NULL.],
    [Open files in a session: 64], [The 65th #cmd("ufs_fopen") returns NULL with
      the code 4 (NOREQ). Open directories (#cmd("ufs_diropen"), and from release
      2.1.0 #cmd("ufs_ldiropen") and #cmd("ufs_diropenat")) count
      as files. The 256 files that all sessions together may have open give
      the same code. Such a call changes no file. Releases 1.5.3 and earlier, and
      the release candidate 2.0.0-rc1, emptied an existing file that such a call
      opened for writing, and could damage it.],
    [Paths of #cmd("ufs_rename") and #cmd("ufs_link"): 254 together], [The two
      paths travel in one request of 256 bytes, each with its end mark. A pair
      of paths that is longer than 254 characters in all gets 20 (INVALID) from
      the library, before a request is sent. The path of #cmd("ufs_utime") may
      have 235 characters, that of #cmd("ufs_statfs") 255.],
    [Links of a file: 65535], [#cmd("ufs_link") of a file that has 65535 names
      gets 88 (MLINK).],
    [Entries in a directory: no fixed number], [A directory grows when no
      entry is free, as a file does, and the entries
      #cmd(".") and #cmd("..") are included. #cmd("ufs_fopen") that creates a
      file and #cmd("ufs_mkdir") get 44 (NOSPACE) when the disk has no free block
      for the directory (the chapter "Limits and Disk Format" of the _UFSD
      Reference_). UFSD releases before 2.0.0 held 16 blocks at most, 1024 entries
      at the block size of 4096, and gave 44 for the 1025th, also when the disk
      was empty.],
    [Memory of the program], [A handle of an open file takes about 8 KB of the
      heap of the program: the buffers for reading and for writing. In a batch
      step with the default region of the MVS/CE test system only 15 files could
      be opened at the same time (37 on the TK5 system of the first measurements),
      and #cmd("ufs_fopen") returned NULL with the code 52 (IO). With
      #cmd("REGION=8M") the limit was the 64 files of the session. Close files you no longer use, and give the step a region for
      the number of files that it holds.],
    [Size of a file: 4 GB − 1 bytes], [A disk with 4096-byte blocks is smaller
      than that. #cmd("ufs_fwrite") stops at the limit, and #cmd("ufs_ferror") gives 44
      (NOSPACE), also when the disk is not full. UFSD releases before 2.0.0 stopped at
      4 259 840 bytes on a disk with 4096-byte blocks.],
    [Inodes], [A file system holds the number of files and directories that it was
      formatted for. The next #cmd("ufs_fopen") or #cmd("ufs_mkdir") gets 48
      (NOINODES). The file system of the test system had 2045 free inodes. The
      program #cmd("UFSLIM") made a directory, which
      takes one, and then 2044 files in it, and the next one failed with 48.],
  )
]

The program #cmd("UFSLIM") that measured the last two rows creates files in a
directory of #cmd("/tmp") until a call fails, opens as many of them as it can,
and removes them. Its output, from a job with #cmd("REGION=8M"), is:

#screen(raw(read("../ex/ug-libufs/lim.txt")))

== Using libufs from Assembler <ug-libufs-asm>

#idx("libufs", "assembler")
#idx("assembler", "calling libufs")
libufs is a C library, and the functions follow the linkage of CC/370. An
assembler program calls them in one of three ways. All three were built and run
as batch jobs, and a fourth way is shown because it fails.

The names to call are the external names of the library, not the C names. A
function that the header declares with #cmd("asm(\"...\")") has exactly that
name, for example #cmd("UFS#MD") for #cmd("ufs_mkdir") and #cmd("UFS#FOPN") for
#cmd("ufs_fopen"). #cmd("ufsnew") and #cmd("ufsfree") have none; CC/370 makes
#cmd("UFSNEW") and #cmd("UFSFREE") of them. The table of all names is in the
Reference.

=== An Assembler Routine Called from C <ug-libufs-asma>

The simple case is a C program that has the #cmd("main") and calls an
assembler routine, which calls libufs. The routine follows the C linkage of
CC/370 (cc370): it is called with register 1 pointing to a
list of parameter values, register 13 pointing to the frame of the caller, and
the word at offset 76 of that frame holding the address of the next free
storage of the C stack. It takes a frame from there. When it calls a libufs
function, it builds the same kind of list: a list of the parameter
#emph[values], not of their addresses. A pointer parameter such as
#cmd("ufs_fclose(UFSFILE **)") gets the address of a word that holds the file.

The routine below writes a text to a file. The C program, the second listing,
opens the session, calls it, reads the file back with libufs and removes it.

#code(read("../ex/ug-libufs/asmput.asm"), size: 7.5pt)

#v(0.8em)
#code(read("../ex/ug-libufs/ufsasma.c"), size: 7.5pt)

#v(0.8em)
The module has two sources, as the project file shows. It ended with the
condition code 0 and printed:

#screen(raw(read("../ex/ug-libufs/asma.txt")))

=== An Assembler Program Without a C Main Program <ug-libufs-asmb>

This works too. A program that is entirely assembler follows the usual OS
linkage: its own save area in register 13 and register 1 pointing to a parameter list.
It cannot call C functions directly, because their linkage differs.
The macro #cmd("CCALL") of LIBC/370 makes a stub that calls a C function from
OS linkage. The stub branches to a routine of the C runtime that builds the C
environment at the first call; at the end the program calls #cmd("CCTERM")
to end it again. Each stub is a CSECT of its own that you name:

#screen(```
CUFSNEW  CCALL UFSNEW
CMKDIR   CCALL UFS#MD
```)

The program calls the stub with #cmd("L 15,=V(CMKDIR)") and #cmd("BALR 14,15"),
with register 1 pointing to a list of words, one for each parameter. A word
holds the #emph[value] of the parameter (a pointer, for a string or a handle),
not the address of the value, as in the program below, and the last word has
its high bit set. The stub takes at most 16 words, keeps only the 24 low bits
of each and takes the first word with the high bit as the end of the list. This
is right for pointers. A number does not arrive as it is if it needs more than
24 bits, or if it is negative. A function without a parameter needs register 1
set to 0 (#cmd("SR 1,1")) before the call, because the stub takes a register 1 of
another value for a list. Without it, the call of #cmd("CUFSNEW") ended in a
user abend in the test (U3104). The functions of the C runtime that the program
needs, such as #cmd("puts") (and #cmd("clib_apf_setup") (#cmd("@@APFSET")), if the
program still calls it), are called the same way. The return value comes back in register 15.

Link the program without the C startup and name its entry. In the project
file:

#screen(```
[module.UFSASMB]
sources = ["asm/ufsasmb.asm"]
startup = false
entry = "UFSASMB"
rent = false
reus = false
```)

MBT 3 needs the two attributes declared and aborts the build without them. The
program keeps its save area and its data in the module, in static areas, and
is therefore not reentrant.

The program opens a session, creates a directory and a file, writes a line, reads it back, prints it with #cmd("puts"), removes the
file and the directory, closes the session and ends the C environment:

#code(read("../ex/ug-libufs/ufsasmb.asm"), size: 7.5pt)

#v(0.8em)
It ended with the condition code 0 and printed:

#screen(raw(read("../ex/ug-libufs/asmb.txt")))

The program writes the line without a line end, so that #cmd("puts") makes
one. If the session fails it ends with the code 12, and if
the file cannot be opened with 8, in both cases after a message. Otherwise it
ends with 0. It does not check the return value of #cmd("ufs_mkdir")\; a
program of your own should.

*Do not leave out #cmd("CCTERM").* It writes what the C runtime has buffered and
closes the files that are still open. A program that ends without it loses
both, and nothing says so. With the call taken out, the program above ended with
the condition code 0 and the line it should have printed did not appear.

=== An Assembler Main Program Under the C Startup <ug-libufs-asmd>

The third way needs neither stubs nor #cmd("CCTERM"). The C startup (the
module #cmd("@@CRT0"), which MBT links by itself) builds the C environment and
then calls an entry point named #cmd("MAIN") as it calls the #cmd("main") of
a C program: register 1 points to the list of the two parameters #cmd("argc")
and #cmd("argv"), and the return code is expected in register 15. The main
program may be assembler. It follows the C linkage, as the routine of
@ug-libufs-asma does: it takes its frame from the C stack, and it calls the
functions of libufs and of the C runtime directly, with the lists of values
described above. When #cmd("MAIN") returns, the startup ends the environment.
The module needs no #cmd("startup") and no #cmd("entry") in the project file:

#screen(```
[module.UFSASMD]
sources = ["asm/ufsasmd.asm"]
rent = false
reus = false
```)

The program does the same work as the one of the previous section, and it
passes the code 0, 8 or 12 back in register 15:

#code(read("../ex/ug-libufs/ufsasmd.asm"), size: 7.5pt)

#v(0.8em)
It ended with the condition code 0 and printed:

#screen(raw(read("../ex/ug-libufs/asmd.txt")))

=== What Does Not Work <ug-libufs-asmno>

Calling a libufs function from OS linkage without the stub does not work.
The program below calls #cmd("UFSNEW") directly, as one would call a
subroutine, with a save area and no C environment:

#code(read("../ex/ug-libufs/ufsasmc.asm"), size: 7.5pt)

#v(0.8em)
The linkage editor resolved the name, and the step ended with a system abend:

#screen(raw(read("../ex/ug-libufs/asmc.txt")))

The functions need the C environment: a C stack with its frames, and the C
heap, because #cmd("ufsnew"), #cmd("ufs_fopen") and #cmd("ufs_diropen")
allocate memory. A routine that does not set the environment up or pass the
calls through #cmd("CCALL") has neither, and such a call typically ends in a
program check. These other ways were not built, and the book makes no claim
about them: a program in another language, and a program in an environment
other than a batch job.

This book does not describe C linkage or the C environment in general; see
the documentation of CC/370 (cc370) and LIBC/370 (libc370).

== When Something Goes Wrong <ug-libufs-trouble>

#idx("libufs", "troubleshooting")
#tab(caption: [Symptoms of a libufs program])[
  #table(columns: (2.0in, 1fr),
    [Symptom], [Cause and cure],
    [#cmd("ufsnew") returned NULL, #cmd("errno") 0], [UFSD is stopped or has
      no free session, or the program was linked with the library of an earlier
      release than UFSD. Look at the console and at #cmd("F UFSD,SESSIONS")
      (@ug-ops-stats), and compile and link the program again
      (@ug-libufs-relink).],
    [The step ends with condition code 12 and #cmd("ufsnew") returned NULL,
      #cmd("errno") 1], [Release before 2.0.0: the program is not
      authorised. Call #cmd("clib_apf_setup") first, or move to UFSD of
      release 2.0.0 (@ug-libufs-auth).],
    [S806 when the step starts], [The load module is not found. Check the
      #cmd("STEPLIB") and that the module is in the library
      (@ug-install-trouble).],
    [#cmd("ufs_mkdir") or #cmd("ufs_fopen") gives 68], [The file system is
      read only. Choose a mount that is read/write (@ug-ops-mount).],
    [The same gives 72], [The mount has an owner, and the user ID of the session
      is not it: for a program that is not authorized the user of its ACEE, for
      an authorized one the name it gave, or none (@ug-libufs-auth). Or, from
      release 2.0.0, the permission bits of the directory or of the file do not
      allow the call to the user of the session (@ug-libufs-perm).],
    [#cmd("ufs_flock") gives 96], [Another handle holds the lock, and the call was
      not to wait (@ug-libufs-lock).],
    [#cmd("ufs_fopen") gives 28 when it creates a file], [A directory on the
      path does not exist.],
    [#cmd("ufs_ferror") gives 52 on a file that worked before], [Release 2.0.0
      and later: the operator may have unmounted the file system. The console
      shows #cmd("UFSD064I"). Close the file and, once the file system is
      mounted again, open it anew. Without #cmd("UFSD064I"), look for
      #cmd("UFSD063E"), which names a failed read or write of the disk.],
    [#cmd("ufs_fopen") gives 52 and there are many files open], [The heap of
      the program is exhausted (@ug-libufs-limits).],
    [#cmd("ufs_fopen") or #cmd("ufs_mkdir") gives 48 on an empty file system],
      [The inodes are used up (@ug-libufs-limits).],
    [#cmd("ufs_ferror") gives 44], [The file reached its largest size, or the
      disk is full (@ug-libufs-limits).],
    [A file holds only the last write, or text in the wrong order], [The mode
      #cmd("\"a\"") empties the file, and the text of #cmd("ufs_fputs") is sent
      after #cmd("ufs_fwrite") (@ug-libufs-stdio).],
    [A program check (S0C1 in the test) in an assembler program], [A libufs function was called
      without #cmd("CCALL") and the C environment (@ug-libufs-asmno).],
    [Abend U3104 in an assembler program], [A function without parameters was
      called through a #cmd("CCALL") stub with a register 1 that is not 0
      (@ug-libufs-asmb).],
    [An assembler program ends with 0 and prints nothing], [The program did not
      call #cmd("CCTERM") (@ug-libufs-asmb).],
  )
]
