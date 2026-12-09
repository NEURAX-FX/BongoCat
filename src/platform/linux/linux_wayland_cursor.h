#ifndef BONGO_CAT_LINUX_WAYLAND_CURSOR_H
#define BONGO_CAT_LINUX_WAYLAND_CURSOR_H

#include <stdint.h>

typedef struct BongoCatWaylandCursor BongoCatWaylandCursor;

/* Consumes the portal fd even on failure. Negotiation is asynchronous. With
 * unknown logical size (both dimensions zero), positions use stream pixels.
 * move runs on the PipeWire loop thread and must not call stop. */
BongoCatWaylandCursor *bongo_cat_wayland_cursor_start(int owned_fd, uint32_t node,
    int origin_x, int origin_y, int logical_width, int logical_height,
    void (*move)(void *data, double x, double y), void *data);

/* Call once, from the owning thread. No callbacks remain after it returns. */
void bongo_cat_wayland_cursor_stop(BongoCatWaylandCursor *cursor);

#endif
