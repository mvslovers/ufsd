#!/usr/bin/env python3
"""Compare the tree Linux saw (the VM's serial output) with the model manifest.

usage: python3 -I compare.py MODEL.manifest VM.txt

Every path of the model must exist in the mount with the same type, mode, link
count, size and content hash (files) or link target, and the mount must show no
path that the model does not have. Names are compared as bytes.
Exit code 0 = identical, 1 = differences, 2 = the VM output is unusable.
"""
import sys


def load_model(path):
    tree = {}
    with open(path, 'rb') as fh:
        for line in fh.read().split(b'\n'):
            if not line:
                continue
            p, typ, mode, nlink, size, rest = line.rsplit(b'|', 5)
            # the path may in principle contain '|': rsplit keeps it whole
            tree[p] = (typ, mode, nlink, size, rest)
    return tree


def load_vm(path):
    data = open(path, 'rb').read().replace(b'\r\n', b'\n')
    if b'== TREE BEGIN' not in data or b'== TREE END' not in data:
        return None
    body = data.split(b'== TREE BEGIN\n', 1)[1].split(b'== TREE END', 1)[0]
    secs = {'dirs': [], 'files': [], 'sums': [], 'links': []}
    cur = 'dirs'
    for line in body.split(b'\n'):
        if line == b'== SUMS':
            cur = 'sums'
            continue
        if line == b'== LINKS':
            cur = 'links'
            continue
        if not line:
            continue
        if cur == 'dirs' and line.startswith(b'f|'):
            cur = 'files'
        secs[cur].append(line)
    tree = {}
    pre = b'/mnt'
    for line in secs['dirs']:
        typ, mode, nlink, size, rest, p = line.split(b'|', 5)
        tree[p[len(pre):]] = (b'd', mode, nlink, b'-', b'-')
    sums = {}
    for line in secs['sums']:
        h, p = line.split(b'|', 1)
        sums[p] = h
    for line in secs['files']:
        typ, mode, nlink, size, p = line.split(b'|', 4)
        tree[p[len(pre):]] = (b'f', mode, nlink, size, sums.get(p, b'?'))
    for line in secs['links']:
        typ, mode, nlink, size, target, p = line.split(b'|', 5)
        tree[p[len(pre):]] = (b'l', mode, nlink, size, target)
    return tree


def main():
    model = load_model(sys.argv[1])
    vm = load_vm(sys.argv[2])
    if vm is None:
        print('the VM output has no tree (mount failed?)')
        return 2
    bad = 0
    for p in sorted(set(model) | set(vm)):
        a, b = model.get(p), vm.get(p)
        if a is None:
            print('only in the mount: %r %r' % (p, b))
            bad += 1
        elif b is None:
            print('missing in the mount: %r %r' % (p, a))
            bad += 1
        elif a != b:
            print('differs: %r\n   model %r\n   mount %r' % (p, a, b))
            bad += 1
        if bad > 30:
            print('...')
            break
    kinds = {}
    for v in model.values():
        kinds[v[0]] = kinds.get(v[0], 0) + 1
    print('model: %d paths (%s); mount: %d paths; differences: %d' % (
        len(model), ', '.join('%d %s' % (n, t.decode()) for t, n in sorted(kinds.items())),
        len(vm), bad))
    return 1 if bad else 0


sys.exit(main())
