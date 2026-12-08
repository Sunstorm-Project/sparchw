# sparc-midi-adapter

Hardware design for a MIDI adapter circuit connecting the SPARC
bidirectional parallel port (bpp) to standard MIDI IN, MIDI OUT, and
MIDI THRU.  Compatible with any SPARC workstation that has the SUNW,bpp
device.

The reference circuit still needs electrical qualification. The archived MIDI IN
drawings show DIN pins 4 and 5 reversed relative to the MIDI Association
reference. Match DIN pin 4 to the optocoupler anode through the series resistor
and DIN pin 5 to the cathode when validating a build.
[MIDI electrical reference](https://midi.org/wp-content/uploads/wpforo/default_attachments/1709416667-ca33-MIDI-10-Electrical-Specification-Update.pdf#page=3)

## Overview

SPARC workstations with the SUNW,bpp device have a bidirectional parallel
port with an identical register layout across all platforms.  This
adapter taps the data lines and
handshake signals on the DB-25 connector to implement:

- **MIDI OUT** — 31.25 kbaud current-loop transmitter (directly driven)
- **MIDI IN** — 31.25 kbaud receiver with optocoupler isolation (per MIDI spec)
- **MIDI THRU** — software-driven echo of MIDI IN (shares +5V reference with OUT)

The entire circuit fits inside a standard DB-25 hood with DIN-5 pigtail
cables for MIDI IN, MIDI OUT, and MIDI THRU.  No external power supply — the adapter
is parasitically powered from parallel port data pins held high by the
driver.

The bppmidi kernel driver (see [driver source](../bppmidi.c))
provides register-level access for software bit-banging the MIDI protocol
through the parallel port data lines.

## Circuit Description

See [SCHEMATIC.md](SCHEMATIC.md) for the ASCII schematic,
[BOM.md](BOM.md) for the bill of materials, and
[schematic/sparc-midi-adapter.kicad_sch](schematic/sparc-midi-adapter.kicad_sch)
for the KiCad schematic.

### MIDI OUT

The MIDI specification requires a 5 mA current loop driven at 31.25 kbaud.
Data pin D0 provides the serial data.  D1 is held permanently high by the
driver to provide the +5V current-loop reference.

```
DB-25 pin 3 (D1, held high) ── R2 220Ω ── DIN pin 4 (MIDI OUT +5V ref)
DB-25 pin 2 (D0, data)      ── R1 220Ω ── DIN pin 5 (MIDI OUT data)
DB-25 pin 25 (GND)          ────────────── DIN pin 2 (shield)
```

The nominal 5 V current loop includes the receiver’s series resistor. Verify loaded line levels and current on the target workstation before qualifying the adapter.

### MIDI THRU

MIDI THRU echoes received MIDI IN data back out on a separate connector.
This is implemented in software — the bppmidi driver reads MIDI IN and
echoes the same bytes to the THRU output pin.  D2 provides the data line;
the +5V reference is shared with MIDI OUT via D1.

```
DB-25 pin 3 (D1, held high) ── R5 220Ω ── DIN pin 4 (MIDI THRU +5V ref)
DB-25 pin 4 (D2, data)      ── R6 220Ω ── DIN pin 5 (MIDI THRU data)
DB-25 pin 25 (GND)          ────────────── DIN pin 2 (shield)
```

### MIDI IN

MIDI IN requires galvanic isolation via an optocoupler to prevent ground
loops between devices.  We use a 6N138 (or Sharp PC-900).

D7 is held permanently high by the driver to provide VCC for the
optocoupler output stage.  The opto's open-collector output feeds the
bpp nError input pin, which the driver samples for received data.

```
DIN pin 5 (MIDI IN data) ───────────── U1 pin 2 (opto anode)
DIN pin 4 (MIDI IN +5V)  ── R3 220Ω ── U1 pin 3 (opto cathode)
                              D1 1N4148  (reverse protection, across LED)

U1 pin 6 (opto output)  ──┬── R4 4.7kΩ ── DB-25 pin 9 (D7, VCC)
                           └────────────── DB-25 pin 15 (nError, data in)
U1 pin 5 (GND)          ── DB-25 pin 25 (GND)
U1 pin 8 (VCC)          ── DB-25 pin 9 (D7, held high)
C1 100nF                   between U1 VCC and GND (bypass)
```

### Power

No external power supply.  The bppmidi driver holds D1 and D7 high at
init time via a register write, and they remain high for the lifetime
of the driver.  Total parasitic current draw:

| Source | Load | Current |
|--------|------|---------|
| D1 (pin 3) | MIDI OUT + THRU +5V reference through 220Ω each | ~10 mA |
| D7 (pin 9) | 6N138 VCC (~1.5 mA) + 4.7kΩ pull-up (~1 mA) | ~2.5 mA |

These are design estimates. Check loaded output voltage and current on the target workstation.

## Pin Mapping

| DB-25 Pin | Signal  | Direction | MIDI Function                     |
|-----------|---------|-----------|-----------------------------------|
| 2         | D0      | Output    | MIDI OUT serial data              |
| 3         | D1      | Output    | MIDI OUT/THRU +5V ref (held high) |
| 4         | D2      | Output    | MIDI THRU serial data             |
| 9         | D7      | Output    | MIDI IN opto VCC (held high)      |
| 15        | nError  | Input     | MIDI IN serial data (opto output) |
| 25        | GND     | —         | Signal ground                     |

## Mechanical

All components fit inside a standard DB-25 solder-cup hood:
- 5x axial resistors (1/4W, 6mm body)
- 1x 6N138 DIP-6 (10x7mm)
- 1x 1N4148 (4mm body)
- 1x 100nF ceramic cap (5mm)

Three DIN-5 female pigtail cables (~15 cm) exit from the cable end of the
hood — MIDI OUT, MIDI IN, and MIDI THRU.  Strain relief via the hood's
cable clamp.  Label each pigtail (heat-shrink or tape).

## Software

The [bppmidi](../README.md) kernel driver
exposes `/dev/bppmidi0` as a standard POSIX character device supporting
`open()`, `read()`, `write()`, `poll()`, and `close()`.

At init the driver writes `0x87` (D7 | D2 | D1 | D0 — all idle-high) to
the data register to power the adapter.  A kernel receiver thread
continuously samples the nError input pin for incoming MIDI data and
fills a ring buffer, which userland reads via `read()`.  MIDI OUT is
driven by `write()`, which bit-bangs D0 at 31.25 kbaud (32 µs per bit).
MIDI THRU echoes received bytes on D2.

Any POSIX MIDI application that talks to a raw device node (e.g.
[midish](https://midish.org/)) works out of the box — no daemon required.

## Disclaimer

This is a hobby project for vintage hardware enthusiasts.  The design
is provided as-is with no warranty of any kind.  Building and connecting
this adapter to your SPARC workstation is entirely at your own risk.
Verify all connections carefully before powering on — incorrect wiring
could damage your parallel port or computer.  The authors accept no
liability for any damage to hardware, data, or persons resulting from
the use of this design.

## License

This hardware design is released under the [CERN Open Hardware Licence v2 — Permissive](https://ohwr.org/cern_ohl_p_v2.txt).
