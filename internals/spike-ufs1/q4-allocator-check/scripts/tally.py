#!/usr/bin/env python3
"""One line per run under ../raw/: what the harness, fsck_ffs and the mount said.

usage: python3 -I tally.py [RAWDIR]

"messages" counts the lines of fsck_ffs output that are not the usual banner
(the exit code alone does not tell: some findings are reported with exit 0).
"clean" means exit 0 and no message. A run counts as "stable" when fsck_ffs -y
did not change the image (same SHA-256 before and after both runs).
"""
import glob, os, re, sys

STD = [r'^$', r'.* is not a character device$', r'^CONTINUE\? yes$', r'^\*\* .*',
       r'^\d+ files, \d+ used, \d+ free \(\d+ frags, \d+ blocks, [\d.]+% fragmentation\)$',
       r'^exit \d+$']


def messages(path):
    if not os.path.exists(path):
        return None
    lines = open(path, errors='replace').read().split('\n')
    return [l for l in lines if not any(re.match(p, l) for p in STD)]


def exitcode(path):
    try:
        return open(path).read().strip().split('\n')[-1].replace('exit ', '')
    except OSError:
        return '-'


def main():
    raw = sys.argv[1] if len(sys.argv) > 1 else os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'raw')
    print('%-28s %-8s %-13s %-9s %-14s %s' % ('run', 'harness', 'fsck -n', 'fsck -y', 'snapshots', 'mount'))
    key = lambda p: [int(t) if t.isdigit() else t for t in re.split(r'(\d+)', p)]
    for d in sorted(glob.glob(os.path.join(raw, '*/')), key=key):
        name = os.path.basename(d.rstrip('/'))
        if name == 'controls' or not os.path.exists(d + 'args.txt'):
            continue
        hexit = [l for l in open(d + 'args.txt').read().split('\n') if l.startswith('harness exit')]
        hexit = hexit[0].split(': ')[1] if hexit else '-'
        m = messages(d + 'fsck-n.txt')
        fn = '-' if m is None else ('clean' if not m and exitcode(d + 'fsck-n.txt') == '0' else
                                    'exit %s, %d msg' % (exitcode(d + 'fsck-n.txt'), len(m)))
        stable = '-'
        try:
            shas = [l.split()[0] for l in open(d + 'sha-fsck.txt')]
            stable = 'stable' if len(set(shas)) == 1 and not messages(d + 'fsck-y1.txt') and not messages(d + 'fsck-y2.txt') else 'CHANGED'
        except OSError:
            pass
        snaps = sorted(glob.glob(d + 'snap-*.fsck'))
        bad = [s for s in snaps if messages(s) or exitcode(s) != '0']
        sn = '%d/%d clean' % (len(snaps) - len(bad), len(snaps)) if snaps else '-'
        mount = '-'
        if os.path.exists(d + 'compare.txt'):
            c = open(d + 'compare.txt').read().strip().split('\n')
            mount = re.sub(r'^model: (\d+) paths.*differences: (\d+)$', r'\1 paths, \2 differences', c[-2] if len(c) > 1 else c[-1])
        print('%-28s %-8s %-13s %-9s %-14s %s' % (name, hexit, fn, stable, sn, mount))


main()
