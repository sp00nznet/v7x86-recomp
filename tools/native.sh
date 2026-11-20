#!/bin/sh
# Compile V7 command sources with the host compiler (the gate's reference).
HERE=$(cd "$(dirname "$0")/.." && pwd)
mkdir -p "$HERE/work/native"
for p in "$@"; do
  # col misbehaves as a 32-bit host build and not as a 64-bit one: use that.
  m=-m32; [ "$p" = col ] && m=
  gcc $m -std=gnu89 -w -fcommon -O1 $( [ "$p" = sum ] && echo -include "$HERE/tools/v7native.h") -o "$HERE/work/native/$p" "$HERE/work/root/usr/src/cmd/$p.c" 2>"$HERE/work/native/$p.err" \
    && echo "ok $p" || echo "FAIL $p: $(grep -m1 error "$HERE/work/native/$p.err")"
done
