// The visualizer: two needle meters or 12 bands with peak hold, as `meter` in
// design/lcd/looks.js draws them. `ui show spectrum`, the menu's entry, has the
// picture of the look, needles in Cassette and bars in Loud type; `ui show vu`
// has needles. The knob push switches between the two, and what it chose stays
// while another screen covers this one; going back (MX4) ends that. It always
// moves. Plain C, tested on the host; the levels come from the port, 15 times a
// second.
#include "aka_extra_priv.h"
#include "aka_look.h"

#define MENU_ORDER 40

#define BAR_PITCH (AKA_LCD_WIDTH / AKA_EXTRA_BANDS)
#define BAR_LEFT 1
#define BAR_WIDTH (BAR_PITCH - 1)
#define PEAK_HEIGHT 2
#define PEAK_LOWEST_Y (AKA_LCD_HEIGHT - PEAK_HEIGHT - 1)

#define METER_PITCH (AKA_LCD_WIDTH / AKA_EXTRA_CHANNELS)
#define PIVOT_X 21 // from the meter's left edge
#define PIVOT_Y 36
#define NEEDLE_STEPS 64 // over the needle's swing
#define DIAL_TICKS 11

_Static_assert(AKA_EXTRA_VU_PIXELS > NEEDLE_STEPS, "a needle reaches its end below full scale");

// The needle's tip from its pivot: a level of n VU pixels points at step n, so
// that the needle is at its end at 80 % of the scale.
static const float NEEDLE[NEEDLE_STEPS + 1][2] = {
    {-13.753289f, -9.992349f},  {-13.453068f, -10.393025f}, {-13.141178f, -10.784686f},
    {-12.817889f, -11.166992f}, {-12.483483f, -11.539613f}, {-12.138248f, -11.902224f},
    {-11.782485f, -12.254511f}, {-11.416502f, -12.596169f}, {-11.040617f, -12.926901f},
    {-10.655155f, -13.246421f}, {-10.260451f, -13.554451f}, {-9.856847f, -13.850724f},
    {-9.444694f, -14.134983f},  {-9.024348f, -14.406982f},  {-8.596175f, -14.666485f},
    {-8.160546f, -14.913265f},  {-7.717838f, -15.147111f},  {-7.268437f, -15.367818f},
    {-6.812730f, -15.575195f},  {-6.351114f, -15.769063f},  {-5.883990f, -15.949253f},
    {-5.411762f, -16.115608f},  {-4.934840f, -16.267986f},  {-4.453637f, -16.406252f},
    {-3.968571f, -16.530289f},  {-3.480063f, -16.639987f},  {-2.988537f, -16.735252f},
    {-2.494418f, -16.816001f},  {-1.998136f, -16.882164f},  {-1.500120f, -16.933684f},
    {-1.000804f, -16.970515f},  {-0.500619f, -16.992627f},  {0.000000f, -17.000000f},
    {0.500619f, -16.992627f},   {1.000804f, -16.970515f},   {1.500120f, -16.933684f},
    {1.998136f, -16.882164f},   {2.494418f, -16.816001f},   {2.988537f, -16.735252f},
    {3.480063f, -16.639987f},   {3.968571f, -16.530289f},   {4.453637f, -16.406252f},
    {4.934840f, -16.267986f},   {5.411762f, -16.115608f},   {5.883990f, -15.949253f},
    {6.351114f, -15.769063f},   {6.812730f, -15.575195f},   {7.268437f, -15.367818f},
    {7.717838f, -15.147111f},   {8.160546f, -14.913265f},   {8.596175f, -14.666485f},
    {9.024348f, -14.406982f},   {9.444694f, -14.134983f},   {9.856847f, -13.850724f},
    {10.260451f, -13.554451f},  {10.655155f, -13.246421f},  {11.040617f, -12.926901f},
    {11.416502f, -12.596169f},  {11.782485f, -12.254511f},  {12.138248f, -11.902224f},
    {12.483483f, -11.539613f},  {12.817889f, -11.166992f},  {13.141178f, -10.784686f},
    {13.453068f, -10.393025f},  {13.753289f, -9.992349f},
};

// From and to of each mark of the dial, from the pivot.
static const float DIAL[DIAL_TICKS][4] = {
    {-16.180340f, -11.755705f, -17.798374f, -12.931276f},
    {-13.690942f, -14.579373f, -15.060036f, -16.037310f},
    {-10.716536f, -16.886559f, -11.788189f, -18.575214f},
    {-7.362491f, -18.595530f, -8.098740f, -20.455083f},
    {-3.747626f, -19.645745f, -4.122389f, -21.610320f},
    {0.000000f, -20.000000f, 0.000000f, -22.000000f},
    {3.747626f, -19.645745f, 4.122389f, -21.610320f},
    {7.362491f, -18.595530f, 8.098740f, -20.455083f},
    {9.644882f, -15.197903f, 11.788189f, -18.575214f},
    {12.321848f, -13.121435f, 15.060036f, -16.037310f},
    {14.562306f, -10.580135f, 17.798374f, -12.931276f},
};

typedef enum { PICTURE_OF_LOOK, PICTURE_NEEDLES, PICTURE_BARS } picture_t;

typedef struct {
    bool always_needles; // else the look says which picture is its own
    picture_t chosen;    // by the knob, if not the screen's own
} meter_t;

// The UI task's.
static meter_t spectrum_meter;
static meter_t vu_meter = {.always_needles = true};
static meter_t *seen = &spectrum_meter; // of the visible screen
static bool back_held;                  // MX4: the press was a long one

static bool own_is_needles(const meter_t *meter)
{
    return meter->always_needles || aka_look() != AKA_LOOK_LOUD;
}

static bool needles_shown(const meter_t *meter)
{
    return meter->chosen == PICTURE_OF_LOOK ? own_is_needles(meter)
                                            : meter->chosen == PICTURE_NEEDLES;
}

static void draw_meter(int left, const char *name, int level)
{
    const float x = (float)(left + PIVOT_X);
    aka_type_box(left + 1, 6, 40, 36, AKA_INK_CLEAR);
    for (int k = 0; k < DIAL_TICKS; k++) {
        aka_type_line(x + DIAL[k][0], PIVOT_Y + DIAL[k][1], x + DIAL[k][2], PIVOT_Y + DIAL[k][3],
                      AKA_INK_DARK);
    }
    const int step = level < 0 ? 0 : (level > NEEDLE_STEPS ? NEEDLE_STEPS : level);
    for (int d = 0; d <= 1; d++) { // two pixels wide
        aka_type_line(x + (float)d, PIVOT_Y, x + NEEDLE[step][0] + (float)d,
                      PIVOT_Y + NEEDLE[step][1], AKA_INK_DARK);
    }
    aka_type_disc(x, PIVOT_Y + 1, 3.0f, AKA_INK_DARK);
    aka_type_mini(name, left + 4, 34, AKA_INK_DARK);
}

static void draw_needles(const aka_extra_levels_t *levels)
{
    aka_type_rect(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT, AKA_INK_DARK);
    draw_meter(0, "L", levels->vu[0]);
    draw_meter(METER_PITCH, "R", levels->vu[1]);
}

static void draw_bars(const aka_extra_levels_t *levels)
{
    for (int band = 0; band < AKA_EXTRA_BANDS; band++) {
        const int x = band * BAR_PITCH + BAR_LEFT;
        const int height = levels->bars[band];
        aka_type_rect(x, AKA_LCD_HEIGHT - height, BAR_WIDTH, height, AKA_INK_DARK);
        const int lifted = (levels->peaks[band] * PEAK_LOWEST_Y + AKA_EXTRA_SPECTRUM_PIXELS / 2)
                           / AKA_EXTRA_SPECTRUM_PIXELS;
        aka_type_rect(x, PEAK_LOWEST_Y - lifted, BAR_WIDTH, PEAK_HEIGHT, AKA_INK_DARK);
    }
}

static void draw(void)
{
    const aka_extra_levels_t levels = aka_extra_port_levels();
    aka_type_no_clip();
    if (needles_shown(seen)) {
        draw_needles(&levels);
    } else {
        draw_bars(&levels);
    }
}

// A short press of MX4 goes back, which ends the visit; the next one starts
// with the screen's own picture. A long one is the button lock.
static void follow_back_key(aka_key_action_t action)
{
    if (action == AKA_KEY_PRESS) {
        back_held = false;
    } else if (action == AKA_KEY_LONG) {
        back_held = true;
    } else if (action == AKA_KEY_RELEASE && !back_held) {
        seen->chosen = PICTURE_OF_LOOK;
    }
}

static bool on_event(const aka_event_key_t *key)
{
    if (key->key == AKA_KEY_MX4) {
        follow_back_key(key->action);
        return false; // the framework goes back
    }
    if (key->key != AKA_KEY_ENC || key->action != AKA_KEY_PUSH) {
        return false;
    }
    const bool needles = !needles_shown(seen);
    seen->chosen = needles == own_is_needles(seen) ? PICTURE_OF_LOOK
                   : needles                       ? PICTURE_NEEDLES
                                                   : PICTURE_BARS;
    return true;
}

static void shown(aka_extra_screen_t screen, bool visible)
{
    aka_extra_meter_seen(visible);
    aka_extra_shown(screen, visible);
}

static void spectrum_enter(void)
{
    seen = &spectrum_meter;
    shown(AKA_EXTRA_SPECTRUM, true);
}

static void spectrum_leave(void)
{
    shown(AKA_EXTRA_SPECTRUM, false);
}

static void vu_enter(void)
{
    seen = &vu_meter;
    shown(AKA_EXTRA_VU, true);
}

static void vu_leave(void)
{
    shown(AKA_EXTRA_VU, false);
}

static const aka_screen_ops_t SPECTRUM_OPS = {
    .on_enter = spectrum_enter,
    .on_leave = spectrum_leave,
    .on_event = on_event,
    .draw = draw,
};

static const aka_screen_ops_t VU_OPS = {
    .on_enter = vu_enter,
    .on_leave = vu_leave,
    .on_event = on_event,
    .draw = draw,
};

AKA_SCREEN(spectrum, SPECTRUM_OPS);
AKA_SCREEN(vu, VU_OPS);
AKA_MENU_ITEM("Visualizer", spectrum, MENU_ORDER);
