// Terminal output shared by stdio, the console task and the log. Everything goes
// through send(), a whole line or more at a time, into the UART transmit buffer:
// a writer holds the lock only for the copy, not while the bytes go out.
#include <stdio-bufio.h>
#include <stdio.h>
#include <string.h>
#include <sys/lock.h>

#include "aka_console_config.h"
#include "aka_console_priv.h"
#include "driver/uart.h"
#include "esp_log.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define SEND_CHUNK_BYTES 256

// Guards everything below and the order of the writes.
static _lock_t lock;
// The prompt is on an unfinished line that nothing else may continue.
static bool prompt_shown;
static aka_log_buffer_t log_buffer;

// Copies to the transmit buffer with LF as CR LF.
static void send(const char *data, size_t size)
{
    static char chunk[SEND_CHUNK_BYTES];
    size_t used = 0;
    for (size_t i = 0; i < size; i++) {
        if (data[i] == '\n') {
            chunk[used++] = '\r';
        }
        chunk[used++] = data[i];
        // Keep room for one more CR LF pair.
        if (used > sizeof(chunk) - 2 || i + 1 == size) {
            uart_write_bytes(AKA_CONSOLE_UART_NUM, chunk, used); // fails only on bad arguments
            used = 0;
        }
    }
}

static void send_text(const char *text)
{
    send(text, strlen(text));
}

static void end_prompt_line(void)
{
    if (prompt_shown) {
        send_text("\n");
        prompt_shown = false;
    }
}

static void emit(const char *data, size_t size)
{
    end_prompt_line();
    send(data, size);
}

// Console output waits here, without the lock, until the transmit buffer has
// room for it and for some log lines. A log call never waits for this.
static void wait_for_room(size_t size)
{
    // An eighth more for the CRs and the buffer's own headers.
    size_t need = size + size / 8 + AKA_CONSOLE_TX_LOG_HEADROOM_BYTES;
    if (need > AKA_CONSOLE_TX_WAIT_MAX_BYTES) {
        need = AKA_CONSOLE_TX_WAIT_MAX_BYTES;
    }
    size_t room = 0;
    while (uart_get_tx_buffer_free_size(AKA_CONSOLE_UART_NUM, &room) == ESP_OK && room < need) {
        vTaskDelay(1);
    }
}

void aka_console_write(const char *data, size_t size)
{
    wait_for_room(size);
    _lock_acquire_recursive(&lock);
    emit(data, size);
    _lock_release_recursive(&lock);
}

static int log_vprintf(const char *format, va_list args)
{
    _lock_acquire_recursive(&lock);
    int length = aka_console_log_append(&log_buffer, xTaskGetCurrentTaskHandle(), emit, format,
                                        args);
    _lock_release_recursive(&lock);
    return length;
}

void aka_console_out_input(const char *typed, const char *added)
{
    fflush(stdout);
    wait_for_room(strlen(typed) + strlen(added));
    _lock_acquire_recursive(&lock);
    if (prompt_shown) {
        send_text(added);
    } else {
        send_text(AKA_CONSOLE_PROMPT);
        send_text(typed);
        prompt_shown = true;
    }
    _lock_release_recursive(&lock);
}

void aka_console_out_end_line(void)
{
    _lock_acquire_recursive(&lock);
    end_prompt_line();
    _lock_release_recursive(&lock);
}

// The default stdout hands the driver one byte at a time, which fills the
// transmit buffer with its headers and makes every writer wait for the wire.
// This one passes whole lines on. It is declared like picolibc's own stdout,
// because setvbuf() cannot change a stream that already has a buffer.
static ssize_t stream_write(int fd, const void *data, size_t size)
{
    (void)fd;
    aka_console_write(data, size);
    return (ssize_t)size;
}

static void replace_stdout(void)
{
    static char buffer[AKA_CONSOLE_STDOUT_BUFFER_BYTES];
    static struct __file_bufio stream = FDEV_SETUP_BUFIO(0, buffer, sizeof(buffer), NULL,
                                                         stream_write, NULL, NULL, __SWR, __BLBF);
    fflush(stdout);
    fflush(stderr);
    stdout = &stream.xfile.cfile.file;
    stderr = stdout;
}

void aka_console_out_init(void)
{
    replace_stdout();
    esp_log_set_vprintf(log_vprintf);
}
