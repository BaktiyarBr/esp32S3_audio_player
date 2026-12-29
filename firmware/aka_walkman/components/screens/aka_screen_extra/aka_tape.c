// The cassette with turning reels, from constant tables: no sine or square root
// while drawing. Plain C, tested on the host.
#include <math.h>

#include "aka_lcd_type.h"
#include "aka_tape.h"

// The spokes repeat every sixth of a turn, in 24 steps.
#define TURN_STEPS 144
#define SPOKES 6
#define SPOKE_STEPS (TURN_STEPS / SPOKES)
#define QUARTER_STEPS (TURN_STEPS / 4)
#define RADIUS_STEPS 100 // of the tape on a reel, none to all of it

#define REEL_Y 29
#define LEFT_X 26
#define RIGHT_X 57
#define HUB_RADIUS 5.3f
#define SPOKE_FROM 3.6f
#define SPOKE_TO 5.0f
// A pack turns 9 radians a second for each pixel of its radius: here in steps a
// millisecond. The right reel is a radian ahead of the left one, in steps.
#define STEPS_PER_MS 0.206265f
#define RIGHT_AHEAD 22.918312f

// The cosine of each step of a turn.
static const float COSINE[TURN_STEPS] = {
    1.000000f,  0.999048f,  0.996195f,  0.991445f,  0.984808f,  0.976296f,  0.965926f,  0.953717f,
    0.939693f,  0.923880f,  0.906308f,  0.887011f,  0.866025f,  0.843391f,  0.819152f,  0.793353f,
    0.766044f,  0.737277f,  0.707107f,  0.675590f,  0.642788f,  0.608761f,  0.573576f,  0.537300f,
    0.500000f,  0.461749f,  0.422618f,  0.382683f,  0.342020f,  0.300706f,  0.258819f,  0.216440f,
    0.173648f,  0.130526f,  0.087156f,  0.043619f,  0.000000f,  -0.043619f, -0.087156f, -0.130526f,
    -0.173648f, -0.216440f, -0.258819f, -0.300706f, -0.342020f, -0.382683f, -0.422618f, -0.461749f,
    -0.500000f, -0.537300f, -0.573576f, -0.608761f, -0.642788f, -0.675590f, -0.707107f, -0.737277f,
    -0.766044f, -0.793353f, -0.819152f, -0.843391f, -0.866025f, -0.887011f, -0.906308f, -0.923880f,
    -0.939693f, -0.953717f, -0.965926f, -0.976296f, -0.984808f, -0.991445f, -0.996195f, -0.999048f,
    -1.000000f, -0.999048f, -0.996195f, -0.991445f, -0.984808f, -0.976296f, -0.965926f, -0.953717f,
    -0.939693f, -0.923880f, -0.906308f, -0.887011f, -0.866025f, -0.843391f, -0.819152f, -0.793353f,
    -0.766044f, -0.737277f, -0.707107f, -0.675590f, -0.642788f, -0.608761f, -0.573576f, -0.537300f,
    -0.500000f, -0.461749f, -0.422618f, -0.382683f, -0.342020f, -0.300706f, -0.258819f, -0.216440f,
    -0.173648f, -0.130526f, -0.087156f, -0.043619f, 0.000000f,  0.043619f,  0.087156f,  0.130526f,
    0.173648f,  0.216440f,  0.258819f,  0.300706f,  0.342020f,  0.382683f,  0.422618f,  0.461749f,
    0.500000f,  0.537300f,  0.573576f,  0.608761f,  0.642788f,  0.675590f,  0.707107f,  0.737277f,
    0.766044f,  0.793353f,  0.819152f,  0.843391f,  0.866025f,  0.887011f,  0.906308f,  0.923880f,
    0.939693f,  0.953717f,  0.965926f,  0.976296f,  0.984808f,  0.991445f,  0.996195f,  0.999048f,
};

// The radius of a pack that holds n hundredths of the tape; areas add up, as on
// a real reel.
static const float RADIUS[RADIUS_STEPS + 1] = {
    7.000000f,  7.169379f,  7.334848f,  7.496666f,  7.655064f,  7.810250f,  7.962412f,  8.111720f,
    8.258329f,  8.402381f,  8.544004f,  8.683317f,  8.820431f,  8.955445f,  9.088454f,  9.219544f,
    9.348797f,  9.476286f,  9.602083f,  9.726253f,  9.848858f,  9.969955f,  10.089599f, 10.207840f,
    10.324728f, 10.440307f, 10.554620f, 10.667708f, 10.779610f, 10.890363f, 11.000000f, 11.108555f,
    11.216060f, 11.322544f, 11.428036f, 11.532563f, 11.636151f, 11.738824f, 11.840608f, 11.941524f,
    12.041595f, 12.140840f, 12.239281f, 12.336936f, 12.433825f, 12.529964f, 12.625371f, 12.720063f,
    12.814055f, 12.907362f, 13.000000f, 13.091982f, 13.183323f, 13.274035f, 13.364131f, 13.453624f,
    13.542526f, 13.630847f, 13.718601f, 13.805796f, 13.892444f, 13.978555f, 14.064139f, 14.149205f,
    14.233763f, 14.317821f, 14.401389f, 14.484474f, 14.567086f, 14.649232f, 14.730920f, 14.812157f,
    14.892951f, 14.973310f, 15.053239f, 15.132746f, 15.211837f, 15.290520f, 15.368800f, 15.446682f,
    15.524175f, 15.601282f, 15.678010f, 15.754364f, 15.830351f, 15.905974f, 15.981239f, 16.056151f,
    16.130716f, 16.204938f, 16.278821f, 16.352370f, 16.425590f, 16.498485f, 16.571059f, 16.643317f,
    16.715262f, 16.786900f, 16.858232f, 16.929265f, 17.000000f,
};

static int step_of(float steps)
{
    const int step = (int)floorf(steps + 0.5f) % TURN_STEPS;
    return step < 0 ? step + TURN_STEPS : step;
}

// One of the two tape packs with `part` of AKA_TAPE_WHOLE, and its hub.
static void reel(int x, int part, uint32_t turned_ms, float ahead)
{
    const int per_step = AKA_TAPE_WHOLE / RADIUS_STEPS;
    const float radius = RADIUS[(part + per_step / 2) / per_step];
    aka_type_disc((float)x, REEL_Y, radius, AKA_INK_DARK);
    aka_type_disc((float)x, REEL_Y, HUB_RADIUS, AKA_INK_CLEAR);
    const int first = step_of(ahead - (float)turned_ms * STEPS_PER_MS / radius);
    for (int i = 0; i < SPOKES; i++) {
        const int step = (first + i * SPOKE_STEPS) % TURN_STEPS;
        const float across = COSINE[step];
        // A quarter turn behind.
        const float down = COSINE[(step + TURN_STEPS - QUARTER_STEPS) % TURN_STEPS];
        aka_type_line((float)x + across * SPOKE_FROM, REEL_Y + down * SPOKE_FROM,
                      (float)x + across * SPOKE_TO, REEL_Y + down * SPOKE_TO, AKA_INK_DARK);
    }
}

void aka_tape_draw(int done, uint32_t turned_ms)
{
    done = done < 0 ? 0 : (done > AKA_TAPE_WHOLE ? AKA_TAPE_WHOLE : done);
    aka_type_no_clip();
    aka_type_rect(0, 0, AKA_LCD_WIDTH, AKA_LCD_HEIGHT, AKA_INK_CLEAR);
    aka_type_box(0, 0, 84, 48, AKA_INK_DARK);
    aka_type_box(3, 2, 78, 18, AKA_INK_CLEAR);
    aka_type_box(12, 21, 60, 17, AKA_INK_CLEAR);
    (void)aka_type_clip((aka_area_t){13, 22, 58, 15});
    reel(LEFT_X, AKA_TAPE_WHOLE - done, turned_ms, 0.0f);
    reel(RIGHT_X, done, turned_ms, RIGHT_AHEAD);
    aka_type_no_clip();
}
