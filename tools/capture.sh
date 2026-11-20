#!/bin/sh
# Run a V7 shell script with the lifted programs until it stops finding code
# that has not been lifted: each pass relifts what it seeded and rebuilds.
#   sh tools/capture.sh work/t2.sh [passes]      (WSL; needs Windows py for lifting)
HERE=$(cd "$(dirname "$0")/.." && pwd)
n=${2:-10}
while [ $n -gt 0 ]; do
  before=$(cat "$HERE"/work/seeds/*.txt 2>/dev/null | wc -l)
  timeout 300 "$HERE/tools/v7" /bin/sh < "$1" > "$HERE/work/capture.out" 2>&1
  after=$(cat "$HERE"/work/seeds/*.txt 2>/dev/null | wc -l)
  [ "$before" = "$after" ] && break
  (cd /tmp && py.exe -3 "$(wslpath -w "$HERE/tools/lift_all.py")" --seeded)
  sh "$HERE/tools/build_all.sh" | grep FAILED
  n=$((n-1))
done
cat "$HERE/work/capture.out"
