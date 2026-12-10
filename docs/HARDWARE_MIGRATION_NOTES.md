# Hardware migration discussion - 2026-11-25

These are planning notes, not an implemented or bench-validated design. They
supplement `NEXT_SESSION.md`, `README.md`, and `docs/PROJECT_NOTES.md`. No
firmware, wiring, safety limit, or running hardware was changed in this
discussion.

## Motivation and direction

- The user reports K1 is not defective: its problem is the communication
  conflict between the current Waveshare display and relay board. The
  CH422G/XL9535 shared-address and masked-read behavior are documented in
  `docs/PROJECT_NOTES.md`. Do not describe this as a failed relay coil.
- The project has evolved from hardware assembled around available parts.
  The user is considering making an integrated relay controller the sole owner
  of the control logic and directly connected sensors, with a separate display.
- Direct sensor connections would remove the current wireless sensor-data hop.
  Keeping a Heltec as a radio-only device is acceptable.
- The user confirms heater and pump loads are well within the relay ratings.
  Relay behavior, wiring protection, and safety still need bench verification.

## Chosen controller candidate

**Waveshare ESP32-S3-ETH-8DI-8RO, standard Ethernet (non-PoE) version.**

https://www.waveshare.com/product/esp32-related/industrial-controller/esp32-s3-eth-8di-8ro.htm

It combines an ESP32-S3, eight relay outputs, isolated RS485, an RTC and
DIN-rail mounting. The normal Ethernet port can remain unused. PoE is not
needed for the current plan; an existing suitable DC supply is expected.
The onboard RTC is a PCF85063, so the existing DS3231-specific clock driver
needs adaptation. Relay initialization and fail-safe behavior need testing.

The similar **8DI-8DO** is not a relay board: its transistor outputs need
external relays for AC loads. The **8DI-8RO-C** replaces RS485 with CAN.

## Proposed architecture and communication

```
SHT40s + thermistor + HX711 --> relay controller --> pump/heater/fan/valves
                                    |
                                  RS485
                                    |
                           separate touchscreen

Heltec radio <--> controller: existing or revised local radio link, TBD
```

- The controller owns the state machine, sensor validation, interlocks, relay
  outputs, clock, and decisions. The screen sends requests and displays
  acknowledged status; it is not the safety controller.
- RS485 is the preferred wired touchscreen link and requires no network.
  Specify a protocol for status, settings, start/stop, acknowledgements,
  sequence/retry handling, and link-loss indication.
- Preserve the distinction between an operator at the unit and a remote
  radio/phone command: remote Recharge remains prohibited and remote starts
  must not arm Auto Recharge. Define and verify the local-panel trust boundary.
- A lost display link must not disable sensor monitoring or safety functions.
  STOP needs acknowledgement and a separate dependable local means to stop.
  Decide and test the behavior on loss of the display link.
- A Heltec may remain as a radio-only bridge. The long-range LoRa/MeshCore path
  is a future integration, not something established by this discussion.

## Direct sensors: preliminary pin feasibility

Waveshare board pinout:
https://www.waveshare.com/wiki/ESP32-S3-ETH-8DI-8RO

The ESP32-S3 has two hardware I2C controllers. This is a proposed allocation,
not an electrically verified wiring diagram:

| Function | Candidate GPIO | Notes |
| --- | --- | --- |
| First SHT40 | SDA 42, SCL 41 | Shares onboard RTC and relay-expander I2C bus. |
| Second SHT40 | SDA 43, SCL 44 | Separate I2C bus; these are default UART0 pins. |
| Chamber thermistor | GPIO 1 | ADC1 input; retain a suitable 3.3 V divider. |
| HX711 pressure | GPIO 2 and GPIO 21 | Digital data and clock; confirm assignment. |
| Optional valve-current ADC | GPIO 3 | ADC1, but a strapping pin; verify boot behavior. |

The probes have the same I2C address, so they cannot simply share one
unmodified bus. An alternative worth investigating is an I2C multiplexer on
the second controller bus, giving each SHT40 a separate downstream channel and
keeping sensor wiring off the onboard relay/RTC bus. This adds a small module;
check fault isolation, bus recovery and timeout behavior rather than assuming
the multiplexer makes failures safe.

If a sensor on the onboard relay bus holds it low, relay commands could be
affected. Validate the complete failure mode and any independent heater
protection. GPIO 43/44 UART reassignment, USB programming/logging, 3.3 V
levels, pull-ups, sensor cable length, thermistor accuracy, HX711 wiring, and
pressure calibration all remain unverified. GPIO 19/20 are used for USB;
GPIO 45/47/48 are associated with the card slot. Do not assume unused pins
are available without checking the actual board and schematic.

## Header breakout

The internal expansion header is 2x14 at 2.54 mm. A short 28-conductor ribbon
to a DIN-rail screw-terminal breakout is attractive. Possible custom-assembled
parts researched:

- https://www.peconnectors.com/male-idc-headers-plugs-.100/hws15893/
- https://www.bipom.com/products/us/4379948.html (DTB3528V1-DIN)

The breakout has a 0.6-inch DIP footprint, not the controller's 2x14 header
spacing. A suitable 2x14 female IDC connector, ribbon, and IDC-to-DIP transition
would need assembly, and the breakout likely needs soldering. This is not a
verified plug-and-play assembly. Check physical clearance, case exit, strain
relief, signal mapping with a continuity meter, and separation from mains.

## Display direction

The current 4.3-inch Type B display could be a remote UI over its built-in
RS485, but its dim sweeps/color flashes remain unresolved. Moving control
away may reduce workload; it is not proof the glitch will disappear. Notes
mention a 12 MHz pixel-clock experiment that has not been validated.

The user prefers a **wide screen without another communications module** and
wants to eliminate the display-glitch concern. A promising candidate, not yet
an explicitly final purchase decision:

**Waveshare ESP32-P4-WIFI6-Touch-LCD-7B, standard version, SKU 32510**
https://www.waveshare.com/esp32-p4-wifi6-touch-lcd-7b.htm

It is a 7-inch 1024x600 landscape capacitive touchscreen with MIPI DSI and
onboard RS485. No separate RS485 adapter is needed. It has a different display
path, but glitch-free behavior has not been verified. Confirm enclosure fit,
display power, connector pinout and temperature suitability. The screen
firmware, display driver, layout and touch handling will require porting to
ESP32-P4; Waveshare recommends ESP-IDF, although its repository also provides
Arduino examples. Existing UI uses LVGL 8.3 and 800x480.

There is no requirement to use Waveshare for both devices: RS485 permits a
different vendor if its hardware and software are suitable. One alternative
identified is VIEWE's 7-inch ESP32-P4 MIPI-DSI/RS485 display:
https://www.displaywiki.com/products/esp32-p4-wifi6-7inch-1024x600-touch-uart-display-hmi/
Its suitability and support have not been independently validated.

## Software and validation

Most existing cycle logic, stop codes and host scenarios are candidates for
reuse, not guaranteed drop-in. Adapt the relay and RTC drivers and bring the
Heltec sensor and probe-heater logic onto the controller. Existing probe-heater
operations can block for about a second on the sensor node; direct acquisition
must not delay controller safety or STOP handling.

The current touchscreen directly accesses controller objects, settings and
diagnostics; splitting it into a separate UI needs a new communication
boundary and changes beyond swapping the display driver. Keep the existing
remote-command authorization and safety invariants.

Develop alongside the existing system. Validate sensor loss, stale readings,
I2C faults, relay state on boot/reset and failed writes, watchdog response,
display disconnect/reconnect, STOP, thermal protections, vent pressure, and
complete dryer/recharge sequences before switching over. The current mechanical
thermal fuse remains a hardware backstop. Any proposed extra independent
heater cutoff requires proper design and verification.

An earlier rough estimate was several focused days of coding plus several
days of integration and testing, potentially 1-3 weeks elapsed depending on
hardware results and long recharge tests. This is an estimate, not a promise.

**Never flash a board or start/stop a bench test without the user's explicit
instruction.** Do not change safety thresholds, relay mapping, or sensor
calibration without the user's decision.

## 2026-11-29: decisions and wiring plan for the 8DI-8RO

Decided by the user:
- Sensors move from the Heltec sensor node straight to the 8DI-8RO header. The working sensor node stays as it is
  (restore point). The existing radio bridge Heltec (MAC 10:BD:A3:5A:7C:94) keeps the radio role.
- No valve shunt. The vent pressure check covers every valve failure it could (a shunt only shows coil power).
- New desiccant chamber: 3 in x 12 in (about 10 in usable, about 2 lb silica gel beads), 500 W mat. The plan is an
  unlimited-time recharge on it from beads left out for weeks (worst case).

Restore point: git tag `v1-beta-restore-20261129` (commit a6d69e5), flashed to the Waveshare (COM4) and sensor node
(COM10) on 2026-11-29 23:04, hashes verified. Images and instructions in
`Documents\AeroSentry firmware backups\2026-11-29-restore-point-v1-beta-a6d69e5`; the pre-flash images (older build,
with saved settings) are in `...\2026-11-29-before-flash`.

Header pins, from Waveshare's header image only (not checked against a schematic or with a meter):

| Signal | GPIO | Header pin | Note |
|---|---|---|---|
| Chamber NTC | 1 | 23 | ADC1. Same divider as now: 3V3 -- NTC -- GPIO 1 -- 10k -- GND |
| HX711 DOUT | 2 | 25 | HX711 on 3.3 V only |
| HX711 SCK | 21 | 22 | |
| To-Engine SHT40 SDA / SCL | 47 / 48 | 26 / 28 | SD card lines: leave the SD slot empty |
| From-Engine SHT40 SDA / SCL | 43 / 44 | 13 / 15 | UART0 pins; the ROM prints boot text on 43 at reset |
| Spare | 3 | 27 | ADC1, strapping pin (only matters if a JTAG eFuse is burned) |
| 3V3 | | 9, 10, 17, 18 | |
| GND | | 3, 6, 8, 11, 12, 19, 20 | |
| Do not use | 0, 19, 20, 41, 42, 45 | 21, 7, 5, 14, 16, 24 | BOOT, USB, onboard I2C (relays and RTC), strapping |

The two probes stay on separate wires. The ESP32-S3 has two I2C controllers and the onboard bus (41/42) uses one,
so the firmware will share the second controller between the two probe buses (re-pin before each read).

Relay order (same order as the current K2-K8; confirmed by the user 2026-11-29): RO1 pump, RO2 heater mat, RO3 case fan,
RO4 To-Engine valve (dump), RO5 From-Engine valve (intake), RO6 AUX engine heater, RO7 AUX accessory, RO8 spare.
**Superseded 2026-12-10** (see the 2026-12-10 section below): RO6 panel power, RO7 AUX engine heater, RO8 AUX accessory.
Every load COM -> NO.

Unverified before power-up: the board's DC input range (read the label), the relay state at power-up (TCA9554 pins
start as inputs, expected off), and whether the Type-C port is native USB (the header image suggests it). The first
firmware should be run with no loads connected.

Update 2026-12-03: all three checked. DC input label 7-36 V (the user will feed 12 V). Relays stay off at power-up.
The Type-C is native USB. Results in docs/PROJECT_NOTES.md (2026-12-03). The sensor plan has since moved to I2C
(TCA9548A mux, ADS1115, DFRobot SEN0343); the direct-pin table above is superseded for the sensors.
Power for the sensors from the board (user plan): 3V3 and GND from the header suit every planned sensor (SHT40,
TCA9548A, ADS1115 and the LWLP5000 die are 3.3 V parts; the LWLP5000 itself is 3.6 V max). Unverified: whether the
header has a 5 V pin and how much current the board's 3V3 can spare.

## 2026-12-04: I2C sensor wiring plan (user agreed; supersedes the direct-pin sensor table above)

| Signal | GPIO | Header pin | Note |
|---|---|---|---|
| Sensor bus SDA / SCL | 1 / 2 | 23 / 25 | Second I2C controller, 100 kHz. Pull-ups to 3V3 only |
| TCA9548A RESET | 21 | 22 | Active low, 10k pull-up to 3V3; firmware can reset a stuck bus |
| Free | 3, 43, 44 | 27, 13, 15 | 43 carries ROM boot text at reset |
| SD card | 47, 48 | 26, 28 | Kept for the logger (user, 2026-12-04) |

TCA9548A at 0x70 (A0-A2 to GND) is the only device on the main side. Channels: 0 To-Engine SHT40, 1 From-Engine
SHT40, 2 ambient (SHT40 or SHT31, user still choosing; mount away from the unit's heat), 3 SEN0343 alone (address
0x00), 4 ADS1115 (ADDR to GND, 0x48), 5-7 spare. ADS1115: 3V3 - NTC - A0 - 10k - GND, and A1 to 3V3 (as built 2026-12-09: AGND - NTC - A0 - 10k - AVDD, see below; ratio
cancels the supply). SEN0343 on 3V3 unless its board says 5 V is fine; port T (high) to the tee, bottom port open,
sensor above the tee. Flyback diodes across the pump and both valve coils. Header pins unverified (image only).
Bring-up firmware for this plan: bringup/8di8ro (builds; not flashed or run against hardware yet).

Mux board chosen (user, 2026-12-04): "I2C Expansion Board" TCA9548A with a RESET pin. Its schematic: R1 10k pull-up on
RESET, R2/R3 10k pull-ups on the input SDA/SCL to VCC, A0-A2 set by SW1-SW3 (set all to GND = 0x70), channel headers
J1-J8 = GND, VCC, SCL, SDA with NO pull-ups on the channels. Wiring: VCC to 3V3, SDA GPIO 1, SCL GPIO 2, RESET GPIO 21.
J1 ch0 To-Engine, J2 ch1 From-Engine, J3 ch2 ambient, J4 ch3 SEN0343, J5 ch4 ADS1115.
Channel pull-ups (user decision): none added for now, to keep assembly simple; the SHT40 probes have a small board in
the housing that likely carries them. Through the mux a channel high may only reach about 2.4-2.6 V without its own
pull-up (SHT40 needs about 2.3 V). If a channel reads unreliably (missed readings, CRC errors, scan gaps), the first
fix is 10k SDA and SCL to 3V3 on that channel.

## 2026-12-09: thermistor as built (user decision: firmware follows the wiring)

Board is the Adafruit ADS1115 (rev C). Its header labels A+ = AVDD (3V3 through a ferrite) and A- = AGND. As built:
A- -- NTC (100k, B3950) -- A0 -- 10k -- A+. The NTC is on the LOW side, the mirror of the plan above, so the
firmware computes NTC = 10k * r / (1 - r) with r = A0 / A1. Same resolution and the same open/short detection either
way. A1 must be tied to A+ for the ratio; on 2026-12-09 it read 0.72 V (not connected).

## 2026-12-10: relay map change and e-stop (user decisions)

Relay map (user, 2026-12-10; the 12 V loads grouped for cleaner wiring):

| Relay | Load | Contact |
|---|---|---|
| RO1 | Pump | COM -> NO |
| RO2 | Heater mat | COM -> NO |
| RO3 | Case fan | COM -> NO |
| RO4 | To-Engine valve (dump), 12 V | COM -> NO |
| RO5 | From-Engine valve (intake), 12 V | COM -> NO |
| RO6 | 4.3 panel 12 V supply | COM -> **NC**: relay off = panel powered. The controller switches it on for a few seconds to power-cycle a dead panel (docs/RS485_PANEL_LINK.md section 7). |
| RO7 | AUX engine heater | COM -> NO, never driven by the firmware yet |
| RO8 | AUX accessory | COM -> NO, never driven by the firmware yet |

E-stop (user, 2026-12-10): a hardware e-stop that kills all power, AC and DC, to the whole system, controller
included. Nothing is wired to the 8DI-8RO's inputs for it. Firmware sees an e-stop as a power loss: at the next boot
everything starts off and a cycle that was running is reported as S18 CONTROLLER_RESTART (power lost during a cycle).

