#!/bin/sh
# Build the host program for each lifted a.out in work/gen/<name> (run in WSL
# or on Linux): work/bin/<fnv64 key>, and work/bin/by-name/<name> -> it.
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
PC=${PCRECOMP:-$HERE/../pcrecomp-v7}
CC=${CC:-gcc}
mkdir -p "$HERE/work/bin/by-name" "$HERE/work/obj"
[ "$HERE/work/obj/v7.o" -nt "$HERE/runtime/v7.c" ] || $CC -O2 -fno-strict-aliasing -w -c -I"$PC/runtime/recomp32" -I"$HERE/runtime" "$HERE/runtime/v7.c" -o "$HERE/work/obj/v7.o"
for d in "$@"; do
  [ -f "$d/lifted.c" ] || d="$HERE/work/gen/$d"
  n=$(basename "$d")
  key=$(sed -n 's/.*fnv64 \([0-9a-f]*\).*/\1/p;q' "$d/lifted.c")
  if [ ! "$HERE/work/bin/$key" -nt "$d/lifted.c" ] || [ "$HERE/work/obj/v7.o" -nt "$HERE/work/bin/$key" ]; then
    $CC -O1 -foptimize-sibling-calls -fno-strict-aliasing -w -I"$PC/runtime/recomp32" -I"$HERE/runtime" "$d/lifted.c" "$HERE/work/obj/v7.o" -lm -o "$HERE/work/bin/$key" || { echo "FAILED $n"; continue; }
  fi
  ln -sf "../$key" "$HERE/work/bin/by-name/$n"
done
