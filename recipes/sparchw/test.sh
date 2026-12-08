#!/bin/sh
set -eu
prefix=${SST_PREFIX:-/opt/sst}
for header in sparc_fb.h sparc_input.h sparc_audio.h sparc_midi.h tcx_mode_client.h sys/soundcard.h; do
    test -s "$prefix/include/$header" || { echo "FAIL: missing $header"; exit 1; }
done
for library in libsparc_fb.so.1 libsparc_input.so.0 libsparc_midi.so.1; do
    test -f "$prefix/lib/$library" || { echo "FAIL: missing $library"; exit 1; }
done
for driver in /kernel/drv/sst_fbctl /kernel/drv/bppmidi; do
    test -f "$driver" || { echo "FAIL: missing $driver"; exit 1; }
    file "$driver" | grep -qi 'sparc' || { echo "FAIL: $driver is not SPARC ELF"; exit 1; }
    file "$driver" | grep -qi 'relocatable' || { echo "FAIL: $driver is not relocatable"; exit 1; }
done
test -x "$prefix/bin/kbd_reset"
test -x "$prefix/bin/tcx-mode-run"
test -u "$prefix/bin/tcx-mode-run"
grep -q SEQ_MIDIPUTC "$prefix/include/sys/soundcard.h"
echo 'PASS: sparchw installed payload'
