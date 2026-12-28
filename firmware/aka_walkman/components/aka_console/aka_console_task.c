// The console task: reads UART0, runs one line at a time.
#include <stdio.h>

#include "aka_console_config.h"
#include "aka_console_priv.h"
#include "aka_module.h"
#include "aka_shutdown.h"
#include "driver/uart.h"
#include "driver/uart_vfs.h"
#include "esp_heap_caps.h"
#include "esp_intr_alloc.h"
#include "esp_log.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/task.h"
#include "sdkconfig.h"

static const char *TAG = "console";

// Commands write flash (`settings set`). A stack in PSRAM, which saves internal
// RAM, is safe for that only while a flash write leaves the cache on: code runs
// from PSRAM and nothing holds a flash mapping without
// SPI_FLASH_MMAP_FLAG_BLOCKS_WRITE. The recovery app has internal RAM to spare
// and must work without PSRAM, so it stays without execute-in-place and keeps
// the stack in internal RAM.
#if CONFIG_SPIRAM_XIP_FROM_PSRAM
#define CONSOLE_STACK_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)
#else
#define CONSOLE_STACK_CAPS (MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT)
#endif

// Keeps receiving while a command writes flash (sdkconfig.defaults).
#if CONFIG_UART_ISR_IN_IRAM
#define UART_INTR_FLAGS ESP_INTR_FLAG_IRAM
#else
#define UART_INTR_FLAGS 0
#endif

// Output still in the transmit buffer is lost on a restart or a power-off.
static esp_err_t drain_output(void)
{
    return uart_wait_tx_done(AKA_CONSOLE_UART_NUM,
                             pdMS_TO_TICKS(AKA_CONSOLE_TX_DONE_TIMEOUT_MS));
}

// For every esp_restart(), whoever calls it.
static void drain_output_before_restart(void)
{
    (void)drain_output(); // a failure could only be reported on the same output
}

static void restart(void)
{
    aka_shutdown_run(AKA_CONSOLE_SHUTDOWN_TIMEOUT_MS);
    esp_restart(); // lets the "OK" line out first, see console_init()
}

static void finish_line(const aka_line_t *line, aka_line_event_t event)
{
    aka_console_out_input(line->text, ""); // on screen even if a log pushed it away
    aka_console_out_end_line();
    if (event == AKA_LINE_TOO_LONG) {
        aka_console_reject("line too long");
    } else if (event == AKA_LINE_BAD) {
        aka_console_reject("bad input");
    } else {
        aka_console_execute(line->text);
    }
    fflush(stdout);
    if (aka_console_restart_requested()) {
        restart();
    }
}

static void handle_byte(aka_line_t *line, uint8_t byte)
{
    aka_line_event_t event = aka_console_line_feed(line, byte);
    switch (event) {
    case AKA_LINE_IGNORED:
        return;
    case AKA_LINE_ADDED: {
        const char echo[] = {(char)byte, '\0'};
        aka_console_out_input(line->text, echo);
        return;
    }
    case AKA_LINE_ERASED:
        aka_console_out_input(line->text, "\b \b");
        return;
    case AKA_LINE_DONE:
    case AKA_LINE_TOO_LONG:
    case AKA_LINE_BAD:
        finish_line(line, event);
        aka_console_line_reset(line);
        aka_console_out_input(line->text, "");
        return;
    }
}

static void console_task(void *arg)
{
    (void)arg;
    static aka_line_t line;
    for (;;) {
        uint8_t byte = 0;
        int count = uart_read_bytes(AKA_CONSOLE_UART_NUM, &byte, 1,
                                    pdMS_TO_TICKS(AKA_CONSOLE_IDLE_MS));
        if (count == 1) {
            handle_byte(&line, byte);
        } else {
            aka_console_out_input(line.text, ""); // no-op while it is on screen
        }
    }
}

static esp_err_t console_init(void)
{
    esp_err_t err = uart_driver_install(AKA_CONSOLE_UART_NUM, AKA_CONSOLE_RX_BUFFER_BYTES,
                                        AKA_CONSOLE_TX_BUFFER_BYTES, 0, NULL,
                                        UART_INTR_FLAGS);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "uart driver rc=%s", esp_err_to_name(err));
        return err;
    }
    err = uart_set_rx_full_threshold(AKA_CONSOLE_UART_NUM, AKA_CONSOLE_RX_FIFO_THRESHOLD);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "rx threshold rc=%s", esp_err_to_name(err));
    }
    // stdio and the log now go through the driver instead of polling the FIFO.
    uart_vfs_dev_use_driver(AKA_CONSOLE_UART_NUM);
    aka_console_out_init();
    err = esp_register_shutdown_handler(drain_output_before_restart);
    if (err != ESP_OK) {
        ESP_LOGW(TAG, "restart handler rc=%s", esp_err_to_name(err));
    }
    // No command may call esp_light_sleep_start() on a stack in PSRAM.
    BaseType_t created = xTaskCreatePinnedToCoreWithCaps(
        console_task, "console", AKA_CONSOLE_TASK_STACK_BYTES, NULL,
        AKA_CONSOLE_TASK_PRIORITY, NULL, AKA_CONSOLE_TASK_CORE, CONSOLE_STACK_CAPS);
    return created == pdPASS ? ESP_OK : ESP_ERR_NO_MEM;
}

_Static_assert(AKA_CONSOLE_UART_NUM == CONFIG_ESP_CONSOLE_UART_NUM,
               "the console reads the UART the log writes to");
AKA_MODULE(console, console_init, AKA_CONSOLE_MODULE_PRIORITY);
AKA_SHUTDOWN(console, drain_output, AKA_CONSOLE_SHUTDOWN_PRIORITY);
