# Changelog

All notable changes to this project are documented here. The format follows
[Keep a Changelog](https://keepachangelog.com/en/1.1.0/), and the project uses
[SemVer](https://semver.org/).

## [Unreleased]

## [0.1.0] - 2026-12-04

### Added
- The V7/x86 0.8a userland on pcrecomp's `v7x86` branch: an a.out lifter
  (`tools/lift_aout.py`, `tools/lift_all.py`), the V7 system-call layer
  (`runtime/v7.c`), the build and run scripts (`tools/build_all.sh`,
  `tools/v7`) and `docs/building.md`. The V7 shell, `ed`, `cc` and the rest of
  /bin run as lifted code under Linux or WSL.
- Gate A (`tools/gate.sh`, `tools/native.sh`): 36 cases over 18 programs, the
  lifted binary against the same V7 source built on the host; 34 pass, 2
  skipped.
- Gate B (`tools/selfhost.py`, `tools/capture.sh`): 113 commands rebuilt with
  the lifted `cc`, all byte-identical to the installed binaries.
- `.gitattributes` keeping LF line endings, since the shell scripts run in WSL.
- `setup.sh`: the step by step in one command, each step skipped when done; it
  checks the distribution's SHA-256, clones pcrecomp's `v7x86` branch when it is
  missing, and leaves `V7 shell.sh`. With `launcher/launcher.json` and a
  hand-run installer workflow for recomp-launcher (Linux).

### Fixed
- `tools/v7` is executable in a fresh clone: on Linux, `tools/v7 /bin/sh` said
  `Permission denied` (a checkout on an NTFS drive under WSL hid it).

### Changed
- LICENSE names the same copyright holder as the other repos.
- README in the house order (Getting Started with the real steps, Status,
  Documentation, License); CHANGELOG and ROADMAP added.

### Fixed
- A literal CR in the selfhost instructions.
