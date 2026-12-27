# 032-usb-mass-storage results

A-1 | PASS | specs/tickets/032-usb-mass-storage/evidence/A-1.log
A-2 | PASS | specs/tickets/032-usb-mass-storage/evidence/A-2.log
E-1 | HUMAN | display still to be looked at. Proven by the computer on 9717f83, to be repeated with E-3: drive appears, 29007 MiB as `usb: msc ready size_mb=29007` (evidence/E-1.log)
E-2 | HUMAN | copy of a 100 MB file both ways is still to do. For information: raw read 0.94 MB/s on 9717f83, write never tried on the board (evidence/E-2.log)
E-3 | BLOCKED | needs the board again: passed on 9717f83 (evidence/E-3.log), USB transfer code changed after it
E-4 | PASS | specs/tickets/032-usb-mass-storage/evidence/E-4.log
E-6 | PASS | specs/tickets/032-usb-mass-storage/evidence/E-6.log
E-5 | HUMAN | needs the cable pulled from J2 during a copy
R-1 | PASS | specs/tickets/032-usb-mass-storage/evidence/A-2.log
R-2 | BLOCKED | needs the board again: passed on 9717f83 (evidence/R-2.log), rerun together with E-3
