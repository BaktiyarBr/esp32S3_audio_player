# 023-now-playing-screen results
A-1 | PASS | specs/tickets/023-now-playing-screen/evidence/A-1.txt
A-2 | PASS | specs/tickets/023-now-playing-screen/evidence/A-2.txt
E-1 | PASS | specs/tickets/023-now-playing-screen/evidence/E-1.png (E-1.txt): differs from the golden only in the two battery digits (board 91 %, golden 76 %), x=66..75, y=1..6
E-2 | PASS | specs/tickets/023-now-playing-screen/evidence/E-2.png (E-2.txt): shown cover crc32=dab92873 equals the one from `tags`
E-3 | PASS | specs/tickets/023-now-playing-screen/evidence/E-3.txt, E-3.png (before, V20), E-3-2.png (after: paused, V22)
E-4 | PASS | specs/tickets/023-now-playing-screen/evidence/E-4.txt
E-5 | PASS | specs/tickets/023-now-playing-screen/evidence/E-5.png (E-5.txt)
E-6 | HUMAN | left to the user: how both layouts look on the LCD while music plays, commands below
E-7 | PASS | specs/tickets/023-now-playing-screen/evidence/E-7.txt
R-1 | PASS | specs/tickets/023-now-playing-screen/evidence/R-1.txt
R-2 | PASS | specs/tickets/023-now-playing-screen/evidence/R-2.txt

All board checks ran on build 77df607, E-3 starting at volume 20. Full board logs:
evidence/board-call1.log (E-5, R-2, E-1, E-2) and evidence/board-call2.log (E-3).

## Extra measurements (specs/tickets/023-now-playing-screen/evidence/extra-measurements.txt)

Taken with a temporary probe that is not committed.

- UI task free stack: at least 2552 of 6144 bytes, with both layouts, the menu and a toast.
- Internal heap: 144163 bytes free idle after boot; 79931 playing the first track with its
  cover; 79551 after 10 track changes with covers; 143963 after stop, and the same after a
  further run. No sign of growth.
- A 4000x4000 folder cover decoded in about 1.6 s while 192 kHz / 24 bit FLAC played:
  underruns=0, and the thumbnail equals `tools/dither_ref.py` (crc32=9ba1a2ab).

## Left to the user (HUMAN, E-6): how the screens look

Run from the project root when no agent is using the board (needs the fixture pack on the card):

    cd firmware/aka_walkman
    . ~/lib/esp-idf/export.sh
    tools/hwlog.sh -f 100 "vol 20" "play /sdcard/test/tag_vorbis.flac" "ui show now" "@wait 30" "ui key enc long" "@wait 30" "ui key enc long"

The text layout shows for about 30 s, then the dense layout with the cover for about 30 s,
then the text layout again. Compare with the mockups in docs/features.md section 12 and check
that the cover (a dark disc on a gradient, a white square at the top left) is recognisable.

By hand: play something, turn the knob (volume), push it (pause), press MX2 / MX3, and hold
the knob for 0.7 s to switch the layout (holding it for 3 s powers the player off).

## Follow-ups and known limits

- Follow-up: the screen learns the path of the playing file through a link-time wrap of the
  private `aka_player_report_describe`, marked TEMPORARY in aka_np_port.c and CMakeLists.txt.
  Replace it with a public "current path" call in aka_player, or have the player publish the
  tags and cover in its session.
- A damaged file shows no error text on this screen.
- A track skipped to while the previous large cover is still decoding shows its file name
  until that decode ends.
- At boot there is a very small window in which one track's tags and cover can be missed
  until the next track starts (review finding, low).
