#import "../bookmaster/bookmaster.typ": *

= Glossary <ug-glossary>

This glossary defines the terms of UFSD, and of MVS and SMP as far as this
book uses them. A term printed in _italics_ in a definition has an entry of
its own.

#let g(..items) = deflist(width: 1.45in, ..items.pos().enumerate().map(
  ((i, x)) => if calc.even(i) { par(justify: false, strong(x)) } else { x }))

#g(
  [ACEE], [The accessor environment element that RAKF builds for a user. UFSD
    reads the user ID in it for a program that is not _authorized_
    (@ug-config-identity).],
  [ACDS], [The SMP data base of the _accepted_ SYSMODs. Its counterpart for
    the applied ones is the _CDS_ (@ug-remove-uclin).],
  [anchor], [The control block in the common storage from which UFSD reaches
    all its other storage. A _reclaim_ finds it through the _SSCT_ (@ug-recover).],
  [APF], [Authorized program facility. A program that runs with authority
    must be loaded from an APF-authorised library, or UFSD gets its authority
    from the SVC of RAKF (@ug-install-auth).],
  [authorized], [Said of a program whose job step is APF authorized, or that
    issues the SVC in supervisor state or with a PSW key of 0 to 7. Only an
    authorized program says whom its session is for (@ug-config-identity).],
  [ASCB], [The address space control block. UFSD stores the one of the server
    in the _anchor_, to tell a live server from an orphan (@ug-recover-guard).],
  [BDAM], [The basic direct access method. UFSD reads and writes the
    blocks of a _file system_ with it.],
  [block], [The unit of space of a _file system_. The size is 4096 bytes
    unless the format says otherwise (@ug-disks-space).],
  [CDS], [The SMP data base of the _applied_ SYSMODs. See _ACDS_.],
  [client], [A program in another address space that uses UFSD through its
    SVC, such as HTTPD or FTPD (@ug-intro).],
  [CSA], [The common service area. The storage that all address spaces can
    reach. UFSD keeps its _anchor_, its pools and its _SVC routine_ there
    (@ug-intro-how).],
  [file system], [One formatted BDAM data set with a _superblock_,
    tables of inodes and data blocks (@ug-intro-fs).],
  [format 1, format 2], [The two kinds of _file system_ that UFSFMT writes.
    Format 2 is UFS of 4.4BSD (UFS1), the only format that UFSD mounts from release
    2.0.0 (@ug-disks-f2). Format 1 is the V7 layout of the earlier releases. UFSFMT
    writes it on request, and UFSD 2.0.0 refuses a disk of it at the mount
    (@ug-config-f1). UFSFMT writes format 2 by default.],
  [FMID], [The function modification identifier. The identifier of the
    release in the SMP inventory, #cmd("TUFS200") for UFSD 2.0.0
    (@ug-remove).],
  [identity], [The uid, the gid, the further groups and the user ID of a
    session (@ug-config-identity).],
  [inode], [The record of a file or directory in a _file system_. The number
    is fixed when the disk is formatted (@ug-disks-space).],
  [MODIFY], [The console command #cmd("F") that sends a command to a running
    started task (@ug-ops-commands).],
  [mount], [The act of attaching a _file system_ to a directory of the tree,
    and the state afterwards (@ug-config).],
  [mount point], [The directory on which a _file system_ is _mounted_
    (@ug-config-points).],
  [nobody], [The user number 65534 and the group number 65534: the identity
    of a session whose program has no _ACEE_ or no line in #cmd("/etc/passwd"),
    and of an _authorized_ program until it names a user (@ug-config-identity).],
  [orphan], [The common storage of a server that has ended without freeing it
    (@ug-recover).],
  [reclaim], [The freeing of an _orphan_. The start of UFSD does it, and so
    does #cmd("UFSDCLNP") (@ug-recover-auto).],
  [root], [The first _file system_ of the tree, mounted on #cmd("/").],
  [session], [The connection of one _client_ program to UFSD. It holds the
    open files and the user ID of the client (@ug-ops-stats).],
  [SMP], [The system modification program. It installs UFSD and keeps the
    inventory of what is installed (@ug-install).],
  [SSCT], [The subsystem communication table entry. UFSD registers the
    name #cmd("UFS2") with it. A _client_ finds the _anchor_ and the SVC number
    through it.],
  [started task], [A program that the operator starts with #cmd("S") and that
    runs without a user. UFSD is one (@ug-ops-start).],
  [subsystem], [An MVS component that is registered by name. UFSD registers
    the name #cmd("UFS2"), only as a directory entry for its clients.],
  [SVC routine], [The module #cmd("UFSDSVC") in the _CSA_. UFSD points an SVC
    at it. It takes the request of a _client_ in the client's own task and
    queues it for the server (@ug-intro-how).],
  [superblock], [The record of a _file system_ that starts at byte 8192
    of the data set. It describes the geometry and the free space, and UFSD writes it back at a stop and at an
    unmount (@ug-ops-stop).],
  [symbolic link], [A name that holds the text of another path, its target. A
    path that crosses it goes on at the target. UFSD stores symbolic links from
    release 2.0.0 (@ug-libufs-symlink).],
  [UCLIN], [The SMP statements that edit the inventory directly. They remove
    the _FMID_ of UFSD (@ug-remove-uclin).],
  [UFSD], [The started task and subsystem that serves the file systems.],
  [UFSFMT], [The utility that formats a data set as a _file system_
    (@ug-disks-format).],
  [UFSFSCK], [The utility that checks a _file system_ of _format 2_ and
    repairs what the inodes decide (@ug-recover-f2).],
  [UFSMIGR], [The utility that converts a _file system_ of _format 1_ into
    one of _format 2_ (@ug-disks-migr).],
  [XMIT], [The format of a data set that was unloaded with TRANSMIT. The
    load modules and the sample library of the release are XMIT files
    (@ug-install-upload).],
)
