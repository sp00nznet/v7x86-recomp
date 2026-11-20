#!/usr/bin/env python3
"""Lift every a.out in the V7 root (work/root) to work/gen/<path with _ for />.

    py -3 tools/lift_all.py [path-in-root ...]
    py -3 tools/lift_all.py --seeded     # only those a run left seeds for
"""
import os
import subprocess
import sys
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.join(HERE, '..', 'work', 'root')
GEN = os.path.join(HERE, '..', 'work', 'gen')


def aouts():
    for d, _, fs in os.walk(ROOT):
        for f in fs:
            p = os.path.join(d, f)
            try:
                with open(p, 'rb') as h:
                    m = h.read(2)
            except OSError:
                continue
            if m in (b'\x07\x01', b'\x08\x01') and os.path.getsize(p) > 32:
                yield os.path.relpath(p, ROOT).replace(os.sep, '/')


def lift(rel):
    out = os.path.join(GEN, rel.replace('/', '_'))
    r = subprocess.run([sys.executable, os.path.join(HERE, 'lift_aout.py'), os.path.join(ROOT, rel), out],
                       capture_output=True, text=True)
    return (r.stdout + r.stderr).strip().splitlines()[-1] if (r.stdout + r.stderr).strip() else rel


if __name__ == '__main__':
    if sys.argv[1:] == ['--seeded']:
        sys.path.insert(0, HERE)
        from lift_aout import fnv64
        seeds = os.path.join(HERE, '..', 'work', 'seeds')
        have = {f[:-4] for f in os.listdir(seeds)} if os.path.isdir(seeds) else set()
        todo = [a for a in sorted(aouts()) if fnv64(open(os.path.join(ROOT, a), 'rb').read()) in have
                and os.path.getmtime(os.path.join(seeds, fnv64(open(os.path.join(ROOT, a), 'rb').read()) + '.txt'))
                > os.path.getmtime(os.path.join(GEN, a.replace('/', '_'), 'lifted.c'))]
    else:
        todo = [a.lstrip('/') for a in sys.argv[1:]] or sorted(aouts())
    with ThreadPoolExecutor(os.cpu_count()) as ex:
        for rel, line in zip(todo, ex.map(lift, todo)):
            print('%-28s %s' % (rel, line))
