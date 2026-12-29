// Task and buffer settings of the console. Plain constants, so that the host
// tests can check them.
#pragma once

#include "aka_console.h"

#define AKA_CONSOLE_UART_NUM 0
#define AKA_CONSOLE_PROMPT "aka> "

// Low priority on core 0: audio runs on core 1 at higher priority.
#define AKA_CONSOLE_TASK_PRIORITY 2
#define AKA_CONSOLE_TASK_CORE 0
#define AKA_CONSOLE_TASK_STACK_BYTES 8192

// The UART receive buffer is the queue of lines that arrive while a command
// runs. It holds at least this many lines of the maximum length.
#define AKA_CONSOLE_QUEUED_LINES_MIN 16
#define AKA_CONSOLE_RX_BUFFER_BYTES 8192
// The interrupt empties the 128-byte hardware FIFO from this level on. The rest
// is its margin, 8 ms at 115200; the driver's default of 120 leaves 0.7 ms and
// loses bytes while echo output keeps the interrupt busy.
#define AKA_CONSOLE_RX_FIFO_THRESHOLD 32

// Console output waits, without holding any lock, until the transmit buffer has
// room for it and this much more, so that a log call does not wait behind it.
#define AKA_CONSOLE_TX_BUFFER_BYTES 8192
#define AKA_CONSOLE_TX_LOG_HEADROOM_BYTES 2048
#define AKA_CONSOLE_TX_WAIT_MAX_BYTES (AKA_CONSOLE_TX_BUFFER_BYTES - 512)

// cat prints at most this much of a file.
#define AKA_CONSOLE_CAT_MAX_BYTES 4096
#define AKA_CONSOLE_CAT_PIECE_BYTES 1024

// Output lines up to this length reach the UART in one write.
#define AKA_CONSOLE_STDOUT_BUFFER_BYTES 1024

// Without input for this long, a prompt that log output pushed away returns.
#define AKA_CONSOLE_IDLE_MS 200
#define AKA_CONSOLE_SHUTDOWN_TIMEOUT_MS 3000
// A full transmit buffer takes about 0.7 s at 115200 baud.
#define AKA_CONSOLE_TX_DONE_TIMEOUT_MS 1000
// Just before "hardware off", so that the last lines get out.
#define AKA_CONSOLE_SHUTDOWN_PRIORITY 299

// Starts after every feature module, so no command runs before its component.
#define AKA_CONSOLE_MODULE_PRIORITY 900

_Static_assert(AKA_CONSOLE_RX_BUFFER_BYTES
                   >= AKA_CONSOLE_QUEUED_LINES_MIN * (AKA_CONSOLE_LINE_MAX + 2),
               "the receive buffer must hold the queued lines with CR LF");
