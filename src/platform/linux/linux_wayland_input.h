#ifndef BONGO_CAT_LINUX_WAYLAND_INPUT_H
#define BONGO_CAT_LINUX_WAYLAND_INPUT_H

#include "bongo_cat/platform.h"

void bongo_cat_wayland_input_start(BongoCatPlatform *platform, bool visible);
void bongo_cat_wayland_input_visible(BongoCatPlatform *platform, bool visible);
void bongo_cat_wayland_input_stop(BongoCatPlatform *platform);
bool bongo_cat_wayland_has_cursor(const BongoCatPlatform *platform);

#endif
