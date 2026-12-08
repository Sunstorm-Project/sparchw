# sparchw

Low-level SPARC hardware interfaces for Solaris. The Sunstorm package ID is
`SSTsphw`.

- `sparc_fb.*`, `dga/`, `sst_fbctl.*`, and `tcx-runtime/` provide framebuffer
  access, TCX mode control, and console recovery.
- `sparc_input.*` and `kbd_reset.c` provide keyboard, mouse, and gamepad access.
- `sparc_audio.h` provides the software audio mixer.
- `sparc_midi.*` and `soundcard.h` provide MIDI and OSS sequencer interfaces.
  The build uses the pinned bppmidi driver revision in the package recipe.
- `recipes/sparchw/` contains build and package metadata. Host tests are in
  `tests/`, hardware diagnostics in `diagnostics/`, and TCX research in
  `experimental/`.

The package keeps the existing library names, SONAMEs, and installed header
paths. Installation registers both the framebuffer helper and the parallel-port
MIDI driver. Xsun Render remains a separate component.

The four previous packages own paths that overlap with `SSTsphw`. The new
package declares them incompatible. Existing installations need a coordinated
migration with their dependent applications. Stop any TCX session before
removing the previous framebuffer package.
