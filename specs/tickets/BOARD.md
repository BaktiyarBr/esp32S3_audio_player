| # | Title | Status | Mode | Runs |
|---|---|---|---|---|
| 001 | ESP-IDF project skeleton, board pins and hardware log tool | ready | solo | alongside |
| 002 | SD test fixture pack generator | ready | solo | alongside |
| 003 | SD card driver and FAT/exFAT mount | ready | solo | waits for 002, 001: needs the skeleton and pin map |
| 004 | Serial command console | ready | solo | waits for 001: needs the skeleton |
| 005 | CS43131 DAC driver | ready | solo | waits for 001, 004 |
| 006 | Audio output engine (I2S, buffers, click-free switching) | ready | solo | waits for 005: needs the DAC driver |
| 007 | Power hardware: KILL line, charger and fuel gauge | ready | solo | waits for 001, 004 |
| 008 | Decoder framework with WAV and AIFF | ready | solo | waits for 002, 001, 004: needs skeleton and console |
| 009 | FLAC decoder | ready | solo | waits for 002, 008: needs the decoder framework |
| 010 | MP3 decoder | ready | solo | waits for 002, 008: needs the decoder framework |
| 011 | AAC, ALAC and MP4 container decoder | ready | solo | waits for 002, 008: needs the decoder framework |
| 012 | Ogg Vorbis, Opus and Matroska audio decoder | ready | solo | waits for 002, 008: needs the decoder framework |
| 013 | WavPack, APE and WMA decoders | ready | solo | waits for 002, 008: needs the decoder framework |
| 014 | DSD (DSF/DFF) playback via DoP | ready | solo | waits for 002, 006, 008: needs the output engine and decoder framework |
| 015 | Playback engine: queue, transport, playlists | ready | solo | waits for 002, 006, 008, 009: needs output engine and decoders |
| 016 | Gapless playback | ready | solo | waits for 002, 015: same component |
| 017 | Tags and cover art | ready | solo | waits for 002, 008 |
| 018 | Library index and search | ready | solo | waits for 002, 017 |
| 019 | DSP: volume curve, ReplayGain and parametric EQ | ready | solo | waits for 002, 015 |
| 020 | Nokia 5110 LCD driver | ready | solo | waits for 004 |
| 021 | Input: encoder, keys and buttons | ready | solo | waits for 004 |
| 022 | UI framework and widgets | ready | solo | waits for 020, 021 |
| 023 | Now playing screen | ready | solo | waits for 002, 022 |
| 024 | Library browse, queue and favourites screens | ready | solo | waits for 002, 018, 022 |
| 025 | Settings menu, persistence and resume | ready | solo | waits for 002, 015, 019, 022 |
| 026 | Extra screens: splash, VU meter, source picker, warnings | ready | solo | waits for 002, 022 |
| 027 | Power saving and low-battery policy | ready | solo | waits for 007, 015 |
| 028 | Boot self-test, system info, crash log and fault recovery | ready | solo | waits for 002, 005, 007, 022 |
| 029 | OTA update, recovery app and SD card update | ready | solo | waits for 002, 001, 003, 022 |
| 030 | BLE core, pairing manager and BLE DFU | ready | solo | waits for 029, 022, 025 |
| 031 | USB OTG wiring feasibility report | ready | solo | alongside |
| 032 | USB mass storage of the SD card | ready | solo | waits for 002, 031, 035 |
| 033 | USB audio device (DAC mode) for iPhone 15+ and computers | ready | solo | waits for 031, 006, 035 |
| 034 | USB host: play to USB earphones or a USB DAC | ready | solo | waits for 031, 006, 035 |
| 035 | Runtime mode manager | ready | solo | waits for 025, 026 |
| 036 | Wi-Fi manager, setup portal, mDNS and time | ready | solo | waits for 035 |
| 037 | Web UI, file upload, OTA over Wi-Fi and WebDAV share | ready | solo | waits for 036, 029 |
| 038 | AirPlay receiver (iPhone audio sink over Wi-Fi) | ready | solo | waits for 002, 035, 036 |
| 039 | Multi-room playback (AirPlay 2 groups with PTP timing) | ready | solo | waits for 038 |
| 040 | DLNA/UPnP media renderer | ready | solo | waits for 002, 035, 036, 015 |
| 041 | Internet radio and HTTP stream player | ready | solo | waits for 002, 035, 036, 012 |
| 042 | Squeezelite / Lyrion Music Server client | ready | solo | waits for 035, 036 |
| 043 | Snapcast client | ready | solo | waits for 035, 036 |
| 044 | MPD client mode | ready | solo | waits for 041 |
| 045 | Spotify Connect receiver (optional) | ready | solo | waits for 035, 036, 012 |
| 046 | iPhone media remote and notifications over BLE (AMS and ANCS) | ready | solo | waits for 030 |
| 047 | Scrobbling to Last.fm and ListenBrainz | ready | solo | waits for 036, 015 |
| 048 | Podcast and audiobook mode | ready | solo | waits for 002, 015, 024 |
| 049 | Lyrics display (.lrc and embedded) | ready | solo | waits for 002, 023 |
| 050 | Alarm clock and sleep timer | ready | solo | waits for 027, 036, 015 |
| 051 | Headphone detect, automatic gain and per-headphone EQ profiles | ready | solo | waits for 005, 019 |
| 052 | Developer tooling, CI file and GPL compliance | ready | solo | waits for 051: reformats every component, run after all other tickets |
