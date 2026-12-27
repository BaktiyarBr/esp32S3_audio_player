# 038-airplay-receiver results
A-1 | PASS | specs/tickets/038-airplay-receiver/evidence/A-1.txt
A-2 | PASS | specs/tickets/038-airplay-receiver/evidence/A-2.txt
E-1 | PASS | specs/tickets/038-airplay-receiver/evidence/E-1.txt
E-2 | PASS | specs/tickets/038-airplay-receiver/evidence/E-2.log (on the board's saved network, not one from AKA_TEST_SSID)
E-3 | HUMAN | not run: the user has no iPhone
E-4 | PASS | specs/tickets/038-airplay-receiver/evidence/proof-stream-1036.log: stream start, underruns=0, peak=1037 in all 23 reports (test tone, peak 1036). The sender is a stand-in on a computer, not an iPhone: pyatv 0.18.0 changed to send ALAC over AirPlay 1 and to read its clock again (evidence/replay/stand_in.py); pyatv as released is silent on this receiver (E-4.log). A test tone instead of test.flac; peak is measured at the audio engine, nobody listened
E-5 | HUMAN | not run: the user has no iPhone
E-6 | PASS | specs/tickets/038-airplay-receiver/evidence/E-6.log
E-7 | PASS | specs/tickets/038-airplay-receiver/evidence/E-7.txt
E-9 | PASS | specs/tickets/038-airplay-receiver/evidence/E-9.txt
E-8 | HUMAN | not run: the user has no iPhone
R-1 | PASS | specs/tickets/038-airplay-receiver/evidence/R-1.txt
R-2 | PASS | specs/tickets/038-airplay-receiver/evidence/R-boot.log

Decision beyond rd.md, accepted by the coordinator, who says the user has been told: AirPlay and Bluetooth do not run together. The mode refuses to start while Bluetooth is on and goes back to the local player if Bluetooth is turned on while it runs (with both, a stream left 12 KB of internal RAM free).
