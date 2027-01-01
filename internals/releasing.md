# Releasing UFSD

Moved here from `CLAUDE.md`. The ecosystem-wide rules (id format, burned
ids, `DELETE`, the element-ownership wall, `LIST`) are in
`~/repos/mvs/.workspace/context/smp.md`; this file holds what is particular
to ufsd. Read both before cutting a release.

## Release acceptance: the package the CI builds

Board decision of 2026-11-08, after mvsMF 1.4.1 and FTPD 1.3.4 were
published with guides that described a different install job than the one
in the package.

**The release is accepted on the package the CI builds, never on one built
locally.** `release.yml` runs mbt's reusable `release3.yml`, which installs
the newest mbt 3 release at the time of the run; that one switches to the mbt
of `[toolchain] mbt` and packages with it. The pin is exact (`"3.2.1"`), so a
local mbt switches to the same one. A pin of a release line (`"3.2"`) is
satisfied by any 3.2.x, so an older local 3.2.x does not switch and builds a
package of its own. That is how it went wrong twice: the candidates were
packaged locally by an mbt whose install job still ran the `ACCEPT`; the
published packages (mbt 3.0.1, mvslovers/mbt#328) have an install job that
ends after the `APPLY` and a separate accept job,
`ufsd-<version>-accept.jcl` (job `UFSDACC`: `GUARD`, `ACCEPT`, `CLEANUP`), and nobody had compared the guides with them.

- What is measured for the release (first install, upgrade, removal, the
  guides, the release page) is the artefact of the release run
  (`gh release download vX.Y.Z -R mvslovers/ufsd`, checksums against the
  assets) or a CI build of the same commit. A local `mbt package` is a
  development aid; its output is no evidence for a release, whichever mbt
  built it.
- The CI builds the package only in the release run today (`build3.yml`
  runs the build and the tests; mvslovers/mbt#369 asks for a package
  artifact). Until then the acceptance of the package happens after the
  tag, on the published assets, before the approved page text goes on the
  release page. Record on the release issue the mbt version from the log
  of the release run and the checksums of the files that were tested.
- Before anything is run, compare the package with the guides: the file
  list of the archive against the file tables of `docs/installation.md` (the package README), `docs/uninstall.md`, `ug-install.typ` and `ug-remove.typ`, and the steps of
  each job (the comment header of every `.jcl` lists them) against the step
  tables and the upgrade and removal instructions. A difference is a stop:
  the release goes back to the board, and the page is not published as it
  is.
- A text that describes a job it was not measured with says so and names
  the package it was measured with.

## The SMP4 FMID

The id is the minor release: `T` + three product letters + major + minor +
`0`. One id per minor, **spent exactly once**, and each release's SYSMOD
deletes its predecessor (a patch needs an explicit id of its own, below):

```toml
[smp]
prefix = "TUFS"     # 1.5.0 -> FMID TUFS150, DELETE(TUFS140)
```

**No version component may ever exceed 9** — a 7-character id has no room for
a second digit. At patch 9 cut the next minor, at minor 9 the next major;
ufsd 1.3.10 cannot be expressed and must not be released.

Current: **`TUFS210`** for 2.1.0, released 2027-01-01 (tag `v2.1.0`); `main` is
version `2.1.0`. `mbt.toml` has no `fmid` line, so the FMID is derived from the
version. **The next release from `main` must delete `TUFS210`**, which its
`delete` list does not name yet (ufsd#661). 2.0.0 was released under
`TUFS200` (there is no 1.6.0 and no 1.7.0, ufsd#258). The two candidates of
2.0.0 were published under ids of their own, so that `TUFS200` stayed free for the release: 2.0.0-rc1 under **`TUFS2R1`** (board,
2026-12-25) and 2.0.0-rc2 under **`TUFS2R2`** (2026-12-29). Both ids are spent.
The 1.5.x line is at **`TUFS154`** for 1.5.4, deleting `TUFS153`, `TUFS152`,
`TUFS151` and `TUFS150` (every 1.5.x, board 2026-12-23); its patches are cut on
the branch `release-1.5.x`, whose `mbt.toml` sets `fmid` and `delete`
explicitly (1.5.2: `fmid = "TUFS152"`, `delete = ["TUFS151"]`).

The `delete` of `main` is explicit:
`delete = ["TUFS200", "TUFS2R2", "TUFS2R1", "TUFS154", "TUFS153", "TUFS152", "TUFS151", "TUFS150"]`,
the one place that says what is replaced: 2.0.0, every 1.5.x (board, 2026-12-23)
and both candidates (ufsd#418, ufsd#618), so that the upgrade is direct from any
of them (ufsd#641). `TUFS200` is the id that version 2.0.0 derives for itself, so
it joins the list only together with, or after, the move of the version past
2.0.0. An FMID that is not in the list is not replaced, and SMP ends with RC 00
and `NOT SEL` (measured with 2.0.0 over 2.0.0-rc2 and `TUFS2R2` left out, and
over 2.0.0-rc1 and `TUFS2R1` left out: every step RC 00, all six modules
`NOT SEL`; and with a package of 2.1.0 over an accepted 2.0.0 and `TUFS200` left
out: the same).

**The ids do not fit one `++VER` card.** The package needs mbt 3.2.1 or later,
which continues the `DELETE` operand on a further card (mvslovers/mbt#403).
mbt 3.2.0 writes it on one line, which ends past column 71 (column 75 with seven
ids), and `mbt package` stops.

A further release candidate needs an id of its own; that id joins the removal
jobs at once, and `delete` with the next package that replaces it. If a release
before 2.0.0 is cut from `release-1.5.x`, its id joins them as well
(`docs/installation.md` section 10, `TUFSDEL` in `docs/uninstall.md`).
The derivation from `[project] version` and `[smp] prefix` (1.5.0 gave
`TUFS150`, deleting `TUFS140`) covers an `x.y.0` release only (measured with
mbt 3.0.0-dev 6db906e):

- **A patch release stops the package.** For 1.4.1 mbt reports `version 1.4.1
  is a patch release: its FMID would be TUFS140 again, the minor's id, and a
  patch is a PTF, which mbt does not build yet -- set [smp] fmid (and delete)
  explicitly`. Per the rule above the patch is a function level of its own:
  set `fmid = "TUFS141"` and `delete = ["TUFS140"]`.
- **The minor after a patch needs `delete` by hand too.** An `x.y.0` derives
  `DELETE` of the previous minor's id whatever was released in between, so
  2.0.0 would delete `TUFS190`, a level that never existed, while a 1.5.x id
  is the installed owner. 2.0.0 is cut with
  `delete = ["TUFS2R2", "TUFS2R1", "TUFS154", "TUFS153", "TUFS152", "TUFS151",
  "TUFS150"]` beside the derived `fmid`; 2.1.0 added `TUFS200` to that list, where
  the derivation would have named `TUFS200` alone. A successor that does not
  delete the installed owner of
  `MOD(UFSD)` should install nothing at RC 00 -- the element-ownership wall in
  `~/repos/mvs/.workspace/context/smp.md`, inferred for this case, not
  measured. A prerelease (`2.0.0-dev`, `2.0.0-rc1`) does not package at all
  unless `fmid` is set to an id other than the release's; to look at the install
  job of such a version, set one, run `mbt package`, and read
  `++VER ... DELETE(...)` in `ufsd-<version>-inst.jcl` (it names the eight FMIDs
  of the line above).
- **A release deletes only the FMIDs of its `delete` list**: the one before
  it by derivation, whatever is named otherwise. A system that skipped a
  release that is not in the list still has an older owner of `MOD(UFSD)` and
  takes the same wall. 1.4.0 met it: `TUFS140` does not delete `TUFS120`, and
  its package README still described 1.3.0's path from 1.2.x (fixed after the
  release; the release page carries the correction). `docs/installation.md`
  section 10 opens with the `LIST CDS/ACDS MOD(UFSD)` check -- keep it, and
  update its "direct upgrade" owners with every release: with 2.1.0 they are
  `TUFS200`, `TUFS2R2`, `TUFS2R1`, `TUFS154`, `TUFS153`, `TUFS152`, `TUFS151` and
  `TUFS150`, all in the 2.1.0 `delete` list. The chain through 1.5.3 does not help SMP: it looks
  only at
  the list of the release being installed. The ids of every release go into
  the `++VER` of the dummy function `TUFSDEL` and the lists of
  `docs/uninstall.md`, so add the new id there with each release.

Burned here: `TUFS110` (1.1.x, never released but accepted on a test system),
`TUFS120` (1.2.0-1.2.2, `REC APP ACC` on mvsdev), `TUFS130` (1.3.0, released
2026-09-14), `TUFS140` (1.4.0, released 2026-10-13), `TUFS150` (1.5.0,
released 2026-10-20), `TUFS151` (1.5.1, released 2026-10-26 from
`release-1.5.x`), `TUFS152` (1.5.2, released 2026-10-27 from `release-1.5.x`),
`TUFS153` (1.5.3, released 2026-12-23 from `release-1.5.x`), `TUFS154` (1.5.4,
released 2026-12-26 from `release-1.5.x`), `TUFS2R1` (2.0.0-rc1, published
2026-12-25 as a pre-release, ufsd#418), `TUFS2R2` (2.0.0-rc2, published
2026-12-29 as a pre-release, ufsd#618), `TUFS200` (2.0.0, released
2026-12-29), and `TUFS210` (2.1.0, released 2027-01-01). `TUFS160` and
`TUFS170` go to no
release: 1.6.0 and 1.7.0 are not released, what was on `main` for them shipped as
2.0.0 (`TUFS200`).
(A development
build of `main` as 1.6.0-dev carried `TUFS160`; see the development-build
section of `docs/uninstall.md`.) `TUFS121` and `TUFS122` are never assigned
-- those releases shipped under `TUFS120` when the rule was one id per
*minor*, so the id space skips. `TUFS131` was assigned to 1.3.1, which was
never cut -- the libc370 2.0 port made the next release 1.4.0 -- so it is
unspent and stays unassigned. The gaps are deliberate.

Never re-spend an id, and never install a test package under the real one: a
test needs a throwaway id **and** throwaway module names, because SMP keys
element ownership on `MOD(name)`, not on the target library. See
`~/repos/mvs/.workspace/context/smp.md` for the full rule and the measurements
behind it.

## The DD name of the target library

From 2.0.0 SMP installs `UFSD.LINKLIB` through the DD name `UFSLINK`
(`[smp] target_dd`). The releases 1.x used the default, `LINKLIB`, which the
SMPAPP procedures use for `SYS1.LINKLIB` (ufsd#413). SMP stores the DD name
with every module it installs, so the DELETE of a 1.x level still goes by
`LINKLIB` (2.0.0-rc1 and 2.0.0-rc2 were installed through `UFSLINK` already, so
the install job needs both DD names):

```toml
[smp.predecessor]
LINKLIB = "UFSD.LINKLIB"
```

mbt writes it as a `//HMASMP.LINKLIB` statement ahead of the others into the
`APPLY CHECK`, `APPLY` and `ACCEPT` steps (mbt 3.2.0 or later). This table is
for the release that moves the DD name and is removed after it. **It stays for
as long as the `delete` list names a 1.x FMID**, because only those levels were
installed through `LINKLIB`; a release whose list names none of them drops it.
Without the table and with a 1.x FMID in the list, the DELETE goes to
`SYS1.LINKLIB`, SMP still prints `HMA2240`, and `UFSDSSIR` stays behind in
`UFSD.LINKLIB`.

The DD name itself does not change again. The removal jobs in
`docs/uninstall.md` carry both statements, because they delete any release.

## The manuals (ML05-0001, ML05-0002)

The User's Guide and the Reference are in `docs/books/` (Typst, the
`bookmaster` submodule). Release 1.5.0 shipped without them; they were made
afterwards and attached to the existing release.

**Before the release PR:**

1. The edition notice of both books (`ml05-0001.typ`, `ml05-0002.typ`, "This
   edition applies to ...") names the release whose behaviour the text
   describes. The edition digit is the last one of the number in both
   files (`ML05-0001-1` is the first edition) and appears again in
   `docs/books/Makefile`, `docs/books/web/build.sh` and
   `docs/books/web/index.html` (the PDF names). A new edition changes all
   five together.
2. Messages, commands, configuration parameters and limits are written from
   the source (`apx-messages`, `ref-cmd`, `ref-cfg`, `ref-lim`). A PR that
   changed one of them has updated the book in the same PR or named the stale
   section in its body.
3. Screens under `docs/books/ex/` are real output of a run in a throwaway
   container (`--dist tk5`, the release installed with SMP), never typed by
   hand. A changed message needs a new capture.
4. `make -C docs/books` and `sh docs/books/web/build.sh site` build without
   an error. The `books` workflow does the first on every PR.
5. `docs/installation.md` (the package README) shows the start console of
   one release in section 8 and the FMID ids in sections 10 and 11, and
   `docs/uninstall.md` the FMID table, the `DELETE` list of the dummy function
   `TUFSDEL` and the `UCLIN` jobs (also the book chapter `ug-remove.typ`).
   Replace the console with the capture in `docs/books/ex/ug-ops/start.txt`
   and add the new id to the jobs.

**At the release:** `release.yml` has a `books` job (`needs: release`). It
builds the PDFs from the tag with `SOURCE_DATE_EPOCH=0`, so a rebuild gives
the same bytes, and attaches `ml05-0001-<edition>.pdf`,
`ml05-0002-<edition>.pdf` and their lines in `SHA256SUMS`. Check the lines
with `sha256sum -c` on the downloaded assets, as for the other assets.

**A release that exists already** (1.5.0 was the first): build the PDFs from
the tag in a clean checkout with `SOURCE_DATE_EPOCH=0 make -C docs/books`,
then `gh release upload vX.Y.Z --clobber <the two PDFs> SHA256SUMS`. A release
page is final, so this needs the maintainer's approval first. When the
upload replaces an earlier edition (`-0` by `-1`), delete the old PDFs with
`gh release delete-asset`, drop their lines from `SHA256SUMS` and change the
file names on the release page; the approval names all of it.

**Read the Docs** builds the web form from the default branch
(`.readthedocs.yaml`, the same sources). The project is registered by the
maintainer; a change of the build commands is a change of that file.
