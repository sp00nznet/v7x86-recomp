# Seventh Edition Unix (V7/x86) — Static Recompilation

Static recompilation of the **Seventh Edition Unix** userland (Bell Labs,
1979, by Ken Thompson, Dennis Ritchie and their colleagues at Bell Telephone
Laboratories), as Robert Nordier ported it to the PC in **V7/x86** (release
0.8a). Each program's i386 a.out is translated ahead of time to C and runs as
an ordinary host program against a V7 system-call layer, under Linux or WSL.
Built on the [pcrecomp](https://github.com/sp00nznet/pcrecomp) toolchain
(branch `v7x86`). It runs the original's own code, recompiled: not an emulator
or a reimplementation, and nothing executes or interprets guest code at run
time.

Because the full source of Seventh Edition is available under Caldera's 2002
license, every lifted program can be checked against the source it was built
from. That is the point: a correctness test for the lifter.

## What's notable

- **The whole toolchain, lifted**: `cc` works end to end; the lifted driver
  runs the lifted cpp, ACK C front end, optimizer, code generator, `as` and `ld`.
- **113 of 113 byte-identical**: every single-file command in
  `usr/src/cmd/cmake`, rebuilt by the lifted `cc` with the distribution's own
  recipe, matches the installed binary.
- **A small kernel boundary**: `runtime/v7.c` answers V7 system calls the way
  the kernel source reads them (`trap.c`, `sys1.c`); fork is the host's fork.

## Getting Started

You need the V7/x86 distribution, `v7x86-0.8a-all.tar.xz` from
[nordier.com](https://www.nordier.com/v7x86/); nothing from it is in this
repository (`work/` is ignored). Linux or WSL only. The steps and checksums are
in [docs/building.md](docs/building.md); `tools/v7 /bin/sh` then gives the V7
`#` prompt.

## Status

**Working shell and compiler.** Scripts, pipelines, here documents and
`cd`/`pwd` work; `ls -l`, `cat`, `ed`, `date`, `who`, `cal`, `sed` and the rest
of /bin run as lifted code.

| Gate | What it checks | Result |
|---|---|---|
| A (`tools/gate.sh`) | 36 cases over 18 programs: lifted binary vs. the same V7 source built on the host | 34 pass, 2 skipped |
| B (`tools/selfhost.py`) | 113 commands rebuilt with the lifted `cc -n -s -O` vs. the installed binaries | 113 of 113 byte-identical |

The 2 skipped cases are where the host build of the V7 source faults (V7 code
that writes string constants or reads past them).

Left to do: a program built at run time (`cc` output) runs only after it is
lifted (`v7: ./a.out has not been lifted`, recorded in work/missing.txt);
`init`/`getty`/`login` (one user, root, here); raw tty modes (`stty raw` is
accepted and ignored); a Windows host; one uid for everything.

## Documentation

- [docs/building.md](docs/building.md): the distribution, the steps, and how
  the lifter and the system-call layer work
- [LICENSE-Caldera.txt](LICENSE-Caldera.txt), [COPYRIGHT-V7x86.txt](COPYRIGHT-V7x86.txt): the licenses for the distribution

## License

MIT for this repository's own code (tools/, runtime/; [LICENSE](LICENSE)), as
pcrecomp is. None of the distribution's files, and nothing generated from them,
is in this repository.

- UNIX Seventh Edition: Bell Telephone Laboratories. Its source is used under
  Caldera International's license of 23 January 2002 (`LICENSE-Caldera.txt`).
  This product includes software developed or owned by Caldera International, Inc.
- V7/x86: Robert Nordier, who did the port and keeps the distribution
  available. His notice and those for the Amsterdam Compiler Kit and BSD parts
  of the distribution are in `COPYRIGHT-V7x86.txt`.
