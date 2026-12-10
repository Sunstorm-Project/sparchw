# Schematic — SPARC MIDI Adapter

ASCII schematic for the parallel-port-to-MIDI adapter.  All components
fit inside the DB-25 hood.  DIN-5 connectors are on pigtail cables.

## MIDI OUT

```
  DB-25                           DIN-5 Female (MIDI OUT pigtail)
  ┌──────────┐                    ┌───────────────┐
  │ Pin 3    │                    │  2   4     5  │
  │ (D1)     │── R2 220Ω ────────┼──────┘     │  │
  │ held hi  │                    │            │  │
  │          │                    │            │  │
  │ Pin 2    │                    │            │  │
  │ (D0)     │── R1 220Ω ────────┼────────────┘  │
  │ data     │                    │               │
  │          │                    │               │
  │ Pin 25   │                    │               │
  │ (GND)    │────────────────────┼──┘            │
  └──────────┘                    └───────────────┘

  D1 held high → R2 → DIN pin 4 (+5V reference, steady)
  D0 (toggled) → R1 → DIN pin 5 (serial data, active low)
  GND          →       DIN pin 2 (shield)
```

## MIDI THRU (software echo of MIDI IN)

```
  DB-25                           DIN-5 Female (MIDI THRU pigtail)
  ┌──────────┐                    ┌───────────────┐
  │ Pin 3    │                    │  2   4     5  │
  │ (D1)     │── R5 220Ω ────────┼──────┘     │  │
  │ held hi  │                    │            │  │
  │          │                    │            │  │
  │ Pin 4    │                    │            │  │
  │ (D2)     │── R6 220Ω ────────┼────────────┘  │
  │ thru data│                    │               │
  │          │                    │               │
  │ Pin 25   │                    │               │
  │ (GND)    │────────────────────┼──┘            │
  └──────────┘                    └───────────────┘

  D1 held high → R5 → DIN pin 4 (+5V reference, shared with OUT)
  D2 (toggled) → R6 → DIN pin 5 (thru data, echoed from IN)
  GND          →       DIN pin 2 (shield)
```

## MIDI IN (with optocoupler isolation)

This archived drawing reverses MIDI IN DIN pins 4 and 5. See the correction
in the [hardware build notes](README.md) before validating the circuit.

```
  DIN-5 Female (MIDI IN pigtail)              DB-25
  ┌───────────────┐                           ┌──────────┐
  │  2   4     5  │                           │          │
  │  │   │     │  │                           │          │
  └──┼───┼─────┼──┘                           │          │
     │   │     │                              │          │
     │   │     │      ┌────────────────┐      │          │
     │   │     └──────┤ 2 (A)  6N138  │      │          │
     │   │            │     U1     8 ├──┬──── │ Pin 9    │
     │   └── R3 ──────┤ 3 (K)        │  │    │ (D7)     │
     │       220Ω     │           6 ├──┼──── │ held hi  │
     │                │              │  │    │ (VCC)    │
     │    D1 ─────────┤   (across    │ C1   │          │
     │   1N4148       │    2 → 3)    │100nF  │          │
     │  (rev prot)    │              │  │    │          │
     │                │           5 ├──┴──── │ Pin 25   │
     │                └────────────────┘      │ (GND)    │
     │                                        │          │
     │   U1 pin 6 (output) ──┬── R4 4.7kΩ ── │ Pin 9    │
     │                       │                │ (D7 VCC) │
     │                       └──────────────── │ Pin 15   │
     │                                        │ (nError) │
     │                                        │ data in  │
     └── NC (shield not connected             │          │
            on receive side)                  └──────────┘

  6N138 pin assignments:
    2 = Anode  (from DIN pin 5 — MIDI data in)
    3 = Cathode (from DIN pin 4 via R3 220Ω)
    5 = GND
    6 = Output (open collector) → nError + R4 pull-up
    8 = VCC → D7 (held high)

  D1 = 1N4148 across opto LED pins 2-3 (reverse protection)
  C1 = 100nF between pin 8 (VCC) and pin 5 (GND) — bypass
  R4 = 4.7kΩ pull-up from output to VCC (D7)
```

## Physical Layout (inside DB-25 hood)

```
  ┌──────────────────────────────────────┐
  │  DB-25 solder cups (male)            │
  │  ╔══════════════════════════╗        │
  │  ║ 1  2  3  4 ... 9 .. 13  ║        │
  │  ║  14 15 16 .........  25  ║        │
  │  ╚══════════════════════════╝        │
  │                                      │
  │  R1 ── R2 ── R3 ── R4 ── R5 ── R6  │
  │                                      │
  │  [U1 6N138]   C1 ░░   D1 ──        │
  │  ┌──────────┐                        │
  │  │ □□□  □□□ │                        │
  │  └──────────┘                        │
  │                                      │
  │  ════════════════════════════        │
  │  Cable clamp / strain relief         │
  │       │         │         │          │
  │  MIDI OUT    MIDI IN   MIDI THRU     │
  │  (DIN-5)    (DIN-5)    (DIN-5)      │
  └──────────────────────────────────────┘
```
