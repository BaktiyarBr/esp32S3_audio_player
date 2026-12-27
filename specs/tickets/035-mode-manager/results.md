# 035-mode-manager results

A-1 | PASS | specs/tickets/035-mode-manager/evidence/A-1.log (clean build from defaults exit 0, no compiler warnings)
A-2 | PASS | specs/tickets/035-mode-manager/evidence/A-2.log (117/117 host tests, with ESP-IDF loaded)
E-1 | PASS | specs/tickets/035-mode-manager/evidence/boot-E1-E6.log (`mode list` has `local`, `mode: local -> local ok`, `OK`)
E-2 | PASS | specs/tickets/035-mode-manager/evidence/E-2.log (18/18 aka_mode host tests)
E-3 | PASS | specs/tickets/035-mode-manager/evidence/E-3-E4.log (10 cycles: heap_int_free 171103 -> 171103, heap_psram_free 11013120 -> 11013120, no reset)
E-4 | PASS | specs/tickets/035-mode-manager/evidence/E-3-E4.log (longest switch 60 ms)
E-5 | PASS | specs/tickets/035-mode-manager/evidence/E-5.log (step 1 in E-5-set.log; `mode: local` after the reboot)
E-6 | PASS | specs/tickets/035-mode-manager/evidence/boot-E1-E6.log (`ui: source select mode=local`, then `mode: local -> local ok`)
R-1 | PASS | specs/tickets/035-mode-manager/evidence/A-2.log
R-2 | PASS | specs/tickets/035-mode-manager/evidence/boot-E1-E6.log (`boot ok`, no Guru Meditation, abort() or panic line)

eval.md has no `human` checks. The images are built from f8d9a44 (this branch
with main at 5a637aa); later commits add only results and evidence.

## Beyond eval.md

No real stack exists yet, so eval.md cannot reach the stop task, the timeout,
the needs checks or a boot into another mode on the board. These ran on a
second image with test-only fake stacks, which is not in the repository:

- evidence/P-1.log: a stack with a start and a stop, the source event and
  `aka_mode_request()`; nothing lost after switching back. A running stack with
  a stop_fn holds 6 KB of internal RAM for its stop task.
- evidence/P-2.log: a stop that takes 14 s is forced after 5053 ms with
  `mode: warn stop timeout`; `ERR mode busy`, `ERR usb busy`, `ERR wifi busy`
  until it returns.
- evidence/P-3.log: `boot_mode` "last", a mode name and a name that does not exist.

On the normal image, evidence/X-1.log: a switch while music plays pauses it
first and saves the position (31987 ms), with `underruns=0`.

## Internal RAM (evidence/ram.log, E-3-E4.log)

| State | heap_int_free | heap_int_largest |
|---|---|---|
| Idle, fresh boot | 171103 | 98304 |
| Playing a 44.1 kHz FLAC | 106991 | 40960 |
| Idle after stop | 171071 | 63488 |

## Left on the board

The normal build of f8d9a44 on ota_0, `boot ok`. The NVS copy taken before the
first flash was written back; bootloader, partition table, NVS, recovery and
coredump read back identical to before (evidence/restore.txt). `settings list`
differs only by the two new settings at their defaults, `boot_mode=local` and
`last_mode=local`. The saved queue was empty before and is empty now
(evidence/queue-clean.log). Volume is as found (30, -30 dB).
