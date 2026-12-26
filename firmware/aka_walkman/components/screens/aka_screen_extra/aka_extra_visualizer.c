// `ui show spectrum` and `ui show vu`: 12 bands or two channel levels, with peak
// hold. The knob push switches between the two. Plain C, tested on the host; the
// levels come from the port, 15 times a second.
#include "aka_extra_priv.h"

#define BAR_PITCH (AKA_LCD_WIDTH / AKA_EXTRA_BANDS)
#define BAR_WIDTH (BAR_PITCH - 1)
#define VU_X 10
#define VU_HEIGHT 8
#define VU_LEFT_Y 18
#define VU_RIGHT_Y 34
#define MENU_ORDER 40

_Static_assert(AKA_EXTRA_SPECTRUM_PIXELS < AKA_LCD_HEIGHT - AKA_UI_ROW_PIXELS,
               "bars stay below the status bar");
_Static_assert(VU_X + AKA_EXTRA_VU_PIXELS <= AKA_LCD_WIDTH, "VU bars fit");

static void draw_spectrum(void)
{
    const aka_extra_levels_t levels = aka_extra_port_levels();
    aka_ui_status_bar();
    for (int band = 0; band < AKA_EXTRA_BANDS; band++) {
        const int x = band * BAR_PITCH;
        const int height = levels.bars[band];
        if (height > 0) {
            aka_lcd_rect(x, AKA_LCD_HEIGHT - height, BAR_WIDTH, height, AKA_LCD_FILLED, true);
        }
        if (levels.peaks[band] > 0) {
            aka_lcd_rect(x, AKA_LCD_HEIGHT - levels.peaks[band], BAR_WIDTH, 1, AKA_LCD_FILLED,
                         true);
        }
    }
}

static void draw_channel(int y, const char *name, int level, int peak)
{
    aka_lcd_text(0, y, AKA_LCD_FONT_6X8, name);
    if (level > 0) {
        aka_lcd_rect(VU_X, y, level, VU_HEIGHT, AKA_LCD_FILLED, true);
    }
    if (peak > 0) {
        aka_lcd_rect(VU_X + peak - 1, y, 1, VU_HEIGHT, AKA_LCD_FILLED, true);
    }
}

static void draw_vu(void)
{
    const aka_extra_levels_t levels = aka_extra_port_levels();
    aka_ui_status_bar();
    draw_channel(VU_LEFT_Y, "L", levels.vu[0], levels.vu_peaks[0]);
    draw_channel(VU_RIGHT_Y, "R", levels.vu[1], levels.vu_peaks[1]);
}

static bool switch_to(const aka_event_key_t *key, const char *other)
{
    if (key->key != AKA_KEY_ENC || key->action != AKA_KEY_PUSH) {
        return false;
    }
    (void)aka_ui_replace(other); // a lost message is logged by the UI
    return true;
}

static bool spectrum_event(const aka_event_key_t *key)
{
    return switch_to(key, "vu");
}

static bool vu_event(const aka_event_key_t *key)
{
    return switch_to(key, "spectrum");
}

static void shown(aka_extra_screen_t screen, bool visible)
{
    aka_extra_port_meter(visible);
    aka_extra_shown(screen, visible);
}

static void spectrum_enter(void)
{
    shown(AKA_EXTRA_SPECTRUM, true);
}

static void spectrum_leave(void)
{
    shown(AKA_EXTRA_SPECTRUM, false);
}

static void vu_enter(void)
{
    shown(AKA_EXTRA_VU, true);
}

static void vu_leave(void)
{
    shown(AKA_EXTRA_VU, false);
}

static const aka_screen_ops_t SPECTRUM_OPS = {
    .on_enter = spectrum_enter,
    .on_leave = spectrum_leave,
    .on_event = spectrum_event,
    .draw = draw_spectrum,
};

static const aka_screen_ops_t VU_OPS = {
    .on_enter = vu_enter,
    .on_leave = vu_leave,
    .on_event = vu_event,
    .draw = draw_vu,
};

AKA_SCREEN(spectrum, SPECTRUM_OPS);
AKA_SCREEN(vu, VU_OPS);
AKA_MENU_ITEM("Visualizer", spectrum, MENU_ORDER);
