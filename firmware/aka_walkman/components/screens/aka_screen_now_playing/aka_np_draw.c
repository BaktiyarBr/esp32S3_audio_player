// Which picture of the screen "now" is shown, in which look. UI task only. Plain
// C, tested on the host.
#include <stdio.h>

#include "aka_look.h"
#include "aka_np_priv.h"

#define QUEUE_BYTES 32

static void nothing_plays(const aka_np_view_t *view)
{
    char queue[QUEUE_BYTES];
    snprintf(queue, sizeof(queue), "Queue: %u", (unsigned)view->queue_length);
    aka_look_notice(AKA_LOOK_ICON_LIBRARY, "No track", queue);
}

void aka_np_draw(const aka_np_view_t *view, const aka_np_frame_t *frame)
{
    const bool loud = aka_look() == AKA_LOOK_LOUD;
    aka_type_no_clip();
    if (frame->volume) {
        (loud ? aka_np_loud_volume : aka_np_cassette_volume)(view->volume);
    } else if (view->session.state == AKA_SESSION_STOPPED) {
        nothing_plays(view);
    } else if (frame->card) {
        (loud ? aka_np_loud_card : aka_np_cassette_card)(view);
    } else {
        (loud ? aka_np_loud_now : aka_np_cassette_now)(view, frame);
    }
}
