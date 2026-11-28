# Roadmap

## Next
- **Programs built at run time**: a `cc` output runs only after it is lifted
  (`v7: ./a.out has not been lifted`, recorded in `work/missing.txt`).
- **`init`, `getty` and `login`**, and more than one uid (today everything runs
  as root).
- **Raw tty modes**: `stty raw` is accepted and ignored.

## Later
- **A Windows host**: fork is the host's fork, so Linux or WSL only for now.

## Out of scope
- Shipping the V7/x86 distribution's files or anything generated from them
  (lifted C, disassembly, catalogs, symbol maps): you build from your own copy
  of the distribution.
