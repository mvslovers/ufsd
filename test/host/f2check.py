#!/usr/bin/env python3
"""Let fsck_ffs judge the images TSTUFSCK damages and UFSFSCK repairs (#238).

usage: python3 -I f2check.py DIR

DIR holds what TSTUFSCK wrote with UFSCK_DUMP=DIR: for every kind of damage
NN-name-damaged.img (before) and NN-name-repaired.img (after UFSFSCK's REPAIR),
each with a .found file next to it: one line "kind K N" for every kind of
finding UFSFSCK made (K as UFSFSCK_K_* in include/ufsfsck.h) and "left N", the
findings the repair did not repair.

Two checks:

  1. a damaged image: the classes of findings fsck_ffs -n reports are the
     classes UFSFSCK reports ("same as fsck_ffs -n", plan-2.0, step B). The
     classes are the ones fsck_ffs has messages for; the table EXCEPTIONS
     lists the images where the two differ on purpose, and why.
  2. a repaired image with nothing left (left 0): fsck_ffs -n -f is clean.

fsck_ffs comes from FSCK_CMD (a command that takes the fsck_ffs arguments and a
path) or from the Docker image FSCK_IMAGE (default ufsd-utils-tools; see
test/host/f2fsck.sh). Exit code 0 when everything agrees, 1 when not, 2 when
the setup failed.
"""
import os
import re
import subprocess
import sys

# the findings of UFSFSCK, by kind number (include/ufsfsck.h), as classes
KIND = {
    0: 'header', 1: 'bitmap', 2: 'bitmap', 3: 'bitmap', 4: 'bitmap',
    5: 'groupsum', 6: 'type', 7: 'partial', 8: 'bad', 9: 'blkcount',
    10: 'size', 11: 'dirsize', 12: 'dup', 13: 'nlink', 14: 'lost',
    15: 'entry', 16: 'chunk', 17: 'sbsum', 18: 'sbsum',
}

# the messages of fsck_ffs, as the same classes
MSG = [
    (r'BLK\(S\) MISSING IN BIT MAPS', 'bitmap'),
    (r'SUMMARY INFORMATION BAD', 'groupsum'),
    (r'FREE BLK COUNT\(S\) WRONG IN SUPERBLK', 'sbsum'),
    (r'LINK COUNT', 'nlink'),
    (r'UNREF (FILE|DIR)', 'lost'),
    (r'^\d+ DUP I=', 'dup'),
    (r'^\d+ BAD I=', 'bad'),
    (r'INCORRECT BLOCK COUNT', 'blkcount'),
    (r'POSSIBLE FILE SIZE ERROR', 'size'),
    (r'UNKNOWN FILE TYPE', 'type'),
    (r'PARTIALLY ALLOCATED INODE', 'partial'),
    (r'^UNALLOCATED', 'entry'),
    (r'DIRECTORY CORRUPTED|BAD INODE NUMBER', 'chunk'),
]

# image name -> (classes only fsck_ffs reports, classes only UFSFSCK reports,
# why). The name is the part of the file name between the number and
# -damaged.
EXCEPTIONS = {
    'group-header': (None, None,
        'fsck_ffs -n ends with a segmentation fault on a group block with a '
        'wrong magic number (exit 139): nothing to compare'),
    'unknown-type': ({'bitmap', 'groupsum', 'sbsum'}, set(),
        'fsck_ffs clears an inode of a type it does not know and so frees its '
        'blocks; UFSFSCK keeps them claimed, a damaged mode must not free data'),
    'size-before-blocks': ({'bitmap', 'blkcount', 'groupsum', 'sbsum'}, {'size'},
        'fsck_ffs counts and keeps only the blocks inside the size and so '
        'frees the rest in its own picture; UFSFSCK keeps every block the '
        'inode points to and reports the size that ends before them'),
    'pointer-outside': ({'sbsum', 'groupsum'}, {'blkcount'},
        'fsck_ffs drops the bad pointer from the count and frees the block it '
        'pointed to in its own picture; UFSFSCK reports the count against the '
        'inode, and keeps the block allocated'),
    'lost-directory': (set(), {'nlink'},
        'fsck_ffs reconnects a directory nobody names and then counts links; '
        'UFSFSCK does not reconnect directories, so its link count shows'),
}


def fsck(path):
    d, f = os.path.split(path)
    cmd = os.environ.get('FSCK_CMD')
    if cmd:
        argv = cmd.split() + ['-n', '-f', path]
    else:
        img = os.environ.get('FSCK_IMAGE', 'ufsd-utils-tools')
        argv = ['docker', 'run', '--rm', '-v', d + ':/img', img, 'fsck_ffs',
                '-n', '-f', '/img/' + f]
    r = subprocess.run(argv, stdout=subprocess.PIPE, stderr=subprocess.STDOUT,
                       text=True, errors='replace')
    return r.returncode, r.stdout


def classes_of(text):
    out = set()
    for line in text.splitlines():
        for rx, cls in MSG:
            if re.search(rx, line):
                out.add(cls)
    return out


def found_of(path):
    kinds, left = set(), None
    with open(path) as fh:
        for line in fh:
            w = line.split()
            if w and w[0] == 'kind':
                kinds.add(KIND[int(w[1])])
            elif w and w[0] == 'left':
                left = int(w[1])
    return kinds, left


def main():
    if len(sys.argv) != 2:
        print(__doc__)
        return 2
    d = os.path.abspath(sys.argv[1])
    names = sorted(f for f in os.listdir(d) if f.endswith('-damaged.img'))
    if not names:
        print('f2check: no images in', d)
        return 2
    bad = 0
    print('%-28s %-30s %s' % ('damage', 'fsck_ffs -n', 'UFSFSCK'))
    for f in names:
        name = re.match(r'\d+-(.*)-damaged\.img$', f).group(1)
        rc, text = fsck(os.path.join(d, f))
        theirs = classes_of(text)
        ours, _ = found_of(os.path.join(d, f[:-4] + '.found'))
        only_f, only_u, why = EXCEPTIONS.get(name, (set(), set(), ''))
        if only_f is None:
            print('%-28s %-30s %s' % (name, 'exit %d' % rc,
                                      ','.join(sorted(ours))))
            print('%-28s   (%s)' % ('', why))
            continue
        ok = (theirs - only_f) == (ours - only_u) and only_f <= theirs \
            and only_u <= ours
        print('%-28s %-30s %s%s' % (name, ','.join(sorted(theirs)),
                                    ','.join(sorted(ours)),
                                    '' if ok else '   <-- DIFFERENT'))
        if why and ok:
            print('%-28s   (%s)' % ('', why))
        if not ok:
            bad += 1

    print()
    for f in sorted(x for x in os.listdir(d) if x.endswith('-repaired.img')):
        _, left = found_of(os.path.join(d, f[:-4] + '.found'))
        if left != 0:
            continue
        rc, text = fsck(os.path.join(d, f))
        msgs = [l for l in text.splitlines()
                if l.strip() and not l.startswith('** ')
                and 'is not a character device' not in l
                and not l.startswith('CONTINUE')
                and not re.match(r'^\d+ files, ', l)]
        if rc != 0 or msgs:
            bad += 1
            print('NOT CLEAN after UFSFSCK REPAIR: %s (exit %d)' % (f, rc))
            for l in msgs[:6]:
                print('   ', l)
        else:
            print('clean: %s' % f)
    print()
    print('%d difference(s)' % bad)
    return 1 if bad else 0


sys.exit(main())
