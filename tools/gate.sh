#!/bin/sh
# Gate: each case runs the lifted V7 binary (from the distribution) and the
# same program compiled on the host from the V7 source (tools/native.sh), with
# the same arguments, input and directory, and compares stdout and exit status.
#   sh tools/gate.sh            (Linux/WSL; run tools/native.sh first)
HERE=$(cd "$(dirname "$0")/.." && pwd)
T=$HERE/work/root/tmp/gate
rm -rf "$T"; mkdir -p "$T"; cd "$T"
cp ../../etc/passwd ../../etc/group .
cp ../../usr/src/cmd/cat.c ../../usr/src/cmd/wc.c ../../usr/man/man1/ls.1 .
sort passwd > p.s; sort ../../usr/src/cmd/cat.c > a.s; sort ../../usr/src/cmd/wc.c > b.s
printf 'a b\nb c\nc d\na d\n' > pairs
printf 'x\tz\nab\bcd\n   \tq\n' > tabs
pass=0; fail=0; skip=0
# main() of these falls off its end, so the exit status is whatever eax held:
# compared on output only.
NOEXIT=" od tee "
run() {   # run PROG "ARGS" [STDIN]
  in=${3:-/dev/null}
  if [ ! -x "$HERE/work/native/$1" ]; then skip=$((skip+1)); echo "skip $1 $2 (no host build)"; return; fi
  eval "\"$HERE/tools/v7\" /bin/$1 $2" < "$in" > lifted.out 2>/dev/null; l=$?
  eval "\"$HERE/work/native/$1\" $2" < "$in" > native.out 2>/dev/null; n=$?
  # A host build that faults is no reference: V7 code may write string
  # constants or read past them, which its own machine allowed.
  if [ $n = 139 ]; then skip=$((skip+1)); echo "skip $1 $2 (host build faults)"; return; fi
  case $NOEXIT in *" $1 "*) n=$l ;; esac
  if [ $l = $n ] && cmp -s lifted.out native.out; then pass=$((pass+1)); echo "ok   $1 $2"
  else fail=$((fail+1)); echo "FAIL $1 $2 (exit $l vs $n)"; diff lifted.out native.out | head -5; fi
}
run cat "passwd group"
run cat "- cat.c" passwd
run echo "hello world  from   v7"
run echo "-n no newline"
run wc "passwd group cat.c"
run wc "" cat.c
run cmp "passwd group"
run cmp "passwd passwd"
run cmp "-l passwd group"
run comm "a.s b.s"
run comm "-12 a.s b.s"
run tr "a-z A-Z" passwd
run tr "-d aeiou" cat.c
run tr "-cs A-Za-z '\012'" cat.c
run uniq "-c a.s"
run uniq "-d a.s"
run od "-c passwd"
run od "-o group"
run od "-x cat.c"
run sum "passwd cat.c"
run cal "2 1999"
run cal "9 1752"
run cal "1979"
run rev "" passwd
run tail "-3 cat.c"
run tail "+20c passwd"
run tail "-r cat.c"
# sort's source does not run as a 32-bit host program (it faults in its own
# allocator), so it is checked against the host's sort in the C locale.
sortcheck() {
  eval "\"$HERE/tools/v7\" /bin/sort $1" > lifted.out; eval "LC_ALL=C sort ${2:-$1}" > native.out
  if cmp -s lifted.out native.out; then pass=$((pass+1)); echo "ok   sort $1 (host sort)"
  else fail=$((fail+1)); echo "FAIL sort $1"; diff lifted.out native.out | head -5; fi
}
sortcheck "passwd"
sortcheck "-t: +2n passwd" "-s -t: -k3,3n passwd"
sortcheck "-r -u cat.c"
run tee "copy" passwd
run join "p.s p.s"
run tsort "" pairs
run deroff "ls.1"
run col "" tabs
run split "-5 passwd sp" && cat spaa > /dev/null
echo "gate: $pass passed, $fail failed, $skip skipped"
[ $fail = 0 ]
