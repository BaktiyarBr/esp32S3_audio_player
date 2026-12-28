# 050-alarm-and-sleep-timer results
A-1 | PASS | build of 98fb8c7 exit 0, 0 compiler warnings; image 2724816 bytes
A-2 | PASS | host tests: ctest 166/166, with aka_clock test_engine (40), test_text (8), test_commands (4) and aka_screen_alarm test_alarm_screens (11)
E-1 | PASS | aka_clock test_engine: test_fade_levels (40, 20, 0 at 4:30, 4:45, 5:00, then pause), test_end_of_track
E-2 | PASS | specs/tickets/050-alarm-and-sleep-timer/evidence/sleep.log: `sleep: stops at` twice, `play: event paused` 61.4 s after `play: start`; DAC volume falls from -46.5 to -73.5 dB over the last 30 s; `sleep: power off (dry)`
E-3 | PASS | aka_clock test_engine: test_fires_once_on_its_day, test_snooze_fires_again, test_stop_cancels, test_stops_after_60_minutes, test_two_at_the_same_minute
E-4 | PASS | specs/tickets/050-alarm-and-sleep-timer/evidence/alarm.log: synced=1, `alarm: fire` at the set minute, `play: start` at vol=0, 60 fade steps up to 30; DAC volume -80 to -30 dB and VU bars up to 63 px. Also the built-in tone (out of light sleep) and a radio station, neither above -30 dB
E-5 | PASS | specs/tickets/050-alarm-and-sleep-timer/evidence/boot.log: `ERR time not set`
E-6 | HUMAN | nobody wore headphones (none plugged in). Waking from light sleep and an injected snooze key are in evidence/alarm.log; hearing it and a real key press are left to the user
E-7 | PASS | specs/tickets/050-alarm-and-sleep-timer/evidence/boot-lcd1.png: the Alarm screen's last row reads `needs power on`
E-8 | PASS | aka_clock test_engine: test_local_seven_across_the_spring_change, test_local_seven_across_the_autumn_change
R-1 | PASS | the host tests from before still pass (same run as A-2, 166/166)
R-2 | PASS | specs/tickets/050-alarm-and-sleep-timer/evidence/boot.log: `aka_walkman: boot ok` once, no Guru Meditation, abort() or panic
