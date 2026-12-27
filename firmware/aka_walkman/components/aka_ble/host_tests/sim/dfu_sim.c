// The firmware's side of the update protocol as a program, so that the test of
// tools/ble_dfu.py talks to the real code. Reads frames from stdin: a kind
// ('C' control, 'D' data, 'X' disconnect, 'Q' the image), a u16 length and the
// bytes. Answers 'C' and 'D' with one status, 'Q' with a u32 length and the
// image being installed.
#include <stdio.h>
#include <stdlib.h>

#include "aka_ble_dfu.h"

static aka_ble_dfu_code_t accept(void *ctx, const aka_ble_dfu_start_t *start)
{
    (void)ctx;
    (void)start;
    return AKA_BLE_DFU_OK;
}

static uint8_t *alloc_image(void *ctx, size_t bytes)
{
    (void)ctx;
    return malloc(bytes);
}

static void release_image(void *ctx, uint8_t *image)
{
    (void)ctx;
    free(image);
}

static const aka_ble_dfu_port_t PORT = {
    .accept = accept, .alloc = alloc_image, .release = release_image};

int main(void)
{
    static aka_ble_dfu_t dfu;
    static uint8_t bytes[65536];
    uint8_t head[3];
    while (fread(head, 1, sizeof(head), stdin) == sizeof(head)) {
        const size_t len = (size_t)head[1] | (size_t)head[2] << 8;
        if (fread(bytes, 1, len, stdin) != len) {
            return 1;
        }
        aka_ble_dfu_status_t status = {0};
        bool install = false;
        if (head[0] == 'C') {
            status = aka_ble_dfu_control(&dfu, &PORT, bytes, len, 0, &install);
        } else if (head[0] == 'D') {
            status = aka_ble_dfu_data(&dfu, bytes, len, 0);
        } else if (head[0] == 'X') {
            aka_ble_dfu_disconnected(&dfu, 0);
            continue;
        } else {
            const uint32_t size = dfu.phase == AKA_BLE_DFU_INSTALL ? dfu.start.size : 0;
            fwrite(&size, sizeof(size), 1, stdout);
            fwrite(dfu.image, 1, size, stdout);
            fflush(stdout);
            continue;
        }
        uint8_t out[AKA_BLE_DFU_STATUS_BYTES];
        aka_ble_dfu_status_bytes(&status, out);
        fwrite(out, 1, sizeof(out), stdout);
        fflush(stdout);
    }
    aka_ble_dfu_reset(&dfu, &PORT);
    return 0;
}
