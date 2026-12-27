# 033-usb-audio-device results

A-1 | PASS | specs/tickets/033-usb-audio-device/evidence/A-1.txt
A-2 | PASS | specs/tickets/033-usb-audio-device/evidence/A-2.txt
E-1 | FAIL | specs/tickets/033-usb-audio-device/evidence/E-1.txt : card aka_walkman and six 16-bit rates as expected, but Linux also lists 176.4 and 192 kHz under 24 bit (picking one plays silence); needs a decision
E-2 | HUMAN | specs/tickets/033-usb-audio-device/evidence/E-2.txt : rate lines for all six rates, 0 underruns; hearing the tone and the absence of clicks is not checked
E-3 | HUMAN | not run: needs an iPhone 15 or later
E-4 | HUMAN | not run: listening and display; host volume and mute commands were accepted (evidence/board-03-host.txt)
E-5 | PASS | specs/tickets/033-usb-audio-device/evidence/E-5.txt : underruns=2 overflows=0 (limit 2), latency 44-45 ms, ten minutes
E-6 | PASS | specs/tickets/033-usb-audio-device/evidence/E-6.txt
E-7 | HUMAN | not run: needs a USB charger
R-1 | PASS | specs/tickets/033-usb-audio-device/evidence/R-1.txt
R-2 | PASS | specs/tickets/033-usb-audio-device/evidence/board-01-before.log : boot ok, no panic line (flashed app and otadata only, not hwlog.sh -f)
