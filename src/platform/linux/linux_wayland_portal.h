#ifndef BONGO_CAT_LINUX_WAYLAND_PORTAL_H
#define BONGO_CAT_LINUX_WAYLAND_PORTAL_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct BongoCatWaylandPortal BongoCatWaylandPortal;

/* Call only after explicit user opt-in. Starts one picker attempt without
 * waiting for it. NULL means no worker was started and no callbacks will run.
 * Both callbacks run serially on the worker, never on the render thread.
 * connected takes ownership of the restricted PipeWire fd. Geometry is in
 * compositor logical coordinates; an unknown rectangle is all zeroes.
 * disconnected reports the end of the attempt (including denial or failure).
 * Keep data alive until stop returns, even if disconnected has already run. */
BongoCatWaylandPortal *bongo_cat_wayland_portal_start(void *data,
    void (*connected)(void *data, int owned_fd, uint32_t node, int x, int y, int w, int h),
    void (*disconnected)(void *data));

/* Cancel, join all callback activity and consume the handle. Call once from
 * outside the callbacks; do not hold a lock a callback may need. NULL is OK. */
void bongo_cat_wayland_portal_stop(BongoCatWaylandPortal *portal);

#ifdef __cplusplus
}
#endif

#endif
