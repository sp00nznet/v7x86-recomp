#!/usr/bin/env python3
"""Gate B: rebuild V7 commands with the lifted cc, by the distribution's own
recipe (usr/src/cmd/cmake: `cc -n -s -O x.c -o x`), and compare each with
the binary it installed. Writes the V7 shell script to run:

    py -3 tools/selfhost.py | tr -d '\r' > work/selfhost.sh
    tools/v7 /bin/sh < work/selfhost.sh      (via tools/capture.sh to lift as needed)
"""
import os
import re

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'work', 'root')
print('mkdir /tmp/sh.b 2>/dev/null; cd /usr/src/cmd')
for line in open(os.path.join(ROOT, 'usr', 'src', 'cmd', 'cmake')):
    m = re.match(r'\t(\w+)\)\tcc -n -s -O (\w+)\.c -o (\w+)(?: ;;|; D=(\S+) ;;)\s*$', line)
    if not m or not (m.group(1) == m.group(2) == m.group(3)):
        continue
    p, d = m.group(1), m.group(4) or '/bin'
    if not os.path.exists(os.path.join(ROOT, d.lstrip('/'), p)):
        continue
    print('cc -n -s -O %s.c -o /tmp/sh.b/%s >/dev/null 2>&1; if cmp -s /tmp/sh.b/%s %s/%s; then echo "same %s"; else echo "DIFF %s"; fi'
          % (p, p, p, d, p, p, p))
