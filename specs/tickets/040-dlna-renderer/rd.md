# 040: DLNA/UPnP media renderer

**Status:** ready

## Summary
Make the player a UPnP AV MediaRenderer: discoverable by SSDP, accepts a stream URL from a control point (BubbleUPnP, foobar2000, VLC) and plays it.

## Why
Another standard way for phones and desktops to send audio over Wi-Fi.

## User stories
- As a listener, I want to cast from my phone or computer app over DLNA.

## Functional requirements
- **FR-1**: SSDP advertises `urn:schemas-upnp-org:device:MediaRenderer:1` with the friendly name from `device_name`; the device description XML lists AVTransport:1, RenderingControl:1 and ConnectionManager:1 services.
- **FR-2**: AVTransport actions `SetAVTransportURI`, `Play`, `Pause`, `Stop`, `Seek` (REL_TIME), `GetPositionInfo`, `GetTransportInfo`; RenderingControl `SetVolume`, `GetVolume`, `SetMute`; ConnectionManager `GetProtocolInfo` lists audio/flac, audio/mpeg, audio/mp4, audio/L16, audio/wav, audio/ogg.
- **FR-3**: The URL is opened with the HTTP source of ticket 041 (`aka_src_http_open`, redirects and chunked encoding handled) and played with `aka_player_play_src` (ticket 015) and logs `dlna: play url=<host/path> codec=<name>`; metadata (DIDL-Lite title/artist) is published through the session interface (ticket 015) and so shown on the display.
- **FR-4**: GENA events (`LastChange`) are sent on state changes to subscribers.
- **FR-5**: DLNA runs together with AirPlay in mode `airplay` and also alone.

## Non-functional requirements
- **NFR-1**: Start of playback within 2 s of `Play` on a local network.

## Edge cases & error handling
- URL unreachable: transport state `STOPPED` and `dlna: fetch failed <code>`.
- Unsupported format: `dlna: unsupported`, action error 714.

## Out of scope
- Serving the player's own library (MediaServer)

## Affected areas
- `firmware/aka_walkman/components/aka_dlna/`: new component

## Do not touch
- `firmware/player_250ohm/`, `firmware/kill_test/`, `firmware/backup/`: old sketches and images, reference only
- KiCad files (`*.kicad_*`, `production/`): hardware design is frozen for this ticket
- Secrets: never print or commit Wi-Fi passwords or API tokens; logs show `***`
- Every other component under `firmware/aka_walkman/components/` than `aka_dlna`: owned by other tickets

## Dependencies
- 015 (player and session interface)
- 025 (settings registry)
- 035 (mode manager)
- 036 (Wi-Fi)
- 041 (HTTP source)

## Decisions made
- **Agreed with the user**: Toolchain: plain ESP-IDF v6.1 (`idf.py`); New project `firmware/aka_walkman/` beside the old Arduino sketch, which stays untouched; Hardware checks are serial-log assertions plus host tests; listening and LCD-look checks are `human`
- **Decided by the ticket writer**: Control with `async_upnp_client` from a temporary Python venv for automated checks
