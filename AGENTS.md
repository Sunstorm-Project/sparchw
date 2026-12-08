# Sunstorm hardware interfaces

Read the shared rules in `../sunstorm-engineering/AGENTS.md` before editing.
The `recipes/sparchw/` recipe builds `SSTsphw` through `sst-build-pipeline`.
Keep device source at the repository root and preserve the installed ABI unless
the change explicitly calls for an ABI transition. Verify device behavior on
Solaris 7 SPARC and identify which checks ran on a host or emulator.
