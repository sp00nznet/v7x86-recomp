# Building and running v7x86-recomp

Linux or WSL only: fork is the host's.

## Steps

`./setup.sh` runs these, skipping what is done (README, Getting Started):

    git clone -b v7x86 https://github.com/sp00nznet/pcrecomp ../pcrecomp-v7
    mkdir -p work/dl work/root
    tar xJf v7x86-0.8a-all.tar.xz -C work/dl      # from nordier.com, see below
    tar xjf work/dl/v7x86-0.8a-all/releases/v7x86-0.8a.tar.bz2 -C work/root
    python3 tools/lift_all.py                     # lift every a.out
    sh tools/build_all.sh                         # build them
    tools/v7 /bin/sh                              # a V7 shell (# prompt)
    sh tools/native.sh cat echo wc ...; sh tools/gate.sh
    python3 tools/selfhost.py > work/selfhost.sh
    sh tools/capture.sh work/selfhost.sh          # lifts what a run reaches, repeats

The distribution is not in this repository and neither is anything generated
from it: `work/` is ignored.

## The distribution

`v7x86-0.8a-all.tar.xz` from https://www.nordier.com/v7x86/ — SHA-256
`05236c3635af5cdf1e70bc97b466964fa727e434dd4b80b97d3d85aae84329a7`
(root tree `releases/v7x86-0.8a.tar.bz2`: `fbbc553e85a0d4a24844af4ca6136a4bd52fc8015b5f85f22d1636579c0b27a1`).


## How it works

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
