# USB feasibility (ticket 031)

Can this board do USB audio, USB mass storage or USB host? Written from the design files on 2026-12-26.
Nothing on the board or in the KiCad files was changed.

Source tags used below: `net:N`, `sch:N`, `pwr:N` and `pcb:N` mean line N of `aka_walkman.net`,
`aka_walkman.kicad_sch`, `power.kicad_sch` and `aka_walkman.kicad_pcb`. Tags like `[S1]` are listed under
[Sources](#sources).

## Verdicts

USB full speed signals at 12 Mbit/s. What each mode gets out of that is lower:

| Mode | Verdict | Full-speed (12 Mbit/s) limit |
|---|---|---|
| USB device audio (player is a sound card) | **possible** as built | isochronous: 1023 bytes per 1 ms frame = 8.18 Mbit/s; with today's released TinyUSB this chip reaches only 48 kHz/24-bit or 96 kHz/16-bit |
| USB mass storage (PC sees the SD card) | **possible** as built | bulk: at most 19 × 64 bytes per frame = 1.22 MB/s; Espressif measures up to 0.93 MB/s on ESP32-S3 |
| USB host with a USB-C earphone (digital, with its own DAC) | **possible with a rework** (large, not recommended) | isochronous out: about 596 bytes per frame on this chip = 96 kHz/24-bit stereo |

A passive (analog "audio adapter mode") USB-C earphone is **not possible**: no analog audio reaches J2
(SBU pins unconnected, `net:15874`, `net:15885`; D+/D- go only to the S3).

"Possible" for the two device modes rests on the wiring and on the enumeration test in the ticket. Neither mode has
been built or tried yet. Both work better with the small [VBUS sense rework](#optional-rework-vbus-sense).

## Where D+ and D- go

The board has two USB-C ports with separate data lines. **J2 goes to the S3, J5 goes to the CP2102N.** They are
not shared, switched or bridged.

J2, native USB (`sch:12074`):

| Signal | Path | Sources |
|---|---|---|
| D+ | J2 A6/B6 → net `/USB_D+` → U7 (USBLC6-2SC6) pin 3 → pin 4 → net `/D+` → U3 pin 14, **IO20** | `net:13731`, `net:13174`, `sch:8986`, `sch:13052`, `sch:13854` |
| D- | J2 A7/B7 → net `/USB_D-` → U7 pin 1 → pin 6 → net `/D-` → U3 pin 13, **IO19** | `net:13754`, `net:13191`, `sch:9266` |
| CC1 / CC2 | R2 / R1, 5.1 kΩ to GND: device role only | `net:14577`, `net:14593`, `net:1761`, `net:1815` |
| VBUS | net `VUSB` → U6 (BQ25185 charger) IN, C9, C11, U7 pin 5 | `net:15758`, `sch:16870`, `pwr:10218` |

J5, USB-UART bridge (`sch:14657`):

| Signal | Path | Sources |
|---|---|---|
| D+ / D- | J5 → U15 (USBLC6-2SC6) → U16 (**CP2102N**) pins 4 and 5 | `net:14641`, `net:14664`, `net:15573`, `net:15590` |
| UART | U16 TXD → R13 (0 Ω) → `U0RXD` (IO44); U16 RXD ← R20 (0 Ω) ← `U0TXD` (IO43) | `net:15623`, `net:13687`, `net:15607`, `net:13709` |
| CC1 / CC2 | R8 / R5, 5.1 kΩ to GND | `net:14609`, `net:14625` |
| VBUS | net `VUSB_UART` → U15, R9/R10 divider (CP2102N's own VBUS pin), R56 (power-on) | `net:15809`, `net:15639`, `sch:15134` |

The PCB file puts the same nets on the pads of J2, U7 and U3 (`pcb:32751`, `pcb:24555`, `pcb:328`).

The data path through J2 works on the real board: a computer sees 303a:1001 (`/dev/ttyACM0`) with the same MAC
address as over J5 (ticket 031 `rd.md`, checked 2026-12-26; not re-run for this report).

`ESP32_S3.kicad_sch` is an old sheet that the root schematic does not include (the only sub-sheets are
`Audio.kicad_sch` and `power.kicad_sch`, `sch:20624`, `sch:20730`). It has its own reference designators and only one
USB-C port. Do not read USB wiring from it.

## VBUS sensing

**The S3 cannot sense VBUS.** No U3 pin is on `VUSB` or `VUSB_UART`, directly or through a divider
(`net:15758`, `net:15809`). The only divider, R9/R10, feeds the CP2102N (`net:15639`). The charger status pins
STAT1 and STAT2 are unconnected too (`net:16094`, `net:16105`), so they are no substitute.

Power behaviour that matters for USB:

- Plugging in **J2 does not switch the player on.** J2 VBUS only feeds the charger. Press the knob (U8, LTC2954)
  as usual (`net:13450`, `net:15385`, `net:15758`).
- Plugging in **J5 does switch the 3.3 V rail on:** `VUSB_UART` → R56 → D2 → U9 enable (`net:15809`, `net:14546`,
  `net:13777`, `pwr:8479`, `pwr:9790`).
- **J5 does not charge** and does not power U9. U9 runs from the charger's SYS output, fed by the battery or J2
  (`net:15385`). Flashing over J5 therefore needs a battery fitted or power on J2.

## Download mode

Three ways, none of which needs a change:

1. **J5, automatic** (the normal way). `idf.py -p /dev/ttyUSB0 flash` drives DTR/RTS; Q1 and Q3 (bases through
   R21 and R53) pull `CHIP_PU` through R55 and `GPIO0` through R54 (`net:13798`, `net:13842`, `net:14749`,
   `net:14824`, `net:13093`, `net:13506`, `sch:11161`, `sch:15290`). Works whatever the firmware does with USB.
2. **J2, automatic**, while the S3's USB-Serial/JTAG controller owns the USB pins (the hardware default, and the
   case with the current firmware, whose console is on UART0, `firmware/aka_walkman/sdkconfig.defaults:21-23`).
   esptool can reset the chip into download mode itself [S1].
3. **Buttons** (any port): hold **SW5** (BOOT, pulls IO0 low, `net:13506`), press and release **SW6** (reset, pulls
   `CHIP_PU` low, `net:13093`), release SW5. Needed on J2 once a firmware has handed the pins to USB-OTG and
   stopped responding [S1]. IO46 is unconnected (`net:15938`), which the boot strapping allows [S3].

Limits:

- The S3 has **one internal USB PHY** shared by USB-Serial/JTAG and USB-OTG [S2]. While a USB audio, storage or host
  mode runs, J2 is no longer a flashing or JTAG port. J5 keeps working.
- DFU through the ROM over J2 needs the `USB_PHY_SEL` eFuse burnt [S4]. That is irreversible; do not do it. The
  three ways above are enough.

## Mode details

### USB device audio: possible

Wiring needed: D+/D- to the S3 and CC pull-downs on the connector. Both are present.

The bus limit is not the tight one here. The chip's USB FIFO is small (256 words, 1 KB) [S5], and released TinyUSB
reserves room for **two** receive packets in it [S6]. That leaves about 390 to 416 bytes per packet for an audio-only
device (the range depends on whether DMA is on).

Stereo, per 1 ms frame (24-bit sent as 3 bytes; "packet" adds one sample pair for rate matching):

| Format | Packet bytes | Under the 1023-byte bus limit [S9] | Released TinyUSB | Newer sizing |
|---|---|---|---|---|
| 48 kHz / 16 | 196 | yes | yes | yes |
| 48 kHz / 24 | 294 | yes | yes | yes |
| 96 kHz / 16 | 388 | yes | yes, only just | yes |
| 88.2 kHz / 24 | 534 | yes | **no** | yes |
| 96 kHz / 24 | 582 | yes | **no** | yes |
| 176.4 and 192 kHz / 16 | 712 and 772 | yes | **no** | yes, only just |
| 176.4 kHz / 24 and up | 1068 or more | **no** | **no** | **no** |

- **Released TinyUSB** means 0.19 to 0.21, and the copies Espressif's `usb_device_uac` and `esp_tinyusb` components
  build with [S7]. Adding a serial port to the device uses more FIFO, and then 48/24 is the top.
- **Newer sizing** is TinyUSB's development branch, which reserves one packet and has room for about 780 bytes [S16].
  It is in no release up to 0.21.0.
- All of this is calculated from the source code. Nothing has been run.

**Ticket 033 needs a decision.** Its FR-1 asks for 88.2 and 96 kHz at 24-bit and 176.4 and 192 kHz at 16-bit. The
stock components cannot do those on this chip. Either use the newer TinyUSB sizing (or patch it) and test, or drop
those formats.

Also for ticket 033: `usb_device_uac` says it cannot suit Windows and Linux with one build, and needs a separate macOS
option [S17].

iPhone risk: the charger takes up to 500 mA from J2 VBUS whatever the USB side has negotiated (R4 = 18 kΩ,
`net:7058` [S8]). A computer port normally copes. An iPhone may refuse an accessory that draws this much. Untested.

### USB mass storage: possible

Same wiring as device audio. The SD card is on a 4-bit bus (`firmware/aka_walkman/main/board_pins.h`), so USB is the
bottleneck.

Espressif's ESP32-S3 figures [S10]: 0.57 MB/s read and 0.24 MB/s write with a 512-byte buffer, 0.93 MB/s both ways
with 8192 bytes. Use the large buffer. At 0.93 MB/s, 1 GB takes about 18 minutes, so a card reader is much faster
for a first fill.

Audio and storage use the same port and PHY, so only one can be active at a time. Do not hand the card back to the
player just because the bus is suspended; see [VBUS sense](#optional-rework-vbus-sense).

### USB host with a USB-C earphone: possible with a rework

Not possible as built, for two reasons: J2 has device-role pull-downs (R1, R2) and nothing on the board makes 5 V.

Exact change:

1. Remove **R1** and **R2** (5.1 kΩ pull-downs).
2. Fit **56 kΩ** from each CC net to the new 5 V rail: from the R2 pad on `Net-(J2-CC1)` (`net:14577`) and from the
   R1 pad on `Net-(J2-CC2)` (`net:14593`).
3. **Cut the `VUSB` track** on the back copper layer between J2 and the charger: the straight 0.5 mm segment from
   (146.9, 116.925) to (175.925, 116.925) mm (`pcb:51297`). It is the only track joining J2/U7/C11 to C9/U6.
4. To keep charging, **wire J5 VBUS (C51 pin 1, `net:15809`) to the charger input (C9 pin 1, `net:15758`)**.
   Charging then happens through J5 only.
5. Add a **5 V boost converter** (at least 500 mA, with current limit and true output disconnect) from
   `Net-(U6-SYS)` (C46, `net:15385`) to J2 VBUS (C11 pin 1, `net:15758`).
6. Wire the boost enable to **IO46** (U3 pin 16, unconnected, `net:15938`) with a pull-down, so it is off and IO46
   is low at boot [S3].

What it costs:

- **J2 stops being a normal device port.** With pull-ups on CC, a USB-C computer or iPhone will not treat the player
  as a device, so this trades away device audio and mass storage over a C-to-C cable. Keeping both needs a USB-C
  dual-role controller, which means a new board.
- VBUS is on whenever host mode is on; nothing watches the CC pins as a compliant Type-C host would.
- The boost converter runs from the battery.
- Firmware: the host driver supports only UAC 1.0 earphones [S11]. The default FIFO split allows just 128 bytes per
  frame out, less than 48/16 needs; `CONFIG_USB_HOST_HW_BUFFER_BIAS_PERIODIC_OUT` raises it to about 596 bytes [S12].

`docs/features.md:19-20` already puts USB host out of scope. This report agrees.

## Optional rework: VBUS sense

USB requires a self-powered device to watch VBUS, and Espressif says to use a GPIO for it [S13]. Without this, J2
still enumerates, but firmware cannot tell an unplug from a sleeping computer: both look like a suspended bus.

- Device audio (ticket 033): going idle when frames stop is harmless (`specs/tickets/033-usb-audio-device/rd.md:26`).
- Mass storage (ticket 032): **do not treat suspend as "host gone".** A sleeping computer still has the card mounted.
  If the player remounts it and writes, the card can be corrupted. Without VBUS sense, take the card back only when
  the host ejects it or the user switches mode. An unplug without eject then leaves the card with USB until the user
  switches mode [S14].

Change (two resistors and one wire):

- **68 kΩ** from J2 VBUS (`VUSB`, for example C11 pin 1, `net:15758`) to **IO3** (U3 pin 15, unconnected,
  `net:15916`).
- **100 kΩ** from IO3 to GND.

This gives about 2.6 V at 4.4 V VBUS, just above the S3's logic-high level (0.75 × 3.4 V), and 3.1 V at 5.25 V,
under the 3.4 V rail. Then set `self_powered` and `vbus_monitor_io = 3` in TinyUSB [S13].

IO3 is a strapping pin, but it only selects the JTAG source after the `STRAP_JTAG_SEL` eFuse is burnt [S15]. Do not
use IO46: held high it would block download mode [S3]. With the player off and J2 plugged in, the divider feeds
roughly 60 µA into the unpowered chip; check that against the datasheet before fitting.

## What could not be verified

The netlist is not ambiguous on any question above. The schematic connectivity was traced from `aka_walkman.kicad_sch`
and `power.kicad_sch` and matches it. What the files cannot show is whether the built board matches them: it already
has one hand-added wire (HP_DETECT, `.claude/project.md`, "Board facts"). A multimeter, power off and battery out, would settle:

| Check | Expected |
|---|---|
| J2 CC1 and CC2 to GND (through a USB-C breakout, or at R2 and R1) | 5.1 kΩ each |
| J2 VBUS to U6 pin 10 / C9 | continuity |
| J2 VBUS to J5 VBUS | open |
| J2 VBUS to U3 pins 15, 16 and 26 (IO3, IO46, IO45) | open, no resistor path |
| Before the host rework: the cut track, J2 VBUS to C9 | open after cutting |

Also not verified:

- No USB audio, storage or host firmware has run on this board; every throughput figure is a specification limit,
  a vendor measurement or a calculation.
- The USB 2.0 and USB Type-C points (1023 bytes, 19 bulk packets, 56 kΩ, how a Type-C host treats pull-ups and
  pull-downs on CC) are stated from knowledge of those specifications, not checked against their text.
- The 596-byte host figure assumes about 200 usable FIFO words on the ESP32-S3.
- Behaviour of an iPhone, of particular operating systems and of particular earphones.
- That the rework parts fit inside the enclosure.
- KiCad was not available, so nobody has compared these claims with the drawn schematic.

## Sources

Design files are cited inline. ESP-IDF paths are relative to `~/lib/esp-idf` (v6.1). Web sources were read on
2026-12-26 at the commit shown.

| Tag | Source |
|---|---|
| S1 | ESP-IDF `docs/en/api-guides/usb-serial-jtag-console.rst:59` (auto download), `:81` (manual) |
| S2 | [esp-usb `docs/en/usb_device.rst:67`](https://github.com/espressif/esp-usb/blob/0a9b6faa043c1112df9ae6ef72c7234c3ff9f932/docs/en/usb_device.rst#L67) |
| S3 | [esptool `docs/en/advanced-topics/boot-mode-selection.rst:64-86`](https://github.com/espressif/esptool/blob/0c7cc45fb2a35a8e3208f2079c146abe46739767/docs/en/advanced-topics/boot-mode-selection.rst#L64) |
| S4 | ESP-IDF `docs/en/api-guides/dfu.rst:16-18`, `usb-otg-console.rst:41-43` |
| S5 | [TinyUSB `dwc2_esp32.h:32`](https://github.com/hathach/tinyusb/blob/2d09fd9ba9179ce2ed3853a685d65bfbd35165a6/src/portable/synopsys/dwc2/dwc2_esp32.h#L32) |
| S6 | [TinyUSB as vendored by `esp_tinyusb` 3.0.1, `dcd_dwc2.c:262-264`](https://github.com/espressif/tinyusb/blob/6979667e71b682ffaae8b924b9e092d15bf0f073/src/portable/synopsys/dwc2/dcd_dwc2.c#L262); same formula in [TinyUSB 0.21.0, `:200-202`](https://github.com/hathach/tinyusb/blob/0.21.0/src/portable/synopsys/dwc2/dcd_dwc2.c#L200) |
| S7 | [`usb_device_uac/idf_component.yml`](https://github.com/espressif/esp-iot-solution/blob/060685dcf82e8def96cd3e8eae62a3368fac13cd/components/usb/usb_device_uac/idf_component.yml) (needs `espressif/tinyusb ^0.19.0~3`), [Espressif TinyUSB `release/v0.19`, `dcd_dwc2.c:178`](https://github.com/espressif/tinyusb/blob/c64589db1a2af04a6726f03744999d00fa70c892/src/portable/synopsys/dwc2/dcd_dwc2.c#L178) |
| S8 | `datasheets/BQ25185.pdf` page 16, table 8-1 (18 kΩ: 500 mA input limit, 4.2 V) |
| S9 | USB 2.0 specification, full-speed isochronous and bulk limits |
| S10 | [esp-usb `docs/en/usb_device.rst:514-531`](https://github.com/espressif/esp-usb/blob/0a9b6faa043c1112df9ae6ef72c7234c3ff9f932/docs/en/usb_device.rst#L514) |
| S11 | [esp-usb `host/class/uac/usb_host_uac/README.md:56`](https://github.com/espressif/esp-usb/blob/0a9b6faa043c1112df9ae6ef72c7234c3ff9f932/host/class/uac/usb_host_uac/README.md#L56) |
| S12 | [esp-usb `host/usb/Kconfig:46-73`](https://github.com/espressif/esp-usb/blob/0a9b6faa043c1112df9ae6ef72c7234c3ff9f932/host/usb/Kconfig#L46) |
| S13 | [esp-usb `docs/en/usb_device.rst:254-272`](https://github.com/espressif/esp-usb/blob/0a9b6faa043c1112df9ae6ef72c7234c3ff9f932/docs/en/usb_device.rst#L254) |
| S14 | ESP-IDF `examples/peripherals/usb/device/tusb_msc/README.md:31-35` |
| S15 | ESP-IDF `docs/en/api-guides/jtag-debugging/configure-other-jtag.rst:24`, `esp32s3.inc:132` |
| S16 | [TinyUSB development branch, `dcd_dwc2.c:264-290`](https://github.com/hathach/tinyusb/blob/2d09fd9ba9179ce2ed3853a685d65bfbd35165a6/src/portable/synopsys/dwc2/dcd_dwc2.c#L264) |
| S17 | [esp-iot-solution `usb_device_uac/README.md:17`](https://github.com/espressif/esp-iot-solution/blob/060685dcf82e8def96cd3e8eae62a3368fac13cd/components/usb/usb_device_uac/README.md#L17) |
