# Bill of Materials — SPARC MIDI Adapter

| Ref | Component         | Value / Part    | Qty | Notes                                  |
|-----|-------------------|-----------------|-----|----------------------------------------|
| R1  | Resistor          | 220Ω 1/4W      | 1   | MIDI OUT data current limit            |
| R2  | Resistor          | 220Ω 1/4W      | 1   | MIDI OUT +5V reference current limit   |
| R3  | Resistor          | 220Ω 1/4W      | 1   | MIDI IN opto LED series resistor       |
| R4  | Resistor          | 4.7kΩ 1/4W     | 1   | MIDI IN opto output pull-up            |
| R5  | Resistor          | 220Ω 1/4W      | 1   | MIDI THRU +5V reference current limit  |
| R6  | Resistor          | 220Ω 1/4W      | 1   | MIDI THRU data current limit           |
| C1  | Ceramic capacitor | 100nF           | 1   | Opto VCC bypass                        |
| D1  | Signal diode      | 1N4148          | 1   | Reverse protection across opto LED     |
| U1  | Optocoupler       | 6N138 or PC-900 | 1   | MIDI IN galvanic isolation             |
| J1  | DB-25 male        | solder cup      | 1   | Plugs into SPARC bpp parallel port     |
| —   | DB-25 hood        | plastic shell   | 1   | Houses all components                  |
| J2  | 5-pin DIN female  | panel or cable  | 1   | MIDI OUT — pigtail from hood           |
| J3  | 5-pin DIN female  | panel or cable  | 1   | MIDI IN — pigtail from hood            |
| J4  | 5-pin DIN female  | panel or cable  | 1   | MIDI THRU — pigtail from hood          |

## Sourcing Notes

- The **6N138** is widely available from Vishay, Lite-On, and others.
  The **PC-900** (Sharp, discontinued) is a classic alternative, available
  as NOS.
- All resistors are standard 1/4W carbon film or metal film (axial).
- The DB-25 connector must be **male** to plug into the SPARC workstation's
  female bpp port.  Use a solder-cup style with a full plastic hood.
- 5-pin DIN sockets should be **180°** (not 240°) per the MIDI specification.
  Cable-mount female DIN-5 connectors work best for the pigtails.

## Total Cost

Estimated under $4 USD in single quantities (excluding cable/wire).
