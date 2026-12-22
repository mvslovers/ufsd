# f2cmp.py MANIFEST LISTING PREFIX...
#
# Compares what TSTUFSLS printed for each mount point (PREFIX, e.g. /F2A) with
# the manifest test/host/data/mkufs1img.sh wrote from the host tree.  Every
# object of the manifest must be listed once with the same type, permission
# bits, owner, group, size and crc32, and nothing else may be listed.
#
# The listing is line oriented, and the spool wraps a line at 133 characters:
# a line that is not a record, a message or a heading continues the one before.
# A link line is "path -> target"; its crc32 is that of the target text.
import sys, zlib

man = {}
for line in open(sys.argv[1]):
    t, mode, uid, gid, size, crc, path = line.split()
    man[path] = (t, mode, uid, gid, size, crc)

recs, cur = [], None
for raw in open(sys.argv[2], errors='replace'):
    line = raw.rstrip('\r\n')
    if line.startswith('LS '):
        cur = [line]
        recs.append(cur)
    elif line.startswith(('  ', '---', '===', 'TSTUFSLS', 'MP ')) or not line.strip():
        cur = None
    elif cur is not None:
        cur[0] += line

bad = 0
for prefix in sys.argv[3:]:
    seen = {}
    for (rec,) in recs:
        f = rec.split(' ', 7)
        if len(f) < 8 or not f[7].startswith(prefix + '/'):
            continue
        t, mode, uid, gid, size, crc, rest = f[1], f[2], f[3], f[4], f[5], f[6], f[7]
        if t == 'l':
            path, target = rest.split(' -> ', 1)
            crc = '%08x' % (zlib.crc32(target.encode('ascii')) & 0xffffffff)
        else:
            path = rest
        rel = path[len(prefix) + 1:]
        if rel in seen:
            print('%s: listed twice: %s' % (prefix, rel)); bad += 1
        seen[rel] = (t, mode, uid, gid, size, crc)
    for rel, want in man.items():
        got = seen.get(rel)
        if got is None:
            print('%s: missing: %s' % (prefix, rel)); bad += 1
        elif got != want:
            print('%s: differs: %s\n   want %s\n   got  %s' % (prefix, rel, want, got)); bad += 1
    for rel in seen:
        if rel not in man:
            print('%s: not in the manifest: %s' % (prefix, rel)); bad += 1
    print('%s: %d objects listed, %d in the manifest' % (prefix, len(seen), len(man)))
sys.exit(1 if bad else 0)
