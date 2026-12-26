// LTC2954 KILL line test (IO41, 100k pull-up R39). Runs from RAM.
// Power the board from J2 *and* J5: J5 forces the 3.4 V rail on through D2,
// so pulling KILL low here cannot switch the board off.
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/gpio.h"
#include "esp_cpu.h"
#include "esp_log.h"
#include "esp_rom_sys.h"

#define PIN_KILL GPIO_NUM_41
#define PIN_INT  GPIO_NUM_17
#define PIN_IO40 GPIO_NUM_40   // SD DAT1, module pad next to KILL
#define PIN_IO42 GPIO_NUM_42   // SD CMD,  module pad next to KILL
#define RISE_TIMEOUT_US 100000

static void input(gpio_num_t p, gpio_pull_mode_t pull)
{
    gpio_reset_pin(p);
    gpio_set_direction(p, GPIO_MODE_INPUT);
    gpio_set_pull_mode(p, pull);
    esp_rom_delay_us(5000);
}

// How many of 1000 samples read high
static int highs(gpio_num_t p)
{
    int n = 0;
    for (int i = 0; i < 1000; i++) { n += gpio_get_level(p); esp_rom_delay_us(10); }
    return n;
}

// Drive low, release with no internal pull, time the rise in ns (-1 = never)
static int rise_ns(gpio_num_t p)
{
    gpio_reset_pin(p);
    gpio_set_pull_mode(p, GPIO_FLOATING);
    gpio_set_level(p, 0);
    gpio_set_direction(p, GPIO_MODE_INPUT_OUTPUT);
    esp_rom_delay_us(2000);
    uint32_t mhz = esp_rom_get_cpu_ticks_per_us();
    portDISABLE_INTERRUPTS();
    gpio_set_direction(p, GPIO_MODE_INPUT);
    uint32_t t0 = esp_cpu_get_cycle_count(), dt = 0;
    int ok = 0;
    while ((dt = esp_cpu_get_cycle_count() - t0) < RISE_TIMEOUT_US * mhz)
        if (gpio_get_level(p)) { ok = 1; break; }
    portENABLE_INTERRUPTS();
    return ok ? (int)(dt * 1000 / mhz) : -1;
}

static int drive(gpio_num_t p, int level)
{
    gpio_reset_pin(p);
    gpio_set_level(p, level);
    gpio_set_direction(p, GPIO_MODE_INPUT_OUTPUT);
    esp_rom_delay_us(200);
    int r = gpio_get_level(p);
    input(p, GPIO_FLOATING);
    return r;
}

// Does the other pin follow KILL when KILL is pulled low?
static int follows(gpio_num_t other)
{
    input(other, GPIO_PULLUP_ONLY);
    int before = highs(other);
    gpio_set_level(PIN_KILL, 0);
    gpio_set_direction(PIN_KILL, GPIO_MODE_INPUT_OUTPUT);
    esp_rom_delay_us(2000);
    int during = highs(other);
    input(PIN_KILL, GPIO_FLOATING);
    printf("  IO%d: high %d/1000 idle, %d/1000 with KILL low\n", other, before, during);
    return before > 900 && during < 100;
}

void app_main(void)
{
    esp_log_level_set("gpio", ESP_LOG_WARN);
    vTaskDelay(pdMS_TO_TICKS(3000));   // time to open the serial monitor
    printf("\n=== KILL TEST START ===\n");
    input(PIN_KILL, GPIO_FLOATING);
    int f = highs(PIN_KILL);
    input(PIN_KILL, GPIO_PULLUP_ONLY);
    int u = highs(PIN_KILL);
    input(PIN_KILL, GPIO_PULLDOWN_ONLY);
    int d = highs(PIN_KILL);
    printf("1 idle level, no pull  : high %d/1000\n", f);
    printf("  with ~45k pull-up    : high %d/1000\n", u);
    printf("  with ~45k pull-down  : high %d/1000\n", d);

    int h = drive(PIN_KILL, 1), l = drive(PIN_KILL, 0);
    printf("2 drive high reads %d, drive low reads %d\n", h, l);

    int worst = 0, never = 0;
    printf("3 rise time after release (ns):");
    for (int i = 0; i < 5; i++) {
        int t = rise_ns(PIN_KILL);
        printf(" %d", t);
        if (t < 0) never++; else if (t > worst) worst = t;
    }
    int ref = rise_ns(PIN_INT);
    printf("\n  reference IO17/INT (R48, also 100k): %d\n", ref);

    printf("4 short to neighbouring pins\n");
    int s40 = follows(PIN_IO40), s42 = follows(PIN_IO42), s17 = follows(PIN_INT);

    printf("RESULT: ");
    if (!h) printf("KILL shorted to GND (cannot be driven high)\n");
    else if (l) printf("KILL shorted to 3.4 V (cannot be driven low)\n");
    else if (s40 || s42 || s17) printf("KILL shorted to IO%d\n", s40 ? 40 : s42 ? 42 : 17);
    else if (never) printf("no working pull-up: R39 open, or leakage to GND\n");
    else if (f < 990) printf("KILL idles low or unstable\n");
    else printf("KILL net is pulled up and free at the ESP32 (slowest rise %d ns)\n", worst);
    printf("=== KILL TEST END ===\n");

    input(PIN_KILL, GPIO_FLOATING);
    input(PIN_INT, GPIO_FLOATING);
    // The LTC2954 only pulses INT low on a press if it is still ON. So: hold the
    // button 2 s (turns it on), release, wait 3 s, press briefly. An INT pulse on
    // the short press means the chip stayed on, i.e. it sees KILL high.
    printf("Monitoring: hold button 2 s, release, wait 3 s, press briefly\n");
    enum { LOG = 32 };
    static struct { uint32_t ms; int k, i; } ev[LOG];
    int n = 0, k0 = 1, i0 = 1, kl = 0, il = 0;
    uint32_t report = 0;
    for (;;) {
        uint32_t ms = xTaskGetTickCount() * portTICK_PERIOD_MS;
        int k = gpio_get_level(PIN_KILL), i = gpio_get_level(PIN_INT);
        if (k != k0 || i != i0) {
            kl += k0 && !k;
            il += i0 && !i;
            if (n < LOG) { ev[n].ms = ms; ev[n].k = k; ev[n].i = i; n++; }
            k0 = k; i0 = i;
        }
        if (ms - report >= 5000) {   // repeat everything, so the port can be opened late
            report = ms;
            printf("t=%lu ms KILL=%d INT=%d | KILL fell %d times, INT fell %d times\n",
                   (unsigned long)ms, k, i, kl, il);
            for (int j = 0; j < n; j++)
                printf("   %lu ms KILL=%d INT=%d\n", (unsigned long)ev[j].ms, ev[j].k, ev[j].i);
        }
        vTaskDelay(1);
    }
}
