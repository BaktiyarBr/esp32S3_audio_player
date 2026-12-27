# 036-wifi-manager results

A-1 | PASS | specs/tickets/036-wifi-manager/evidence/A-1-build.log (clean build from defaults of b78d18a exit 0, no compiler warnings)
A-2 | PASS | specs/tickets/036-wifi-manager/evidence/A-2-host-tests.log (133/133 host tests)
E-1 | BLOCKED | waits for the board turn and a Wi-Fi network
E-2 | HUMAN | failover needs two networks, one of which is switched off
E-3 | HUMAN | the setup portal needs a phone
E-4 | BLOCKED | waits for the board turn and a Wi-Fi network
E-5 | PASS | specs/tickets/036-wifi-manager/evidence/E-5-E-9-wifi-tests.log (password shows as ***, ninth network replaces the longest unused, 64 characters rejected)
E-6 | BLOCKED | waits for the board turn and a Wi-Fi network
E-8 | BLOCKED | waits for the board turn
E-9 | PASS | specs/tickets/036-wifi-manager/evidence/E-5-E-9-wifi-tests.log (the tests send the messages that aka_wifi_acquire/release post, not the two calls themselves)
E-7 | BLOCKED | waits for the board turn and a Wi-Fi network
R-1 | PASS | specs/tickets/036-wifi-manager/evidence/A-2-host-tests.log (133/133; see the note below)
R-2 | BLOCKED | waits for the board turn

Nothing has run on the board yet.

R-1: in the tester's first run `aka_tags.test_corrupt` (not part of this ticket)
ran into its 30 s limit while the computer was heavily loaded. The same command
passed 133/133 right after, and again in a later run.

## Internal RAM

Static (link map), against a build of main at 1cab603:

| Build | Internal RAM used (DIRAM) |
|---|---|
| main | 174771 |
| with Wi-Fi, switched off | 185611 (+10840) |

With Wi-Fi on the use is not measured yet. The estimate is another 40 to 55 KB:
the driver's receive and transmit buffers and its internal tasks. Its data, the
lwIP buffers, mDNS, and the stacks of this component's tasks and of the portal
are in PSRAM. The board turn measures it.

## Network checks without a password on the computer

The board scripts are in `.job/board/` of the ticket's worktree (not committed).

1. `run.sh phone_checks.py portal`: the player opens its setup network, and the
   network name and password are typed on a phone into the player's own page.
2. `run.sh phone_checks.py saved`: E-1, E-4, E-6 and E-7 with that saved network.

If a password has to be typed into the computer instead, the user runs
`run.sh user_checks.py network` in their own terminal (hidden prompts).
