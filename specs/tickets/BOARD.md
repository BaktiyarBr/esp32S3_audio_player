| # | Title | Status | Mode | Runs |
|---|---|---|---|---|
| 001 | ESP-IDF project skeleton, board pins and hardware log tool | done | solo | alongside |
| 002 | SD test fixture pack generator | done | solo | waits for 001: needs the skeleton for its build and test checks |
| 003 | SD card driver and FAT/exFAT mount | done | solo | waits for 001, 002: needs skeleton, pins, core services, fixture pack |
| 004 | Serial command console | done | solo | waits for 001: needs skeleton, pins, core services |
| 005 | CS43131 DAC driver | done | solo | waits for 004: needs console |
| 006 | Audio output engine (I2S, buffers, click-free switching) | done | solo | waits for 005: needs DAC driver |
| 007 | Power hardware: KILL line, charger and fuel gauge | done | solo | waits for 004: needs console |
| 008 | Decoder framework with WAV and AIFF | done | solo | waits for 003, 004: needs SD mount, console |
| 009 | FLAC decoder | done | solo | waits for 008: needs decoder framework |
| 010 | MP3 decoder | done | solo | waits for 008: needs decoder framework |
| 011 | AAC, ALAC and MP4 container decoder | done | solo | waits for 008: needs decoder framework |
| 012 | Ogg Vorbis, Opus and Matroska audio decoder | done | solo | waits for 009: needs FLAC |
| 013 | WavPack, APE and WMA decoders | done | solo | waits for 008: needs decoder framework |
| 014 | DSD (DSF/DFF) playback via DoP | done | solo | waits for 006, 008: needs audio engine and its hooks, decoder framework |
| 015 | Playback engine: queue, transport, playlists | done | solo | waits for 006, 007, 009: needs audio engine and its hooks, power key and fuel gauge, FLAC |
| 016 | Gapless playback | done | solo | waits for 010, 011, 015: needs MP3, AAC/ALAC, player and session interface |
| 017 | Tags and cover art | done | solo | waits for 008: needs decoder framework |
| 018 | Library index and search | done | solo | waits for 017: needs tags and cover |
| 019 | DSP: volume curve, ReplayGain and parametric EQ | done | solo | waits for 015, 017: needs player and session interface, tags and cover |
| 020 | Nokia 5110 LCD driver | done | solo | waits for 004: needs console |
| 021 | Input: encoder, keys and buttons | done | solo | waits for 007: needs power key and fuel gauge |
| 022 | UI framework and widgets | done | solo | waits for 006, 020, 021: needs audio engine and its hooks, LCD, input |
| 023 | Now playing screen | done | solo | waits for 019, 022: needs DSP and volume, UI framework |
| 024 | Library browse, queue and favourites screens | done | solo | waits for 015, 018, 022: needs player and session interface, library, UI framework |
| 025 | Settings menu, persistence and resume | done | solo | waits for 016, 019, 022: needs gapless option, DSP and volume, UI framework |
| 026 | Extra screens: splash, VU meter, source picker, warnings | done | solo | waits for 015, 022: needs player and session interface, UI framework |
| 027 | Power saving and low-battery policy | done | solo | waits for 025, 026: needs settings registry, event, progress and error screens |
| 028 | Boot self-test, system info, crash log and fault recovery | done | solo | waits for 026: needs event, progress and error screens |
| 029 | OTA update, recovery app and SD card update | done | solo | waits for 026: needs event, progress and error screens |
| 030 | BLE core, pairing manager and BLE DFU | done | solo | waits for 025, 029: needs settings registry, OTA |
| 031 | USB OTG wiring feasibility report | done | solo | waits for 001: needs the skeleton for its build and test checks |
| 032 | USB mass storage of the SD card | done | solo | waits for 018, 031, 035: needs library, USB verdict, mode manager |
| 033 | USB audio device (DAC mode) for iPhone 15+ and computers | done | solo | waits for 031, 035: needs USB verdict, mode manager |
| 035 | Runtime mode manager | done | solo | waits for 025, 026: needs settings registry, event, progress and error screens |
| 036 | Wi-Fi manager, setup portal, mDNS and time | done | solo | waits for 035: needs mode manager |
| 037 | Web UI, file upload, OTA over Wi-Fi and WebDAV share | done | solo | waits for 029, 036: needs OTA, Wi-Fi |
| 038 | AirPlay receiver (iPhone audio sink over Wi-Fi) | done | solo | waits for 023, 036: needs now-playing screen, Wi-Fi |
| 039 | Multi-room playback (AirPlay 2 groups with PTP timing) | ready | solo | waits for 038: needs AirPlay |
| 040 | DLNA/UPnP media renderer | done | solo | waits for 041: needs HTTP source |
| 041 | Internet radio and HTTP stream player | done | solo | waits for 012, 036: needs Vorbis/Opus, Wi-Fi |
| 042 | Squeezelite / Lyrion Music Server client | done | solo | waits for 012, 036: needs Vorbis/Opus, Wi-Fi |
| 043 | Snapcast client | done | solo | waits for 012, 036: needs Vorbis/Opus, Wi-Fi |
| 044 | MPD client mode | done | solo | waits for 023, 041: needs now-playing screen, HTTP source |
| 045 | Spotify Connect receiver (optional) | done | solo | waits for 012, 036: needs Vorbis/Opus, Wi-Fi |
| 046 | iPhone media remote and notifications over BLE (AMS and ANCS) | done | solo | waits for 023, 030: needs now-playing screen, BLE core |
| 047 | Scrobbling to Last.fm and ListenBrainz | done | solo | waits for 036: needs Wi-Fi |
| 048 | Podcast and audiobook mode | done | solo | waits for 011, 024: needs AAC/ALAC, browse screens |
| 049 | Lyrics display (.lrc and embedded) | done | solo | waits for 023: needs now-playing screen |
| 050 | Alarm clock and sleep timer | done | solo | waits for 027, 041: needs sleep states, HTTP source |
| 051 | Headphone detect, automatic gain and per-headphone EQ profiles | done | solo | waits for 025: needs settings registry |
| 052 | Developer tooling, CI file and GPL compliance | done | solo | waits for 001, 002, 003, 004, 005, 006, 007, 008, 009, 010, 011, 012, 013, 014, 015, 016, 017, 018, 019, 020, 021, 022, 023, 024, 025, 026, 027, 028, 029, 030, 031, 032, 033, 035, 036, 037, 038, 039, 040, 041, 042, 043, 044, 045, 046, 047, 048, 049, 050, 051, 053: reformats every component, runs last |
| 053 | Hidden animation behind the Konami code | done | solo | alongside |
| 054 | Screen looks: type, drawing kit, settings, menu | done | solo | alongside |
| 055 | Now playing, visualizer and system pictures in both looks | ready | solo | waits for 054: needs the kit and both looks |
| 056 | All other screens in both looks | ready | solo | waits for 054: needs the kit and both looks |
| 057 | Jump by letter, and removal of the old text look | ready | solo | waits for 055, 056: every screen must be on the kit first |
| 058 | Hold MX1 for the source picker, SW5 no longer used | ready | solo | waits for 055, 056, 057, 059: change the same screens, docs and input code |
| 059 | MX key layout: previous, next, play/pause, menu | ready | solo | alongside |
