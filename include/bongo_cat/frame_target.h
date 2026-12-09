#ifndef BONGO_CAT_FRAME_TARGET_H
#define BONGO_CAT_FRAME_TARGET_H

#include "bongo_cat/common.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct BongoCatFrameTarget BongoCatFrameTarget;

BongoCatFrameTarget *bongo_cat_frame_target_create(BongoCatError *error);
void bongo_cat_frame_target_destroy(BongoCatFrameTarget *target);
bool bongo_cat_frame_target_begin(BongoCatFrameTarget *target,
    int width, int height, int requested_samples);
void bongo_cat_frame_target_resolve(BongoCatFrameTarget *target);
void bongo_cat_frame_target_blit_to_screen(BongoCatFrameTarget *target,
    int width, int height);
bool bongo_cat_frame_target_read_pixel(const BongoCatFrameTarget *target,
    int x, int y, unsigned char rgba[4]);
bool bongo_cat_frame_target_read_rgba(const BongoCatFrameTarget *target,
    int width, int height, unsigned char *pixels);
bool bongo_cat_frame_target_valid(const BongoCatFrameTarget *target);
int bongo_cat_frame_target_samples(const BongoCatFrameTarget *target);
void bongo_cat_frame_target_size(const BongoCatFrameTarget *target,
    int *width, int *height);

#ifdef __cplusplus
}
#endif

#endif
