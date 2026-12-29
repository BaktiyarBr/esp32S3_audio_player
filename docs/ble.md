# Bluetooth LE: pairing and firmware update

The player speaks Bluetooth LE only (the ESP32-S3 has no Classic Bluetooth, so
no audio over Bluetooth). Bluetooth is **off** until you turn it on, and it is
remembered across restarts. While it is off the stack uses no heap.

## Turning it on

- Main menu, `Bluetooth`, push on the first row, or
- Settings, `Bluetooth`, or
- the console: `ble on` and `ble off`.

The player advertises as `aka_walkman` and prints its address
(`ble: address AA:BB:CC:DD:EE:FF`). With paired devices it first calls only the
last one for 10 s, then anyone.

Turning it on needs free internal RAM; if there is too little, it stays off
(`ERR no memory`). Stop playback and try again.

## Pairing

LE Secure Connections with a passkey: the player shows `PAIR 123456` and you
type those six digits on the other device. The player asks for pairing as soon
as a new device connects. Back on the pairing screen refuses it. A device that
has not paired 30 s after connecting (or after the passkey appeared) is
disconnected (`ble: pairing failed`); starting the pairing over does not give it
more time. It can connect again, so a stranger who keeps doing that can get in
the way: turning Bluetooth off ends it.

A phone may not list the player in its own Bluetooth settings (iOS shows only
some kinds of BLE devices there). Connect with a BLE app such as nRF Connect
instead; the passkey prompt follows.

Up to 8 devices stay paired. A ninth replaces the oldest. See and forget them in
the menu (`Paired`), or on the console:

```
ble list              ble: bond 1 AA:BB:CC:DD:EE:FF
ble forget 1
ble forget all
```

A factory reset forgets them all. After forgetting a device on the player,
remove the player on that device too.
A forgotten device is disconnected at once and has to pair again.

A device that has lost its side of a pairing can simply pair again, with a new
passkey; the old pairing stays on the player until the new one has succeeded
(if the player loses power in the middle of that new pairing, pair again).
Nothing from a pairing without a passkey is stored.

Anyone within range can connect while Bluetooth is on and make the passkey
screen appear. Without the passkey they get no further: the update service
needs a paired, authenticated link, and an update must also carry a valid
signature.

## Firmware update

The update is the signed pair of files of [ota.md](ota.md), sent over the air.
The same rules apply: the signature, the board and a newer version are required,
and the new firmware is on trial until it has run for 30 s. No card is needed.

Pair the computer once (Linux, `bluetoothctl`):

```
bluetoothctl
  agent KeyboardOnly
  default-agent
  scan le                     # until aka_walkman shows up
  pair AA:BB:CC:DD:EE:FF      # type the digits from the player's screen
  trust AA:BB:CC:DD:EE:FF
  disconnect AA:BB:CC:DD:EE:FF
```

Then, with the Python package `bleak` installed:

```sh
python3 firmware/aka_walkman/tools/ble_dfu.py AA:BB:CC:DD:EE:FF \
    out/aka_walkman.bin out/aka_walkman.sig
```

The player shows `Receiving`, then `Installing`, then restarts. Expect a few
minutes for a 1.8 MB image. Playback stops when the install begins. If the
connection drops, the tool connects again and goes on where it was.

## The update service

| | UUID | Access |
|---|---|---|
| Service | `7d2a0001-5c1e-4b8a-9f3e-a1c4b0e2d5f6` | in the scan response |
| Control | `7d2a0002-5c1e-4b8a-9f3e-a1c4b0e2d5f6` | write, read, notify |
| Data | `7d2a0003-5c1e-4b8a-9f3e-a1c4b0e2d5f6` | write, write without response |

All of it needs an authenticated, encrypted link. Numbers are little endian.
Ask for an ATT MTU of at least 249 (the player offers 256).

### Control writes

| Command | Bytes |
|---|---|
| start | `01`, u32 image size, 32 byte SHA-256 of the image, 32 byte version (NUL padded), 124 byte `.sig` file: 193 bytes |
| abort | `02` |
| finish | `03` |

The size and version of `start` must be the ones signed in the `.sig`. An image
that cannot be installed (board, version, size) is refused here, before anything
is sent.

### Data writes

`u32 offset`, `u16 CRC`, then 1 to 240 bytes of the image. The CRC is
CRC-16/CCITT-FALSE (polynomial 0x1021, start 0xFFFF) over the 4 offset bytes
followed by the data.

The player takes the image in order. A missing or damaged chunk is answered with
`resend` and the offset of the first byte that is not there; the sender goes on
from there. Chunks that were already on their way are ignored.

### Status (notify and read on control)

6 bytes: `u8 type`, `u8 code`, `u32 offset`.

| type | Meaning |
|---|---|
| 0 | idle |
| 1 | ready: send from `offset` |
| 2 | ack: `offset` bytes have arrived (at least every 16 chunks, and at the end) |
| 3 | resend from `offset` |
| 4 | installing, `code` is the percentage |
| 5 | done, the player restarts |
| 6 | error, `code` below |
| 7 | aborted |

A sender keeps at most a window (the tool: 32 chunks) unacknowledged, and after
some seconds of silence goes back to the last acknowledged offset: a lost
notification stalls nothing.

| code | Error |
|---|---|
| 1 | bad command |
| 2 | no update was started |
| 3 | another update is running |
| 4 | no memory |
| 5 | signature invalid |
| 6 | board mismatch |
| 7 | version not newer |
| 8 | size mismatch |
| 9 | image too large |
| 10 | SHA-256 mismatch |
| 11 | flash error |
| 12 | running image not confirmed yet |
| 13 | timed out |
| 14 | signature missing |
| 15 | other failure |

### Resume, abort and time-out

- After a disconnect, send the same `start` again within 60 s: `ready` carries
  the offset to go on from.
- A different `start` discards the partial image and begins anew.
- `abort`, turning Bluetooth off, or 60 s without progress discard it. The
  running firmware is untouched by any of this: nothing is written to flash
  before the whole image has arrived and its signature has been checked.

## Memory

The image is collected in PSRAM. The NimBLE host allocates from PSRAM and its
two tasks have their stacks there; the controller needs internal RAM while
Bluetooth is on. Linking Bluetooth in also costs about 15 KB of internal RAM,
also while it is off: 8.5 KB for the radio's PHY library, 2.3 KB for the
controller, 1 KB for the player's own Bluetooth code, and the rest mostly
interrupt-safe code of ESP-IDF. A build without
it: set `CONFIG_AKA_BLE=n` and `CONFIG_BT_ENABLED=n`.

Wi-Fi coexistence is off; a change that adds Wi-Fi has to turn it on again
(`CONFIG_ESP_COEX_SW_COEXIST_ENABLE` in `components/aka_ble/sdkconfig.defaults`).

## iPhone: media keys and notifications

With a paired iPhone connected, the player uses Apple's media service (AMS) and
notification center service (ANCS). Pair it as above; the iPhone then asks
whether the player may receive its notifications.

- `Phone` in the main menu pauses the player and shows what the iPhone plays on
  the now-playing screen. The keys control the iPhone: play/pause, previous,
  next, and the knob for its volume. The volume number on the screen stays the
  player's own. Starting a file on the player, or `Sources`, `Local SD`, gives
  the keys back.
- `Phone idle` means that the iPhone plays nothing, or none is connected.
- Calls and messages show for 5 s with the app's name; any key closes the
  notice. A message does not replace a ringing call's notice, it follows it. `Call alert`, `Msg alert`, `Mail alert` and `Other alert` in the
  settings menu choose what is shown (mail and other are off at first).
- The knob does nothing on the iPhone in the direction in which the player's own
  volume is already at its end (0 or 100).

```
ble ams            ble: ams on
ble ams off        no media keys and no notifications; frees their memory
ble ams on
ble ams like       also `dislike`, if the app on the iPhone offers it
```

Names and texts of notifications are never written to the serial log or the SD
card. `CONFIG_AKA_ANCS_LOG_TEXT` (off by default) writes them to the serial log
for debugging.

