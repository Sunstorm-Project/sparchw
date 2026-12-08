TCX timing candidates for the Sun L9ZF (X7205A)

candidates.json describes proposed timings, scan rates and ROM clock slots.
All entries have allow_apply set to false. To regenerate and check the table
offline, supply the audit JSON from the TCX ROM decoder:

    python3 plan_modes.py /path/tcx-audit.json candidates.json
    python3 test_modes.py /path/tcx-audit.json

The tests compare the conversion with 19 decoded ROM timing sequences.
The L9ZF manual lists scan ranges of 31–81 kHz horizontal and 56–75 Hz
vertical. Its presets include 640×480 at 72.809/75 Hz and 800×600 at
60.317 Hz. The 640×480 at 59.94 Hz timing falls within the ranges but is
absent from the preset table. See specifications and presets on pages 16
and 18: https://docs.oracle.com/cd/E19600-01/875-4006-10/875-4006-10.pdf

The 320×200/240, 400×300 and 512×384 reference timings require doublescan.
TCX line repeat is unverified. The converter also rejects the zero vertical
front porch in the 400×300 reference. Reference modelines:
https://github.com/fdivitto/FabGL/blob/master/src/fabglconf.h

Clock estimates assume the measured 94.5 MHz stock timing uses ROM slot 10.
Under that assumption, slot 2 gives 40.0605 MHz for the 40 MHz 800×600
candidate. The monitor manual's 95.500 MHz SUN1152 entry conflicts with its
listed scan rate. Use the measured frequency for this calculation.

The clock trial in ../native-survey-20261028/ infers the initial slot and
cannot read back the loaded clock table. Restoring the measured frequency
does not confirm the original latch state. Its watchdog cannot recover a
kernel panic. Physical scanout, stride and monitor acceptance require
separate verification before enabling a candidate.
