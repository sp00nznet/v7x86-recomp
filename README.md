# v7x86 — Seventh Edition Unix, statically recompiled

Seventh Edition Unix (Bell Labs, 1979) was written by Ken Thompson, Dennis
Ritchie and their colleagues at Bell Telephone Laboratories. Robert Nordier
ported it to the PC as V7/x86 (2007). This project takes the programs on the
V7/x86 distribution, translates their i386 machine code to C ahead of time
with [pcrecomp](../pcrecomp) (branch `v7x86`), and runs them as ordinary host
programs. Nothing executes or interprets guest code at run time; there is no
emulator.

Because the full source of Seventh Edition is available under Caldera's 2002
licence, every lifted program can be checked against the source it was
built from. That is the point: a correctness test for the lifter.

## Approach

Userland only, against a host-side system-call layer, as the NT lifts did:

    a.out (0410/0407, text at 0)  --tools/lift_aout.py-->  C  --gcc-->  host program
    int $0x30 in libc's stubs     --runtime/v7.c-->       POSIX calls

- **Lift** (`tools/lift_aout.py`): reads an a.out as data, finds functions by
  recursive descent (calls, code addresses in code and data, the compiler's
  switch tables), and lifts them with pcrecomp's `lift32` in DOS mode, so
  `int $0x30` becomes a host call. Addresses lifted code reaches with no
  function are recorded as seeds for the next lift (`tools/capture.sh`).
- **Kernel interface** (`runtime/v7.c`): each V7 process is a host process
  with a private 4 MB address space laid out as `getxfile`/`exece` in
  `usr/sys/sys/sys1.c` leave it. System calls are read the way `trap.c` reads
  them and answered in eax/edx/CF. fork is the host's fork (the parent
  resumes 2 bytes on, as V7's does); exec runs the lift of the target a.out,
  found by content hash; directories read as 16-byte V7 entries; stat answers
  in V7's layout; signals are delivered at system-call return, as `psig` does.
- **Files**: the distribution's root tree, unpacked into `work/root`.

Lifting the kernel as well (the TempleOS route) was considered; userland
reaches a working shell much sooner, and the system-call boundary is small
and documented by the kernel source itself.

## Status

- `tools/v7 /bin/sh` gives the V7 `#` prompt in a terminal; scripts,
  pipelines, here documents, `cd`/`pwd` work. `ls -l`, `cat`, `ed`, `date`,
  `who`, `cal`, `sed` and the rest of /bin run as lifted code.
- `cc` works end to end: the lifted driver runs the lifted cpp, ACK C front
  end, optimiser, code generator, `as` and `ld`.
- **Gate A** (`tools/gate.sh`): 36 cases over 18 programs, lifted
  distribution binary vs. the same V7 source compiled on the host: 34 pass,
  2 skipped where the host build of the V7 source faults (V7 code that
  writes string constants or reads past them).
- **Gate B** (`tools/selfhost.py`): every single-file command in
  `usr/src/cmd/cmake` rebuilt with the lifted `cc -n -s -O` by the
  distribution's own recipe and compared with the installed binary:
  **113 of 113 byte-identical**. The whole lifted toolchain has to be right
  for that.

Left to do: a program built at run time (`cc` output) runs only after it is
lifted (`v7: ./a.out has not been lifted`, recorded in work/missing.txt);
`init`/`getty`/`login` (one user, root, here); raw tty modes (`stty raw`
is accepted and ignored); a Windows host (fork is the host's, so Linux/WSL
for now); one uid for everything.

## Use (Linux or WSL)

    tar xJf v7x86-0.8a-all.tar.xz -C work/dl      # from nordier.com, see below
    mkdir work/root && tar xjf work/dl/.../releases/v7x86-0.8a.tar.bz2 -C work/root
    py -3 tools/lift_all.py                       # lift every a.out
    sh tools/build_all.sh                         # build them
    tools/v7 /bin/sh                              # a V7 shell (# prompt)
    sh tools/native.sh cat echo wc ...; sh tools/gate.sh
    py -3 tools/selfhost.py | tr -d '\r' > work/selfhost.sh
    sh tools/capture.sh work/selfhost.sh          # lifts what a run reaches, repeats

The distribution is not in this repository and neither is anything generated
from it: `work/` is ignored.

## Distribution

`v7x86-0.8a-all.tar.xz` from https://www.nordier.com/v7x86/ — SHA-256
`05236c3635af5cdf1e70bc97b466964fa727e434dd4b80b97d3d85aae84329a7`
(root tree `releases/v7x86-0.8a.tar.bz2`: `fbbc553e85a0d4a24844af4ca6136a4bd52fc8015b5f85f22d1636579c0b27a1`).

## Credits and licences

- UNIX Seventh Edition: Bell Telephone Laboratories. Its source is used under
  Caldera International's licence of 23 January 2002 (`LICENSE-Caldera.txt`).
  This product includes software developed or owned by Caldera International, Inc.
- V7/x86: Robert Nordier, who did the port and keeps the distribution
  available. His notice and those for the Amsterdam Compiler Kit and BSD parts
  of the distribution are in `COPYRIGHT-V7x86.txt`.
- This project's own code (tools/, runtime/) is MIT, as pcrecomp is.
