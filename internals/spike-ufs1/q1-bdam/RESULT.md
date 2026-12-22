# Spike ufsd#209, question 1: BDAM record per fragment or per block

Part 1 of 3 of the UFS1 spike (`internals/plan-2.0.md`, B.1). The question:
UFS1 addresses fragments (for example 1 KB of a 4 KB block). Is a physical
BDAM record

- **A**: one fragment, so a block read is a chain of records in one `EXCP`, or
- **B**: one block, so writing a fragment is read, change, write of the block?

Everything below was measured in a throwaway MVS/CE container on Hercules,
against format 1 as the control. Every number in this file is derived from the
raw output under `data/` with `scripts/analyze.py` (commands in
[Repeating the measurement](#repeating-the-measurement)). No product code was
changed.

## Recommendation

**Take B: one BDAM record per 4 KB block, fragments are offsets inside it.**

1. **A needs a channel-program layer, B does not.** With ordinary BDAM requests
   (A1, A2) a block of four 1 KB records is read and written at 0.26 to 0.37
   times the rate of format 1's block I/O (B), and with 2 KB records at 0.49 to
   0.59 times. Overlapping the requests (A2) gains 0 to 11 % over A1. Only one `EXCP`
   with chained `READ DATA` (AX) makes A competitive, and that means UFSD
   builds its own channel programs from the DEB's extents and the device's
   records per track.
2. **Where both use `EXCP`, A is slower on whole blocks and faster only on
   sub-block updates.** AX against BX (same access path, only the record size
   differs): whole-block rate 0.71 to 0.96 times, fragment update 1.26 to 1.39
   times (tables below). The fragment update is the one case B pays for twice
   (read, then write); a block buffer in UFSD absorbs it for blocks that are
   already in storage, which is outside this measurement.
3. **A costs capacity.** Because a block must not cross a track (one chain
   reads one track), 1 KB records leave 25 % of a 3350 track, 30 % of a 3380
   and 33 % of a 3390 unused; 2 KB records leave 0 %, 10 % and 17 %. B has no
   such loss: 4096-byte records are what format 1 already uses.
4. **A has more to get wrong.** Chained writes need `SEARCH ID`, `TIC` and
   `WRITE DATA` per record (three CCWs; Hercules rejects two chained
   `WRITE DATA`, sense X'80'); blocks per track depend on the device type and
   record size and must be known to the allocator and to UFSFMT.

The measurement also shows something **independent of the choice**: the BDAM
access method plus `oscheck()` (which sets up an ESTAE per call) is the larger
cost here. One block on `EXCP` (BX) runs at 1.34 to 1.95 times the rate of the
same block through BDAM (B), the format 1 path. If UFSD 2.0 is to be faster
than 1.x, the lever is the I/O layer, and it works for B (and for whole-track
chains: BX reads a track of four blocks at 2.9 to 3.0 times the block rate of
single-block BX requests, see `R-trk`).

If sub-block writes turn out to dominate in practice, 2 KB records are the
fallback: AX at 2 KB reads at 0.84 to 0.95 times the rate of BX, updates a fragment 1.26
times faster than BX, and costs no capacity on a 3350 (10 % on a 3380, 17 % on
a 3390).

## What was measured

Six access paths; "block" is a 4 KB logical block, "fragment" a 1 KB (or 2 KB)
part of it.

| Variant | BDAM record | Block read/write | Fragment read/write |
|---|---|---|---|
| B | 4096 bytes | `osdread`/`osdwrite` + `oscheck`, one request: **the format 1 path** (`ufsd_blk_read`, `ufsd_blk_write`, `src/ufsd#blk.c`) | read the block; write = read block, change, write block |
| BX | 4096 bytes | one `EXCP`, one record | the same, on `EXCP` |
| A1 | fragment | k BDAM requests, each CHECKed before the next | one BDAM request |
| A2 | fragment | k BDAM requests issued, then CHECKed | one BDAM request |
| AX | fragment | **one `EXCP`**: `SEARCH ID EQUAL`, `TIC`, k x `READ DATA` (writes: k x `SEARCH ID`, `TIC`, `WRITE DATA`) | one `EXCP`, one record |

k = 4096 / fragment size. The control (B) is format 1's access: the data set
has the attributes `UFSFMT` gets (`DSORG=PS,RECFM=U,BLKSIZE=4096`, opened
`DISP=OLD` for BDAM update), is addressed by relative block number, and every
request is `osdread`/`osdwrite` followed by `oscheck`, as in
`ufsd_blk_read`/`ufsd_blk_write`. The benchmark's own copy of those three
calls is `b_read`/`b_write` in `src/bdambnch.c`. (UFSD additionally installs a
SYNAD stub on the DCB; that does not change the path length of a good request.)

Eight operations per variant, each timed over a fixed number of operations
with the TOD clock:

| op | what | unit |
|---|---|---|
| R-seq | read M consecutive blocks | blocks/s |
| R-rnd | read M random blocks | blocks/s |
| R-hot | read M random blocks out of a window of 32 blocks (stays in Hercules' track cache) | blocks/s |
| R-trk | read all blocks of a track with one chain, BX and AX only | blocks/s |
| W-seq | write M consecutive blocks | blocks/s |
| W-rnd | write M random blocks | blocks/s |
| FR-rnd | read one random fragment | fragments/s |
| FW-rnd | replace one random fragment (B, BX: read block, copy, write block) | fragments/s |

## Method

- **Container:** local, no remote host, `mvsce-target up` with the MVS/CE image
  `ghcr.io/mvslovers/mvsce@sha256:7ce810ce0fba609af00c14293d0532348a0bca3945d1a5b24adbdab2da7779e8`,
  Hercules 4.10.0.11783-SDL-DEV-ga7423980, **one emulated CPU** (`NUMCPU 1`),
  16 MB storage. The Docker host has **4 CPUs** and was not idle (see Noise).
  Container CPU shares raised from the script's default 2 to 4096
  (`docker update --cpu-shares`) so that other containers do not starve it.
- **Device:** the 3350 volume `WORK00` of the image (the volume the tooling
  targets). The two data sets are on the same volume, 5000 tracks (B) and
  6667 (1 KB) or 5000 (2 KB) tracks (A).
- **Data:** 20000 logical blocks of 4096 bytes (82 MB). B: 20000 records of 4096 bytes,
  4 per track. A: blocks are aligned to tracks; a 3350 track holds 15 records
  of 1 KB, so 3 blocks (12 records) are used and 3 records stay filler
  (`0xEE`, never addressed). Each fragment starts with its id and a generation
  word; the rest comes from a 256 KB pseudo-random pool, so Hercules' track
  compression cannot make the tracks small. `VERIFY` reads every block through
  every access path and compares all words except the generation (`bad=0` in
  all jobs, after all writes).
- **Cache:** the data sets are 82 MB (B) and 102 MB (A, 1 KB) of records against the cckd track
  cache of Hercules. Over a job 38 to 41 % of the cckd track lookups hit the
  cache and about 140000 miss (table below). What the data cannot get out of
  is the **host's page cache** (the DASD images are files; the host has several
  GB of free memory); that was not defeated and is not measurable from inside.
  `R-hot` (a 32-block window, always in the track cache) is 1.05 to 1.68 times
  the rate of `R-rnd` of the same variant for B, BX and AX (A1, A2 at 2 KB:
  0.94 to 0.99), so the cache effect is real but smaller than the differences
  between most variants. Writes complete into the
  track cache; Hercules flushes them to the file later, so the write rates do
  not contain host disk latency.
- **Protocol per job:** 7 repetitions; in each repetition all 8 operations,
  and within one operation all 5 variants, the start variant rotated per
  repetition. Random sequences are the same for all variants (seeded per job,
  repetition and operation); the sequential window moves every repetition.
  M = 1000 operations per measurement. 3 jobs per fragment size (seeds 1, 2,
  3), so **21 measurements per point**, plus `VERIFY` of both data sets at the
  end of each job.
- **Statistics:** `analyze.py` prints the median of the 21 rates, the minimum
  and maximum, the standard deviation, and the median of the **paired ratios**
  (variant against B, or against BX, measured in the same repetition of the
  same job a few seconds apart, so a good part of the host's load cancels).
- **Timing:** TOD clock (`STCK`) around each measurement, microseconds. All
  rates here are Hercules wall-clock rates on a busy host: **ratios between
  variants are the result, absolute numbers are not a prediction for real
  hardware.**

### Noise

The host was shared with other work; the 1-minute load average on 4 CPUs was
between 4.8 and 9.1 during the jobs. The standard deviation of the 21
measurements of a point is 10 to 26 % of its mean in the 1 KB campaign and 18
to 28 % in the 2 KB campaign; the standard deviation of the three job medians
of a point (column `jobsd%` of the analysis) is up to 12.5 % and 23.7 % of
their mean.
Read differences below about 25 % as "no difference measured". The paired
ratios still spread widely (min to max in the tables) but their medians agree
between the 1 KB and the 2 KB campaign for the large effects.

| fragment | run | job | time (UTC) | load 1 min start / end | step CPU of elapsed | cckd hits | cckd misses | hit rate |
|---|---|---|---|---|---|---|---|---|
| 1 KB | 1 | JOB00052 | 09:15-09:23 | 4.77 / 5.18 | 06:26 of 08:28 | 97425 | 142118 | 40.7 % |
| 1 KB | 2 | JOB00053 | 09:23-09:32 | 5.18 / 7.07 | 06:28 of 08:28 | 97263 | 142159 | 40.6 % |
| 1 KB | 3 | JOB00054 | 09:32-09:40 | 7.07 / 5.84 | 06:27 of 08:30 | 97236 | 142120 | 40.6 % |
| 2 KB | 1 | JOB00059 | 09:44-09:50 | 9.12 / 7.62 | 04:37 of 06:33 | 87555 | 140425 | 38.4 % |
| 2 KB | 2 | JOB00060 | 09:50-09:56 | 7.62 / 7.67 | 03:54 of 05:15 | 85749 | 139573 | 38.1 % |
| 2 KB | 3 | JOB00061 | 09:56-10:01 | 7.67 / 4.80 | 03:57 of 05:23 | 86265 | 139734 | 38.2 % |

The guest's step CPU time is 71 to 76 % of its elapsed time: on Hercules the
device answers almost at once, so what the variants are compared by is mainly
the **MVS path length per I/O and per CCW** (access method, IOS, channel
program, `oscheck`), not seek and rotation. See "What this does not answer".

## Results

Rates are the median of 21 measurements, with minimum and maximum in
parentheses; `blocks/s` for the block operations, `fragments/s` for FR-rnd and
FW-rnd. R-trk is blocks/s read with one chain per track (BX 4 blocks of 4096
bytes, AX 3 blocks of k records). Raw lines: `data/frag1024/run-*/` and
`data/frag2048/run-*/` (`*SYSPRINT.txt`, lines starting `R `).

### 1 KB fragments (k = 4), 3350

Jobs JOB00051 (allocate, probe, fill, verify) and JOB00052 to JOB00054 (runs).

| op | B (control) | BX | A1 | A2 | AX |
|---|---|---|---|---|---|
| R-seq | 1340 (902-1738) | 2417 (1582-3431) | 340 (247-485) | 352 (250-466) | 2106 (1410-2728) |
| R-rnd | 1073 (880-2115) | 1949 (1345-2630) | 317 (238-494) | 348 (246-584) | 1398 (1023-2820) |
| R-hot | 1268 (927-1966) | 2602 (1859-3071) | 360 (233-429) | 365 (264-510) | 2343 (1477-3104) |
| R-trk | - | 6944 (4132-7993) | - | - | 3821 (2454-5307) |
| W-seq | 1190 (671-1625) | 1844 (1186-3582) | 321 (214-450) | 358 (242-456) | 1422 (980-2254) |
| W-rnd | 900 (479-1371) | 1191 (835-1761) | 287 (226-407) | 316 (256-395) | 861 (497-1138) |
| FR-rnd | 1320 (781-1777) | 2139 (1464-2812) | 1048 (688-1634) | 1238 (816-1559) | 1494 (1109-2048) |
| FW-rnd | 585 (433-751) | 782 (556-1095) | 836 (644-1066) | 817 (526-1104) | 1042 (797-1456) |

Rate relative to B, the format 1 control (median of the paired ratios, min-max):

| op | BX | A1 | A2 | AX |
|---|---|---|---|---|
| R-seq | 1.81 (1.12-2.78) | 0.26 (0.15-0.45) | 0.27 (0.17-0.44) | 1.58 (1.05-2.70) |
| R-rnd | 1.82 (1.12-2.73) | 0.29 (0.17-0.44) | 0.32 (0.22-0.47) | 1.29 (0.72-1.64) |
| R-hot | 1.95 (1.32-2.49) | 0.28 (0.20-0.35) | 0.29 (0.22-0.36) | 1.87 (1.30-2.25) |
| W-seq | 1.50 (0.91-2.70) | 0.26 (0.15-0.34) | 0.29 (0.20-0.46) | 1.20 (0.66-2.00) |
| W-rnd | 1.34 (0.94-1.81) | 0.35 (0.26-0.51) | 0.37 (0.23-0.65) | 1.02 (0.56-1.29) |
| FR-rnd | 1.68 (1.10-2.60) | 0.81 (0.39-1.36) | 0.87 (0.61-1.34) | 1.13 (0.70-1.77) |
| FW-rnd | 1.41 (1.09-1.91) | 1.40 (1.02-2.15) | 1.43 (1.04-1.76) | 1.82 (1.46-2.34) |

Rate relative to BX, same path with one record per block (median of the paired ratios, min-max):

| op | B | A1 | A2 | AX |
|---|---|---|---|---|
| R-seq | 0.55 (0.36-0.89) | 0.14 (0.10-0.21) | 0.15 (0.09-0.25) | 0.88 (0.54-1.45) |
| R-rnd | 0.55 (0.37-0.89) | 0.16 (0.13-0.25) | 0.18 (0.12-0.30) | 0.71 (0.44-1.31) |
| R-hot | 0.51 (0.40-0.76) | 0.14 (0.11-0.19) | 0.15 (0.13-0.20) | 0.96 (0.69-1.29) |
| R-trk | - | - | - | 0.61 (0.32-1.08) |
| W-seq | 0.67 (0.37-1.10) | 0.16 (0.13-0.25) | 0.19 (0.11-0.34) | 0.81 (0.49-1.09) |
| W-rnd | 0.75 (0.55-1.06) | 0.24 (0.21-0.33) | 0.27 (0.20-0.36) | 0.78 (0.49-1.11) |
| FR-rnd | 0.59 (0.39-0.91) | 0.53 (0.31-0.91) | 0.55 (0.33-0.94) | 0.71 (0.45-1.15) |
| FW-rnd | 0.71 (0.52-0.92) | 1.06 (0.70-1.39) | 1.05 (0.63-1.45) | 1.39 (0.92-1.77) |

### 2 KB fragments (k = 2), 3350

Jobs JOB00058 (allocate, probe, fill, verify) and JOB00059 to JOB00061 (runs).
The B data set is refilled with ids for 2 KB fragments; B's access is the same.

| op | B (control) | BX | A1 | A2 | AX |
|---|---|---|---|---|---|
| R-seq | 1452 (919-2206) | 2599 (1156-4111) | 714 (489-990) | 717 (521-1131) | 2649 (1498-3350) |
| R-rnd | 1270 (754-1833) | 2170 (1725-3503) | 730 (448-886) | 745 (456-1076) | 1771 (1314-2701) |
| R-hot | 1556 (959-1946) | 2538 (1485-3674) | 685 (482-925) | 735 (496-1060) | 2634 (1255-3326) |
| R-trk | - | 7920 (4183-11462) | - | - | 7192 (3750-10677) |
| W-seq | 1284 (787-1917) | 2281 (1319-3393) | 671 (417-1045) | 707 (489-1005) | 1744 (1124-2640) |
| W-rnd | 930 (638-1339) | 1272 (729-1921) | 532 (377-786) | 516 (355-743) | 978 (721-1562) |
| FR-rnd | 1182 (926-2119) | 2107 (1294-2809) | 1164 (841-1929) | 1078 (834-1653) | 1936 (1082-2542) |
| FW-rnd | 544 (370-857) | 796 (614-1160) | 868 (496-1314) | 721 (578-1472) | 968 (713-1617) |

Rate relative to B (median of the paired ratios, min-max):

| op | BX | A1 | A2 | AX |
|---|---|---|---|---|
| R-seq | 1.88 (1.11-3.69) | 0.54 (0.37-0.78) | 0.54 (0.41-0.79) | 1.83 (1.22-3.09) |
| R-rnd | 1.71 (1.21-2.45) | 0.52 (0.40-0.97) | 0.59 (0.45-0.91) | 1.47 (0.89-2.40) |
| R-hot | 1.88 (1.16-2.35) | 0.53 (0.30-0.95) | 0.49 (0.31-0.92) | 1.71 (0.78-2.38) |
| W-seq | 1.87 (1.12-3.53) | 0.53 (0.33-1.33) | 0.54 (0.38-1.28) | 1.44 (0.96-2.53) |
| W-rnd | 1.34 (0.98-1.59) | 0.59 (0.37-0.79) | 0.57 (0.38-0.87) | 1.15 (0.82-1.88) |
| FR-rnd | 1.60 (1.02-2.33) | 0.94 (0.67-1.36) | 0.91 (0.74-1.23) | 1.35 (1.00-2.10) |
| FW-rnd | 1.47 (1.11-2.17) | 1.53 (1.09-2.38) | 1.46 (0.99-2.58) | 1.95 (1.25-2.45) |

Rate relative to BX (median of the paired ratios, min-max):

| op | B | A1 | A2 | AX |
|---|---|---|---|---|
| R-seq | 0.53 (0.27-0.90) | 0.29 (0.17-0.42) | 0.31 (0.17-0.51) | 0.91 (0.65-1.91) |
| R-rnd | 0.58 (0.41-0.83) | 0.30 (0.24-0.42) | 0.34 (0.24-0.49) | 0.84 (0.61-1.22) |
| R-hot | 0.53 (0.43-0.86) | 0.27 (0.19-0.43) | 0.29 (0.16-0.41) | 0.95 (0.67-1.63) |
| R-trk | - | - | - | 0.93 (0.65-1.51) |
| W-seq | 0.53 (0.28-0.89) | 0.29 (0.17-0.47) | 0.31 (0.23-0.51) | 0.83 (0.55-1.24) |
| W-rnd | 0.74 (0.63-1.02) | 0.44 (0.33-0.76) | 0.42 (0.30-0.88) | 0.87 (0.65-1.53) |
| FR-rnd | 0.62 (0.43-0.98) | 0.61 (0.39-0.85) | 0.60 (0.39-0.81) | 0.90 (0.50-1.50) |
| FW-rnd | 0.68 (0.46-0.90) | 1.01 (0.70-1.46) | 1.00 (0.71-1.54) | 1.26 (0.85-2.15) |

### What the tables say

- **Chaining is what makes A usable, and only on `EXCP`.** A1 and A2 are 4 to
  7 times slower than BX for whole blocks with 1 KB records (k = 4 requests),
  2.3 to 3.4 times with 2 KB (k = 2). A2 (all k requests issued before the
  first CHECK) is within 0 to 11 % of A1 on the block operations: one device,
  one request at a time.
- **The cost of an I/O is per request and per CCW, not per byte.** FR-rnd of
  a 1 KB fragment in A1 (1048/s) is no faster than a whole block in B
  (1320/s). In AX the chain of 4 (1 KB) or 2 (2 KB) records reads a block at
  0.71 to 0.96 times the rate of the single-record request of BX.
- **Block writes in A cost more than block reads:** `WRITE DATA` cannot follow
  `WRITE DATA` in one chain, so every record gets its own `SEARCH ID`
  (AX W-seq 0.81 and 0.83 of BX against R-seq 0.88 and 0.91).
- **Fragment update is the one place A wins**, and it is moderate:
  AX against BX 1.39 (1 KB) and 1.26 (2 KB); A1 against B (both BDAM)
  1.40 and 1.53; the update in B is two requests, in A one.
- **Whole-track chains (R-trk)** read a multiple of the block rate of
  single-block requests: BX 2.9 and 3.0 times (6944 and 7920 blocks/s against
  2417 and 2599 of R-seq), AX 1.8 times at 1 KB (3821 against 2106) and 2.7
  times at 2 KB (7192 against 2649). With 1 KB records a 12-record chain is
  0.61 of the 4-record BX chain, with 2 KB records (8 records) 0.93. This is a property of the `EXCP` layer; it
  is open to B as well.

## Capacity and DASD geometry

Measured, not calculated: `PROBE` writes 5 tracks with BSAM until the extent is
full (end of extent abend `x37`) and divides. Each device type is its own job
with `UNIT` and a volume of that type (JOB00055 3350, JOB00056 3380,
JOB00057 3390; `data/probe-*/`). The container has no 3330.

| record size | 3350 | 3380 | 3390 |
|---|---|---|---|
| 512 | 27 | 46 | 49 |
| 1024 | 15 | 31 | 33 |
| 2048 | 8 | 18 | 21 |
| 4096 | 4 | 10 | 12 |
| 8192 | 2 | 5 | 6 |

With a block kept on one track (a chain does not leave the track), a track
holds `floor(n / k)` blocks of 4096 bytes. KB of block data per track, and
the loss against 4096-byte records:

| fragment size | 3350 | 3380 | 3390 |
|---|---|---|---|
| 4096 (B) | 16 KB | 40 KB | 48 KB |
| 2048 | 16 KB (0 %) | 36 KB (10 %) | 40 KB (17 %) |
| 1024 | 12 KB (25 %) | 28 KB (30 %) | 32 KB (33 %) |
| 512 | 12 KB (25 %) | 20 KB (50 %) | 24 KB (50 %) |

Example, 3350 at 1 KB: 15 records of 1 KB fit on a track against 4 of 4 KB
(16 KB), so 15 KB survive the gap and count field every record carries; of
the 15, 12 hold whole blocks and 3 stay unused. A layout that lets a block
cross a track would keep those 3 records but gives up the single chain per
block.

## I/O counts, checked against the system's accounting

Per measurement of M = 1000 operations the number of device requests follows
from the access path: R-seq, R-rnd, R-hot, W-seq and W-rnd take 1000 requests
(B, BX, AX) or k x 1000 (A1, A2); FR-rnd 1000; FW-rnd 2000 (B, BX) or 1000
(A1, A2, AX); R-trk 250 (BX) or 1000 / bpt (AX: 333 at 1 KB, 250 at 2 KB). A
job is 7 repetitions plus `VERIFY` (B 20000, BX 20000, A1, A2 and AX
k x 20000, k x 20000 and 20000). That adds up to 153750 requests for the B data
set and 539331 (1 KB) or 318750 (2 KB) for the A data set, and the job
accounting ("I/O COUNT" by DD in `*JESYSMSG.txt`) reports exactly these
numbers for every one of the six run jobs. One chain of four records counts
as one request.

## What this does not answer

- **Real device timing.** The runs show no sign of seek or rotational delay
  (the guest is CPU bound, 71 to 76 %; I did not look for a device timing
  option of Hercules). On a real 3350 or 3390 a separate request
  for the next record usually costs a revolution; that would make A1 and A2
  worse than measured and B's read-modify-write (a read, then a write to the
  same record) worse as well. It was not measured and is not part of the
  numbers above.
- **Block cache and real access mix.** Whether a block buffer in UFSD makes
  the read half of B's fragment update disappear, and how often UFS1 writes
  fragments at all (file tails, small directories), depends on the allocator and
  is a question for part 3 and the design, not for this measurement.
- **3380 and 3390 throughput.** Only their capacity was measured; the runs
  are on the 3350.
- **Two or more CPUs.** One emulated CPU. Parallel I/O from several
  address spaces was not measured.
- **512-byte and 8 KB records**, and block sizes other than 4096: capacity
  only (table above).
- **A host without other work.** The noise paragraph applies; a quiet host
  would change the absolute rates, and probably the spread, not the order of
  the variants.
- **Fragment writes in A beyond one record at a time** (a tail fragment
  extended by two records) were not timed; they lie between FW-rnd and W-seq.

## Repeating the measurement

All commands from `internals/spike-ufs1/q1-bdam/` of a checkout of this branch.
Needs `mbt` 3 with cc370 1.6.x, Docker, the `mvsce-target` script and python3.
The numbers above were measured with the libc370 version pinned in this
directory's `mbt.toml` (2.24.1). `analyze.py` accepts only directories below
the working directory.

```sh
eval "$(mvsce-target up NAME)"                  # local, no --host
docker update --cpu-shares 4096 mvsce-NAME      # optional, see Method
mbt build
mbt deploy --target env --reallocate            # BDAMBNCH.DEV.LINKLIB in the container

# capacity of a device type (probe.jcl.in, one job per type)
scripts/mkjobs.sh probe 3350 WORK00 > probe.jcl
scripts/runjob.sh probe.jcl out/probe-3350

# data sets: BLOCKS FRAG records-per-track(4096) records-per-track(FRAG) UNIT VOL
scripts/mkjobs.sh setup 20000 1024 4 15 3350 WORK00 > setup.jcl
scripts/measure.sh NAME setup.jcl out/setup

# measurement: OUTDIR FRAG NB NA BLOCKS M REPS SEEDS...
scripts/campaign.sh NAME out/c1024 1024 4 15 20000 1000 7 1 2 3

python3 scripts/analyze.py out/c1024/run-*         # plain
python3 scripts/analyze.py --md out/c1024/run-*    # markdown tables
mvsce-target down NAME; mvsce-target list
```

`mkjobs.sh` fills `jcl/*.jcl.in`. `runjob.sh` refuses any address that is not
loopback. The JCL of the jobs reported here is in `data/jcl/`
(`*.jcl.txt`). For 2 KB fragments call `setup` with `2048 4 8` and the
campaign with `2048 4 8`.

The program `src/bdambnch.c` is documented at its head: the statements `PROBE`,
`FILL`, `VERIFY` and `RUN`, the block layout, and the output lines.

## Files

| path | content |
|---|---|
| `src/bdambnch.c`, `mbt.toml` | the benchmark (spike code, own mbt project; nothing links it into UFSD) |
| `jcl/*.jcl.in` | job templates |
| `scripts/` | `mkjobs.sh`, `runjob.sh`, `measure.sh`, `campaign.sh`, `analyze.py` |
| `data/frag1024/`, `data/frag2048/` | per job: `SYSPRINT` (the measurement lines), `SYSIN`, job log and system messages (CPU time, I/O counts), `host-before/after.txt` (load average, container CPU shares, Hercules cckd statistics) |
| `data/probe-3350/`, `-3380/`, `-3390/` | the capacity probes |
| `data/jcl/` | the submitted JCL |

Jobs run before the ones listed (JOB00035 to JOB00050) were pilots of the
program (a missing region, a JCL error, a first chained-write attempt) and are
not used.
