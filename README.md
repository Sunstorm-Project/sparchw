# sparchw

Low-level SPARC hardware interfaces for Solaris 7. The Sunstorm package is
`SSTsphw`.

- Framebuffer access through DGA, XShm, and direct framebuffer I/O
- TCX display mode switching and console restoration
- Keyboard, mouse, and serial gamepad input
- Audio mixing and parallel-port MIDI

## Install

Install `SSTlsolc` first. Download `SSTsphw-1.0.0.pkg` and verify it against
`SHA256SUMS`. [GitHub Releases](https://github.com/Sunstorm-Project/sparchw/releases)

Run as root from the download directory.

```sh
pkgadd -d "$(pwd)/SSTsphw-1.0.0.pkg" SSTsphw
```

Sunstorm builds the package with [the sparchw recipe](recipes/sparchw/).
