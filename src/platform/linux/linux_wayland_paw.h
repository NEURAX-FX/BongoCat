#ifndef BONGO_CAT_LINUX_WAYLAND_PAW_H
#define BONGO_CAT_LINUX_WAYLAND_PAW_H

#include <stdbool.h>

typedef struct BongoCatWaylandPaw BongoCatWaylandPaw;

/* For an explicitly enabled, visible keyboard pet in a native niri session.
 * Connects asynchronously. key runs on one worker thread and only receives
 * static model-keycap names and their display state, never text. */
BongoCatWaylandPaw *bongo_cat_wayland_paw_start(
    void (*key)(void *data, const char *model_key, bool down), void *data);

/* Call once from outside key. Held keycaps are released before returning;
 * keep data alive until then. NULL is OK. */
void bongo_cat_wayland_paw_stop(BongoCatWaylandPaw *paw);

#endif
