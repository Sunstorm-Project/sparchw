#!/bin/sh
# sparc-midi/test.sh — runs on the Solaris 7 VM after pkgadd of SSTspmi.
# Exit 0 = pass; non-zero = fail.
#
# sparc-midi ships:
#   - ${SST_PREFIX}/lib/libsparc_midi.so.1.0.0 (userland library)
#   - ${SST_PREFIX}/include/sparc_midi.h (header)
#   - ${SST_PREFIX}/include/sys/soundcard.h (OSS SEQ_* opcode shim)
#   - /kernel/drv/bppmidi (Solaris kernel driver relocatable)

set -e
SST_PREFIX="${SST_PREFIX:-/opt/sst}"

LIB=${SST_PREFIX}/lib/libsparc_midi.so.1.0.0
HEADER=${SST_PREFIX}/include/sparc_midi.h
SOUNDCARD=${SST_PREFIX}/include/sys/soundcard.h
DRIVER=/kernel/drv/bppmidi

HARDWARE=${SST_PREFIX}/share/doc/sparcmidi/hardware

for f in "$LIB" "$HEADER" "$SOUNDCARD" "$DRIVER" \
    "$HARDWARE/README.md" "$HARDWARE/BOM.md" "$HARDWARE/SCHEMATIC.md" \
    "$HARDWARE/LICENSE" "$HARDWARE/schematic/sparc-midi-adapter.kicad_pro" \
    "$HARDWARE/schematic/sparc-midi-adapter.kicad_sch"; do
    [ -f "$f" ] || { echo "FAIL: $f not installed"; exit 1; }
done

file "$LIB" | grep -i sparc >/dev/null \
    || { echo "FAIL: $LIB is not SPARC ELF"; exit 1; }
file "$DRIVER" | grep -i sparc >/dev/null \
    || { echo "FAIL: $DRIVER is not SPARC ELF"; exit 1; }
file "$DRIVER" | grep -i relocatable >/dev/null \
    || { echo "FAIL: $DRIVER is not a relocatable kernel object"; exit 1; }

# OSS soundcard.h shim should define SEQ_MIDIPUTC (the opcode apps use)
grep "SEQ_MIDIPUTC" "$SOUNDCARD" >/dev/null \
    || { echo "FAIL: sys/soundcard.h does not define SEQ_MIDIPUTC"; exit 1; }

# Shared lib symlinks
for symlink in ${SST_PREFIX}/lib/libsparc_midi.so ${SST_PREFIX}/lib/libsparc_midi.so.1; do
    [ -e "$symlink" ] || { echo "FAIL: $symlink symlink missing"; exit 1; }
done

echo "PASS: sparc-midi library + driver + soundcard shim + hardware documentation smoke test"
