[![Ask DeepWiki](https://deepwiki.com/badge.svg)](https://deepwiki.com/mvslovers/mbt)
# UFSD

**UFSD** is a cross-address-space virtual filesystem daemon for IBM MVS 3.8j, running on Hercules-emulated mainframe systems.

It runs as a Started Task (STC) and gives client programs Unix-like filesystem access to BDAM datasets. Clients call it through one SVC that UFSD installs while it runs (238 unless configured otherwise), so a program does not have to be authorized to use it; the `libufs` client library provides a clean C API and serves as a drop-in replacement for [ufs370](https://github.com/mvslovers/ufs370).

```
Client Address Space          UFSD STC Address Space
─────────────────────         ──────────────────────────────
  your program                  dispatch loop
    │                             ├─ session table (64 slots)
    ▼                             ├─ global file table (256)
  libufs                          ├─ inode / directory / block I/O
    │  SVC 238                    └─ BDAM datasets
    ▼
  SVC routine (UFSDSVC, in CSA, runs in the caller's address space)
    │  CS lock-free queue
    └──── CSA ────────────────▶ UFSD_ANCHOR (request + buffer pools)
```

## Known Limitations

- **No per-file permission system.** Access control is mount-level only (RO/RW mode + OWNER restriction). There are no per-file or per-inode permission checks. UFSD 2.0 is to enforce Unix permissions against the caller's identity; see [the 2.0 plan](internals/plan-2.0.md).
- After `/C UFSD` the ESTAE gives the SVC back at once and deliberately retains the CSA and the subsystem entry that names it; the next `/S UFSD` reclaims them automatically (UFSDCLNP remains the standalone fallback)
- No hard links or file locking. Symbolic links come with release 2.0.0 (see the _UFSD User's Guide_).
- Maximum file size: 4 GB − 1 (single and double indirect blocks, from 2.0.0; 4.06 MB before, at the block size 4096)
- Hard links, long names and permissions are planned in [`internals/plan-2.0.md`](internals/plan-2.0.md) (#204)
- On-disk format is not finalized — images may not be portable across future versions

## Installation

Download `ufsd-<version>-dist.zip` (or `.tar.gz`) from the
[latest release](https://github.com/mvslovers/ufsd/releases/latest). It holds the
load modules, the sample library, the three installation jobs (allocate, install
and accept) and a step-by-step guide.

Installation runs through **SMP 4**, the SMP that ships with MVS 3.8j: upload two
XMITs, submit the allocation job once, submit the install job, and submit the
accept job when you have tried the product. The system then records what is
installed, and there is a defined way to remove UFSD again.

The complete procedure — including which sample member to copy where, and the
authorisation question — is [docs/installation.md](docs/installation.md), which
is also the README inside the archive.

### Disk Setup

Each mounted filesystem lives in a BDAM dataset, and there are two ways to create one:

- **On MVS**, with the `UFSFMT` batch utility. No host toolchain, nothing to upload — allocate the dataset and format it in a single job (`samplib/ufsfmt`). This is the route for the root disk and for any empty filesystem.
- **On a host**, with [`ufsd-utils`](https://github.com/mvslovers/ufsd-utils), when the disk should arrive with content already on it: create an image, fill it with `cp -r`, then upload.

`UFSFMT` writes disk format 2 (4.4BSD UFS1) unless `FORMAT 1` is given in its `SYSIN`; `ufsd-utils` from its release 2.0.0 does the same (`create --format 1` writes the V7 layout) and converts an image of format 1 into format 2. On MVS the batch program `UFSMIGR` (sample job `UFSD.SAMPLIB(UFSMIGR)`) converts a disk of format 1 into a disk of format 2 that `UFSFMT` made, and never writes the old disk. UFSD 2.0.0 mounts format 2 only: a disk of format 1 is refused with `UFSD041E` and never written. See [docs/disk-setup.md](docs/disk-setup.md) for both routes. `UFSFMT` is described in the _UFSD User's Guide_ (ML05-0001), chapter 4, "Creating Disks".

### Starting and Stopping

```
/S UFSD                         Start with default config
/S UFSD,M=UFSDPRM1              Start with alternate config member
/F UFSD,STATS                   Show status and mount info
/F UFSD,SESSIONS                List active sessions
/F UFSD,HELP                    List available commands
/P UFSD                         Stop the server
```

The operator commands are in the _UFSD User's Guide_ (ML05-0001), chapter 6, "Running UFSD", and in full in the _UFSD Reference_ (ML05-0002), chapter 1, "Operator Commands".

## Configuration

The server is configured through a Parmlib member referenced by the `UFSDPRM` DD card. Key statements:

| Statement | Parameters | Description |
|-----------|-----------|-------------|
| `ROOT` | `DSN` | Root filesystem (always mounted at `/`, read-only for clients) |
| `MOUNT` | `DSN`, `PATH`, `MODE`, `OWNER` | Additional filesystem mount |

| Parameter | Values | Default | Description |
|-----------|--------|---------|-------------|
| `DSN(name)` | dataset name | — | BDAM dataset to mount |
| `PATH(/path)` | absolute path | — | Mount point |
| `MODE(RO\|RW)` | `RO` or `RW` | `RO` | Read-only or read-write |
| `OWNER(userid)` | RACF userid | — | Restrict writes to this userid |

The statements are in the _UFSD User's Guide_, chapter 5, "Configuring UFSD", and in full in the _UFSD Reference_, chapter 2, "The UFSDPRM Statements". [docs/configuration.md](docs/configuration.md) says which book answers which question.

## Ecosystem

UFSD is part of the [mvslovers](https://github.com/mvslovers) open-source ecosystem for MVS 3.8j.

| Project | Description |
|---------|-------------|
| [ufsd](https://github.com/mvslovers/ufsd) | Cross-address-space UFS filesystem daemon (this project) |
| [ufsd-utils](https://github.com/mvslovers/ufsd-utils) | Host-side CLI for creating and managing UFS disk images |
| [httpd](https://github.com/mvslovers/httpd) | Multi-threaded HTTP/1.1 server |
| [mvsmf](https://github.com/mvslovers/mvsmf) | z/OSMF-compatible REST API (server module for HTTPD) |
| [ftpd](https://github.com/mvslovers/ftpd) | Standalone FTP daemon |

## For Developers

The libufs client library provides a POSIX-like C API for session management, file I/O, directory operations, and metadata queries. Programs that used ufs370 can switch to libufs with no source changes — the function signatures and asm aliases are identical.

The libufs functions and how to call them from C and assembler are in the _UFSD User's Guide_ (ML05-0001), chapter 7, "Programming with libufs", and in the _UFSD Reference_ (ML05-0002), chapter 5, "The Client Library libufs". Build instructions, architecture overview and the wire protocol are in [internals/development.md](internals/development.md).

## Credits

- **Mike Großmann** — author and maintainer of UFSD
- **Michael Dean Rayborn** — original designer of the in-address-space UFS370 filesystem that UFSD is based on

Disk format 1, the format of UFSD 1.x, is derived from the Unix V7 filesystem, with code originally contributed to The NetBSD Foundation by UCHIYAMA Yasushi.

Disk format 2, the only format UFSD 2.0.0 mounts, is the 4.4BSD Fast File System in its UFS1 form. See [THIRD-PARTY.md](THIRD-PARTY.md).

## License

See [LICENSE](LICENSE) for details. Parts that follow the 4.4BSD Fast File System
are listed in [THIRD-PARTY.md](THIRD-PARTY.md).
