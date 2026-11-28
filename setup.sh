#!/bin/sh
# Setup for the V7/x86 recompilation, Linux or WSL: the README's step by step,
# command for command, with every step skipped when its output is there.
#
#   ./setup.sh                 find the distribution (here, ~/Downloads), or ask
#   ./setup.sh --dist PATH     v7x86-0.8a-all.tar.xz, or the folder holding it
#   ./setup.sh --yes           ask nothing (the installer's way)
#   ./setup.sh --force         redo every step
#
# It checks the tools, unpacks the distribution into work/, gets pcrecomp's
# v7x86 branch beside this folder (../pcrecomp-v7; PCRECOMP overrides it),
# lifts every a.out, builds them, checks that the shell runs, and leaves
# "V7 shell.sh" here. The details go to setup.log.
set -e
cd "$(dirname "$0")"
ROOT=$PWD
LOG=$ROOT/setup.log
DIST_NAME=v7x86-0.8a-all.tar.xz
DIST_SHA=05236c3635af5cdf1e70bc97b466964fa727e434dd4b80b97d3d85aae84329a7
TREE_SHA=fbbc553e85a0d4a24844af4ca6136a4bd52fc8015b5f85f22d1636579c0b27a1
PC=${PCRECOMP:-$ROOT/../pcrecomp-v7}
YES=0; FORCE=0; DIST=""
while [ $# -gt 0 ]; do
  case "$1" in
    --yes) YES=1 ;;
    --force) FORCE=1 ;;
    --dist) DIST=$2; shift ;;
    *) echo "usage: ./setup.sh [--dist PATH] [--yes] [--force]" >&2; exit 2 ;;
  esac
  shift
done
echo "==== setup $(date)" >> "$LOG"

say()  { printf '%s\n' "$*"; printf '%s\n' "$*" >> "$LOG"; }
# "[n/N] what": the installer's progress bar reads these.
STEP=0
step() { STEP=$((STEP + 1)); printf '\n[%d/7] %s\n' "$STEP" "$*"; printf '[%d/7] %s\n' "$STEP" "$*" >> "$LOG"; }
fail() { printf '\nSetup stopped: %s\nThe details are in %s.\n' "$*" "$LOG" >&2; printf 'Setup stopped: %s\n' "$*" >> "$LOG"; exit 1; }
ask()  { [ "$YES" = 1 ] && { say "$1 yes"; return 0; }; printf '%s [Y/n] ' "$1"; read -r r; case $r in [nN]*) return 1 ;; esac; }
# run WHAT CMD...: the command's output goes to the log.
run()  { w=$1; shift; say "  $w..."; "$@" >> "$LOG" 2>&1 || fail "$w failed (exit code $?)."; }
redo() { [ "$FORCE" = 1 ] || [ ! -e "$1" ]; }

say "V7/x86: static recompilation setup"
say "You need the V7/x86 distribution, $DIST_NAME (README). Nothing is downloaded but pcrecomp."

# ---------------------------------------------------------------- tools
step "Checking the tools"
[ "$(uname -s)" = Linux ] || fail "this runs on Linux or WSL only: each V7 process is a host process made by fork."
need=""
for t in python3 gcc git tar xz bzip2 sha256sum; do command -v $t >/dev/null || need="$need $t"; done
command -v python3 >/dev/null && ! python3 -c 'import capstone' 2>/dev/null && need="$need python3-capstone"
if [ -n "$need" ]; then
  say "  Missing:$need. From your package manager, for example:"
  say "    Debian, Ubuntu, WSL: sudo apt install python3 python3-capstone gcc git xz-utils bzip2"
  say "    Fedora:              sudo dnf install python3 python3-capstone gcc git xz bzip2"
  say "    Arch:                sudo pacman -S python python-capstone gcc git xz bzip2"
  fail "install them, then run ./setup.sh again."
fi
say "  ok: $(python3 --version), gcc $(gcc -dumpversion)"

# ---------------------------------------------------------------- the distribution
step "Finding the distribution"
if [ -d "$ROOT/work/root/bin" ] && [ "$FORCE" = 0 ]; then
  say "  Already unpacked in work/root (skipping)."
else
  [ -d "$DIST" ] && DIST=$DIST/$DIST_NAME
  for f in "$DIST" "$ROOT/$DIST_NAME" "$HOME/Downloads/$DIST_NAME"; do
    [ -n "$f" ] && [ -f "$f" ] && { DIST=$f; break; }
  done
  while [ ! -f "$DIST" ]; do
    [ "$YES" = 1 ] && fail "no $DIST_NAME found: give it with --dist (it is at https://www.nordier.com/v7x86/)."
    printf "  Where is %s? (from https://www.nordier.com/v7x86/) " "$DIST_NAME"; read -r DIST
    [ -d "$DIST" ] && DIST=$DIST/$DIST_NAME
  done
  say "  $DIST"
  [ "$(sha256sum "$DIST" | cut -d' ' -f1)" = "$DIST_SHA" ] || fail "$DIST is not the 0.8a distribution this was built for (its SHA-256 differs; docs/building.md)."
fi

step "Unpacking it into work/root"
if [ -d "$ROOT/work/root/bin" ] && [ "$FORCE" = 0 ]; then
  say "  Already done (skipping)."
else
  rm -rf "$ROOT/work/dl" "$ROOT/work/root"; mkdir -p "$ROOT/work/dl" "$ROOT/work/root"
  run "Unpacking the distribution" tar xJf "$DIST" -C "$ROOT/work/dl"
  tree=$(find "$ROOT/work/dl" -name v7x86-0.8a.tar.bz2 | head -1)
  [ -n "$tree" ] || fail "the distribution has no releases/v7x86-0.8a.tar.bz2."
  [ "$(sha256sum "$tree" | cut -d' ' -f1)" = "$TREE_SHA" ] || fail "its root tree is not the one this was built for (docs/building.md)."
  run "Unpacking the root tree" tar xjf "$tree" -C "$ROOT/work/root"
fi

# ---------------------------------------------------------------- the toolkit
step "Getting pcrecomp (branch v7x86)"
if ! grep -q int_skip "$PC/tools/lift/lift32.py" 2>/dev/null; then
  [ -e "$PC" ] && fail "$PC is not pcrecomp's v7x86 branch (its lift32 has no int_skip). Check that branch out there, or set PCRECOMP."
  ask "  pcrecomp's v7x86 branch is not at $PC. Download it now (git, about 20 MB)?" || fail "pcrecomp's v7x86 branch is required."
  run "Cloning it" git clone --depth 1 -b v7x86 https://github.com/sp00nznet/pcrecomp "$PC"
fi
say "  $PC"
export PCRECOMP=$PC

# ---------------------------------------------------------------- lift and build
step "Lifting every a.out to C (a few minutes)"
if [ -n "$(ls "$ROOT/work/gen" 2>/dev/null)" ] && [ "$FORCE" = 0 ]; then
  say "  Already done (skipping)."
else
  run "Lifting" python3 tools/lift_all.py
fi
say "  $(ls "$ROOT/work/gen" | wc -l) programs lifted"

step "Building them"
# Always: build.sh only compiles what changed, so a pulled fix reaches them.
run "Compiling" sh tools/build_all.sh
grep -q '^FAILED' "$LOG" && say "  Some programs did not build (FAILED lines in setup.log); the rest did."

step "Checking that the V7 shell runs, and making the shortcut"
out=$(echo 'echo hello from V7' | tools/v7 /bin/sh 2>>"$LOG") || true
[ "$out" = "hello from V7" ] || fail "the lifted shell did not answer (it printed: $out)."
say "  /bin/sh: $out"
cat > "$ROOT/V7 shell.sh" <<'EOF'
#!/bin/sh
# A V7 shell (# prompt; ^D leaves), in a terminal of its own when started without one.
cd "$(dirname "$0")"
[ -t 0 ] && exec tools/v7 /bin/sh
for t in x-terminal-emulator xterm; do
  command -v $t >/dev/null && exec $t -e "$PWD/tools/v7" /bin/sh
done
echo "no terminal found: run ./tools/v7 /bin/sh from one" >&2; exit 1
EOF
chmod +x "$ROOT/V7 shell.sh"
say "  $ROOT/V7 shell.sh"

say ""
say "Done. Run './V7 shell.sh' (or tools/v7 /bin/sh) for a V7 shell."
