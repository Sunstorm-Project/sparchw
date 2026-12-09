# Testing sparchw 1.0.0

Package: `SSTsphw-1.0.0.pkg`

SHA-256: `00ad8b6ce4e1508702c4f700dd4b74209d1c1856c0d1b681782c858bd60e324d`

## Physical SPARCstation 4

The exact release datastream was tested on a physical SPARCstation 4 running
Solaris 7 (SunOS 5.7) with a TCX framebuffer and the parallel-port MIDI adapter.

| Check | Result |
| --- | --- |
| Package spool verification | Solaris `pkgtrans` unpacked the datastream. `pkgchk -d` verified its control scripts and installed files. |
| File ownership guard | The Solaris Bourne shell accepted an empty package database and refused each of `SSTspfb`, `SSTspin`, `SSTspau`, and `SSTspmi` when present. |
| Clean installation | Native `pkgadd` installed `SSTsphw` after the four legacy packages were removed. Native `pkgchk` passed, both driver device links resolved, and the guardian had its expected setuid mode. |
| TCX switching and recovery | With Xsun stopped, a probe launched as the console user requested 320×200 and received a 320×480 canvas. The guardian measured 16,690 µs per frame, restored 1152×900 at 15,150 µs per frame, and released its display lease. |
| Keyboard and mouse | The probe opened both devices through `libsparc_input` and restored their input modes on shutdown. |
| Audio | The probe opened `/dev/audioctl` and queried device settings successfully. |
| MIDI | A client linked with the installed `libsparc_midi` opened `/dev/midi0` and successfully wrote note-on and note-off messages. |
| Removal and rollback | Native `pkgrm` removed `SSTsphw`. All four legacy packages were restored. The saved driver, guardian, input helper, and audio header matched the restored files, and the driver device links resolved. |

## Build and automated checks

- The package cross-built with GCC 15.2.0 and a Solaris 7 SDK. The pipeline's
  staging checks passed. Both kernel modules were 32-bit SPARC relocatable
  objects. A native GCC 15.3.0 build on the SS4 linked the hardware probe.
- Four host tests passed for the mode client, mode policy, period tracker,
  and SDL2 input geometry. The input geometry test used the pinned SDL2 header.
- `bash experimental/tcx-mode/test-host.sh` passed its simulated mode
  transitions and restoration checks, including injected failure points.
- An isolated Linux test with mocked Solaris commands passed driver-hook
  registration, idempotence, link ownership, and active-session removal checks.
- The pipeline passed recipe-pin verification and
  `bash tests/test-resolve-dag.sh` with 146 artifacts.

The hardware probe established audio control and MIDI driver access. Audible
audio playback, receipt of MIDI by an external synthesizer, and a physical
game-controller test remain unverified. The physical mode test exercised normal
exit. Failure-path restoration was exercised in the offline simulator. A
disposable Solaris guest did not make SSH available, so the installation result
is from the physical SS4.
