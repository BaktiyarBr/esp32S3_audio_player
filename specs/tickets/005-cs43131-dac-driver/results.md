# 005-cs43131-dac-driver results

A-1 | PASS | specs/tickets/005-cs43131-dac-driver/evidence/A-1.txt
A-2 | PASS | specs/tickets/005-cs43131-dac-driver/evidence/A-2.txt
E-1 | PASS | specs/tickets/005-cs43131-dac-driver/evidence/E-1.txt
E-2 | PASS | specs/tickets/005-cs43131-dac-driver/evidence/E-2.txt
E-3 | PASS | specs/tickets/005-cs43131-dac-driver/evidence/E-3.txt
E-4 | PASS | specs/tickets/005-cs43131-dac-driver/evidence/E-4.txt
E-5 | PASS | specs/tickets/005-cs43131-dac-driver/evidence/E-5.txt
E-6 | HUMAN | left to the user: plug headphones in, power-cycle and listen at boot: no click or pop, init under 500 ms by the log timestamps
E-8 | PASS | specs/tickets/005-cs43131-dac-driver/evidence/E-8.txt
E-9 | PASS | specs/tickets/005-cs43131-dac-driver/evidence/E-9.txt
E-10 | HUMAN | left to the user: unplugged `dac hp` says present=0; with headphones of known impedance `dac hp` says present=1 and `dac load` reads within 15 % of a multimeter
E-7 | HUMAN | left to the user: boot with DAC_RST held low (or no DAC): `cs43131: init failed (no ack)` and `aka_walkman: boot ok` still appears
R-1 | PASS | specs/tickets/005-cs43131-dac-driver/evidence/R-1.txt
R-2 | PASS | specs/tickets/005-cs43131-dac-driver/evidence/R-2.txt
