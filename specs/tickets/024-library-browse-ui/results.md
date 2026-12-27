# 024-library-browse-ui results
A-1 | PASS | specs/tickets/024-library-browse-ui/evidence/A-1.log
A-2 | PASS | specs/tickets/024-library-browse-ui/evidence/A-2.log
E-1 | BLOCKED | needs the 500-track library, which is not on the card; on 33 tracks the header is "ALBUMS     1/2" and the first row "Test Album" is inverted; the 500-track golden passes on the host (specs/tickets/024-library-browse-ui/evidence/E-1.log). FR-1: the genres list is shown but a genre cannot be opened, aka_library has no query for it
E-2 | FAIL | "play: start" appears, but queue list holds 32 of the 33 tracks: one file has a 268-byte path, over AKA_QUEUE_PATH_MAX (256) in aka_player, which this ticket must not change (specs/tickets/024-library-browse-ui/evidence/E-2.log)
E-3 | PASS | specs/tickets/024-library-browse-ui/evidence/E-3.log
E-4 | PASS | specs/tickets/024-library-browse-ui/evidence/E-4.log
E-5 | PASS | specs/tickets/024-library-browse-ui/evidence/E-5.log
E-6 | PASS | specs/tickets/024-library-browse-ui/evidence/E-6.log
E-8 | PASS | specs/tickets/024-library-browse-ui/evidence/E-8.log
E-7 | PASS | specs/tickets/024-library-browse-ui/evidence/E-7.log
R-1 | PASS | specs/tickets/024-library-browse-ui/evidence/R-1.log
R-2 | PASS | specs/tickets/024-library-browse-ui/evidence/R-2.log

## Left to the user (HUMAN): how the screens look
Run when no agent is using the board:

    cd firmware/aka_walkman
    . ~/lib/esp-idf/export.sh
    idf.py -p /dev/ttyUSB0 flash monitor

At the `aka>` prompt type one line at a time and look at the LCD; turn and push
the knob, hold it for a menu, press MX4 to go back. Ctrl+] leaves the monitor.
The volume starts at -30 dB.

    lib scan
    ui show library
    ui show albums
    ui show tracks
    ui show folders
    ui show search
    queue add /sdcard/test.flac
    ui show queue
    ui show playlists
    ui show favourites
    ui show genres

Judge: rows readable, the selected row clearly inverted, the context menu in the
small font readable, the character picker usable.

## Measured on the board
- UI task stack, 6144 bytes: lowest free 1928 (evidence/extra-stack.log).
- Internal heap: 187255 bytes free idle, 123199 while playing 24/192 and the
  same after each of three rounds of opening every screen, 187231 after stop.
  The screens keep about 60 KB of PSRAM after first use; it does not grow
  (evidence/extra-heap.log).
- Playback while browsing: underruns=0 at 44.1 kHz for about 150 s and at 24/192
  for 40 s (evidence/extra-heap.log, evidence/extra-playback.log).

## Left on the card
An empty /sdcard/.aka/fav.txt and an empty /sdcard/Playlists folder, made by
these tests (neither existed before; the console cannot remove files). Every
favourite and playlist the tests added was removed.
