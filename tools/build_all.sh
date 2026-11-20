#!/bin/sh
# Build every lift in work/gen in parallel (Linux/WSL).
HERE=$(cd "$(dirname "$0")/.." && pwd)
sh "$HERE/tools/build.sh"   # v7.o first
ls -d "$HERE"/work/gen/* | xargs -P "$(nproc)" -n 4 sh "$HERE/tools/build.sh"
