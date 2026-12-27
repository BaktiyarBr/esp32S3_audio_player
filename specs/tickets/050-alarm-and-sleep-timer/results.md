# 050-alarm-and-sleep-timer results
A-1 | PASS | firmware build of the code at 6e60fa2 exit 0, 0 compiler warnings in main/ and components/aka_*; image 2724688 bytes
A-2 | PASS | host tests: ctest 166/166, with aka_clock test_engine (40), test_text (8), test_commands (4) and aka_screen_alarm test_alarm_screens (11)
E-1 | PASS | aka_clock test_engine: test_fade_levels (40, 20, 0 at 4:30, 4:45, 5:00, then pause), test_end_of_track
E-2 | BLOCKED | waiting for the board turn (.job/board/turn.sh)
E-3 | PASS | aka_clock test_engine: test_fires_once_on_its_day, test_snooze_fires_again, test_stop_cancels, test_stops_after_60_minutes, test_two_at_the_same_minute
E-4 | BLOCKED | waiting for the board turn
E-5 | BLOCKED | waiting for the board turn; on the host, test_commands: test_time_not_set gives "time not set"
E-6 | HUMAN | wake from sleep and listening are left to the user
E-7 | BLOCKED | waiting for the board turn; on the host, firmware/aka_walkman/tests/golden/alarm_screen.txt shows "needs power on"
E-8 | PASS | aka_clock test_engine: test_local_seven_across_the_spring_change, test_local_seven_across_the_autumn_change
R-1 | PASS | the host tests from before still pass (same run as A-2, 166/166)
R-2 | BLOCKED | waiting for the board turn
