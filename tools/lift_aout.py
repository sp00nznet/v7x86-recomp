#!/usr/bin/env python3
"""Lift one V7/x86 a.out (0407/0410) to C with pcrecomp's lift32.

The a.out is read as data and never run. Functions are found by recursive
descent from the entry point (direct calls, code addresses held in
instructions and in the data segment, jump tables), plus any seeds a previous
run recorded (work/seeds/<sha1>.txt: addresses lifted code reached with no
lifted function).

    py -3 tools/lift_aout.py AOUT OUTDIR
"""
import os
import struct
import sys

PC = os.environ.get('PCRECOMP') or os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'pcrecomp-v7')
sys.path.insert(0, os.path.join(PC, 'tools', 'lift'))

from capstone import Cs, CS_ARCH_X86, CS_MODE_32           # noqa: E402
from capstone.x86 import X86_OP_IMM                        # noqa: E402
from generate import linear_disassemble_function, lift_function_linear, true_extent, decode, find_splits  # noqa: E402
from lift32 import Lifter                                  # noqa: E402

WORK = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'work')


def load(data):
    """(image, tsize, entry, bss_end): text at 0, data at the next 4 KB page
    for 0410 or straight after the text for 0407 (getxfile in sys1.c)."""
    mag, ts, ds, bs, ss, entry = struct.unpack_from('<6I', data, 0)
    if mag not in (0o407, 0o410):
        raise ValueError('not a V7/x86 a.out (magic %o)' % mag)
    text, dat = data[32:32 + ts], data[32 + ts:32 + ts + ds]
    dbase = (ts + 0xFFF) & ~0xFFF if mag == 0o410 else ts
    img = bytearray(dbase + ds)
    img[0:ts] = text
    img[dbase:dbase + ds] = dat
    return bytes(img), ts, entry, dbase + ds + bs


def discover(md, img, ts, entry, seeds):
    entries, work, funcs = set(), [entry] + list(seeds), {}
    for d in range(((ts + 0xFFF) & ~0xFFF), len(img) - 3, 4):   # code pointers in data
        v = struct.unpack_from('<I', img, d)[0]
        if 0 < v < ts and v % 16 == 0:
            work.append(v)
    while work:
        a = work.pop()
        if a in entries or not (0 <= a < ts):
            continue
        entries.add(a)
    changed = True
    while changed:
        changed = False
        for a in sorted(entries):
            if a in funcs:
                continue
            reached, called = set(), set()
            end, _ = true_extent(md, img, 0, a, ts, entries, reached=reached, called=called)
            funcs[a] = (end, reached)
            new = {t for t in called if 0 <= t < ts}
            for va in reached:
                for ins in decode(md, img[va:va + 16], va):
                    for op in ins.operands:
                        if op.type == X86_OP_IMM and ins.mnemonic in ('push', 'mov') and 0 < (op.imm & 0xFFFFFFFF) < ts \
                                and ((op.imm % 16 == 0) or img[(op.imm & 0xFFFFFFFF) - 1] in (0xC3, 0x00)):
                            new.add(op.imm & 0xFFFFFFFF)
                    # A branch out of the body (into code another entry cut
                    # off, such as a switch arm's tail) lifts as a tail call:
                    # it needs an entry of its own.
                    if ins.mnemonic.startswith('j') and ins.operands and ins.operands[0].type == X86_OP_IMM:
                        t = ins.operands[0].imm & 0xFFFFFFFF
                        if 0 <= t < ts and t not in reached:
                            new.add(t)
                    # `mov ebx, table; jmp cswitch`: the compiler's switch
                    # helper (as in cat at 0xE10) jumps to an arm from a table
                    # of {default, n, n x (value, label)} in data. Each arm
                    # is lifted as an entry; the helper's `jmp` reaches it as
                    # a tail call on the same guest frame.
                    # ponytail: a loop through a switch nests a host frame per
                    # pass; lift arms into their parent body if that matters.
                    if ins.mnemonic == 'mov' and ins.op_str.startswith('ebx, 0x'):
                        t = ins.operands[1].imm & 0xFFFFFFFF
                        if 0 < t < len(img) - 12:   # tables sit in data, or in text (OMAGIC)
                            # {default, n, (value, label) x n} for a sparse
                            # switch, {default, low, high - low, label x (high - low + 1)} for a dense one; the
                            # helper says which, and extra entries cost nothing
                            dflt, n, n2 = struct.unpack_from('<3I', img, t)
                            for arms in ([dflt] + [struct.unpack_from('<I', img, t + 12 + 4 * k)[0] for k in range(n2 + 1)]
                                         if n2 < 512 and t + 16 + 4 * n2 <= len(img) else [],
                                         [dflt] + [struct.unpack_from('<I', img, t + 12 + 8 * k)[0] for k in range(n)]
                                         if n < 512 and t + 8 + 8 * n <= len(img) else []):
                                if arms and all(0 < x < ts for x in arms):
                                    new.update(arms)    # both forms when both read as code
                    break
            if new - entries:
                entries |= new
                changed = True
    # Entries that are really the middle of the body before them (a loop
    # head or branch target taken for a start): walk the bodies again
    # without them, so the loop stays in one function; they stay dispatchable.
    splits = find_splits(md, img, 0, ts, entries)
    if splits:
        real = entries - splits
        for a in sorted(funcs):
            reached = set()
            end, _ = true_extent(md, img, 0, a, ts, real, reached=reached)
            funcs[a] = (end, reached)
    return funcs


def fnv64(data):
    h = 0xCBF29CE484222325
    for b in data:
        h = ((h ^ b) * 0x100000001B3) & 0xFFFFFFFFFFFFFFFF
    return '%016x' % h


# libc's setjmp and longjmp (usr/src/libc/gen/setjmp.s), by their first bytes:
# a call to either is wrapped so a host setjmp sits in the caller's frame.
SETJMP = bytes.fromhex('8b5424048b0c24890a896204')
LONGJMP = bytes.fromhex('8b5424048b4424088b5a14')


def main():
    aout, out = sys.argv[1], sys.argv[2]
    data = open(aout, 'rb').read()
    sha = fnv64(data)
    img, ts, entry, brk = load(data)
    seedf = os.path.join(WORK, 'seeds', sha + '.txt')
    seeds = [int(l, 16) for l in open(seedf)] if os.path.exists(seedf) else []
    md = Cs(CS_ARCH_X86, CS_MODE_32)
    md.detail = True
    # fork's `int $0x30; jmp 1f; jnc 2f`: the parent resumes at the jnc
    forks = [i for i in range(ts - 3) if img[i:i + 3] == bytes((0xCD, 0x30, 0xEB))]
    funcs = discover(md, img, ts, entry, seeds + [i + 4 for i in forks])
    macros = {a: m for a in funcs for pat, m in ((SETJMP, 'V7_SETJMP'), (LONGJMP, 'V7_LONGJMP'))
              if img[a:a + len(pat)] == pat}
    lifter = Lifter(lifted=set(funcs), dos=True, precise_carry=True, precise_sbb=True, int_skip=forks, call_macros=macros)
    os.makedirs(out, exist_ok=True)
    errors = 0
    with open(os.path.join(out, 'lifted.c'), 'w', newline='\n') as f:
        f.write('/* AUTO-GENERATED from %s (fnv64 %s): never distribute */\n'
                '#define RECOMP_GENERATED_CODE\n#include "recomp_types.h"\n#include "v7.h"\n#include <math.h>\n#include <string.h>\n'
                % (os.path.basename(aout), sha))
        for a in sorted(funcs):
            f.write('void sub_%08X(void);\n' % a)
        for a in sorted(funcs):
            end, reached = funcs[a]
            name = 'sub_%08X' % a
            try:
                insns, leaders = linear_disassemble_function(md, img, 0, a, end, reached=reached)
                lifter.int_labels = set(leaders) & {i.address for i in insns}
                f.write(lift_function_linear(lifter, name, insns, leaders, a) + '\n')
            except Exception as e:                      # noqa: BLE001 -- counted, reported at run time
                errors += 1
                f.write('/* ERROR %s: %s */\nvoid %s(void) { v7_unlifted(0x%08Xu); }\n' % (name, e, name, a))
        f.write('const recomp_dispatch_entry_t recomp_dispatch_table[] = {\n')
        f.write(''.join('    { 0x%08Xu, sub_%08X },\n' % (a, a) for a in sorted(funcs)))
        f.write('};\nconst uint32_t recomp_dispatch_count = %d;\n' % len(funcs))
        f.write('const uint32_t v7_entry = 0x%08Xu, v7_brk = 0x%08Xu, v7_image_size = %du;\n' % (entry, brk, len(img)))
        f.write('const char v7_sha1[] = "%s";\nconst unsigned char v7_image[] = {\n' % sha)
        for i in range(0, len(img), 32):
            f.write(','.join(str(b) for b in img[i:i + 32]) + ',\n')
        f.write('};\n')
    print('%s: %d functions, %d errors, key %s' % (os.path.basename(aout), len(funcs), errors, sha))


if __name__ == '__main__':
    main()
