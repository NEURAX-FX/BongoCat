#include "live2d_internal.h"

#include <SDL3/SDL_log.h>
#include <SDL3/SDL_video.h>
#include <stdlib.h>

static void purism_log_cb(const char *msg) {
    if (msg) SDL_Log("[PurismCore] %s", msg);
}

static void retire_previous(BongoCatLive2D *rt, L2dModel *previous) {
    if (!rt || !previous) return;
    if (rt->retired_count == 8) {
        l2d_model_destroy(rt->retired[0].model);
        for (unsigned i = 1; i < rt->retired_count; ++i)
            rt->retired[i - 1] = rt->retired[i];
        rt->retired_count--;
    }
    L2dRetiredModel *slot = &rt->retired[rt->retired_count++];
    slot->model = previous;
    slot->frames_remaining = 3;
}

static void tick_retired(BongoCatLive2D *rt) {
    if (!rt) return;
    unsigned w = 0;
    for (unsigned i = 0; i < rt->retired_count; ++i) {
        if (rt->retired[i].frames_remaining > 1) {
            rt->retired[i].frames_remaining--;
            rt->retired[w++] = rt->retired[i];
        } else {
            l2d_model_destroy(rt->retired[i].model);
        }
    }
    rt->retired_count = w;
}

BongoCatLive2D *bongo_cat_live2d_create(const char *asset_root,
    BongoCatError *error) {
    (void)asset_root;
    BongoCatLive2D *rt = (BongoCatLive2D *)calloc(1, sizeof(*rt));
    if (!rt) {
        bongo_cat_error_set(error, BONGO_CAT_ERROR_MEMORY,
            "Cannot allocate Live2D runtime");
        return NULL;
    }
    csmSetLogFunction(purism_log_cb);
    SDL_Log("[runtime] Live2D Core initialized: %s",
        csmGetExtendedVersionString());
    return rt;
}

void bongo_cat_live2d_destroy(BongoCatLive2D *rt) {
    if (!rt) return;
    l2d_model_destroy(rt->model);
    for (unsigned i = 0; i < rt->retired_count; ++i)
        l2d_model_destroy(rt->retired[i].model);
    free(rt);
}

BongoCatResult bongo_cat_live2d_load(BongoCatLive2D *rt, const char *directory,
    const char *setting, bool preset,
    const BongoCatLive2DRenderOptions *render_options,
    BongoCatLive2DLoadProgress progress, void *userdata,
    BongoCatError *error) {
    if (!rt) return BONGO_CAT_ERROR_ARGUMENT;
    L2dModel *previous = rt->model;
    L2dModel *model = (L2dModel *)calloc(1, sizeof(*model));
    if (!model) {
        bongo_cat_error_set(error, BONGO_CAT_ERROR_MEMORY,
            "Cannot allocate Live2D model");
        return BONGO_CAT_ERROR_MEMORY;
    }
    if (render_options) model->render_options = *render_options;
    if (!l2d_model_load(model, directory, setting, preset, progress, userdata, error)) {
        l2d_model_destroy(model);
        return error ? error->code : BONGO_CAT_ERROR_CUBISM;
    }
    model->width = rt->width;
    model->height = rt->height;
    l2d_model_update_viewport(model);
    if (!l2d_model_load_textures(model, error, progress, userdata)) {
        BongoCatResult res = error ? error->code : BONGO_CAT_ERROR_CUBISM;
        l2d_model_destroy(model);
        return res;
    }
    GLenum ready_err = glGetError();
    SDL_Log("[runtime] Live2D resource handoff: stage=replacement-ready "
        "new_textures=%zu previous_textures=%zu current_window=%p "
        "current_context=%p gl_error=0x%x",
        model->texture_count, previous ? previous->texture_count : 0,
        (void *)SDL_GL_GetCurrentWindow(),
        (void *)SDL_GL_GetCurrentContext(), (unsigned)ready_err);
    if (progress) progress(userdata, 1.0f);
    rt->model = model;
    retire_previous(rt, previous);
    SDL_Log("[runtime] Live2D resource handoff: stage=retirement-queued "
        "previous=%d previous_textures=%zu queue=%u frames=%u",
        previous != NULL, previous ? previous->texture_count : 0,
        rt->retired_count, previous ? 3u : 0u);
    GLenum done_err = glGetError();
    SDL_Log("[runtime] Live2D resource handoff: stage=complete "
        "new_textures=%zu current_window=%p current_context=%p gl_error=0x%x",
        model->texture_count,
        (void *)SDL_GL_GetCurrentWindow(),
        (void *)SDL_GL_GetCurrentContext(), (unsigned)done_err);
    return BONGO_CAT_OK;
}

bool bongo_cat_live2d_ready(const BongoCatLive2D *rt) {
    return rt && rt->model && rt->model->model;
}

bool bongo_cat_live2d_canvas_size(const BongoCatLive2D *rt, int *w, int *h) {
    return rt && rt->model && l2d_model_canvas_size(rt->model, w, h);
}

bool bongo_cat_live2d_frame(const BongoCatLive2D *rt, BongoCatLive2DFrame *f) {
    if (!rt || !rt->model || !rt->model->model || !f) return false;
    *f = rt->model->frame;
    return true;
}

bool bongo_cat_live2d_viewport(const BongoCatLive2D *rt,
    int *x, int *y, int *w, int *h) {
    if (!rt || !rt->model || !rt->model->model || !x || !y || !w || !h) return false;
    *x = rt->model->vp_x; *y = rt->model->vp_y;
    *w = rt->model->vp_w; *h = rt->model->vp_h;
    return true;
}

void bongo_cat_live2d_resize(BongoCatLive2D *rt, int w, int h) {
    if (!rt) return;
    rt->width = w; rt->height = h;
    if (rt->model) {
        rt->model->width = w; rt->model->height = h;
        l2d_model_update_viewport(rt->model);
    }
}

void bongo_cat_live2d_reshape(BongoCatLive2D *rt, int w, int h) {
    bongo_cat_live2d_resize(rt, w, h);
}

bool bongo_cat_live2d_update(BongoCatLive2D *rt, float dt) {
    return rt && rt->model && l2d_model_update(rt->model, dt);
}

void bongo_cat_live2d_draw(BongoCatLive2D *rt) {
    if (!rt) return;
    if (rt->model) l2d_model_draw(rt->model);
    tick_retired(rt);
}

void bongo_cat_live2d_set_mirror(BongoCatLive2D *rt, bool mirror) {
    if (rt && rt->model) rt->model->mirror = mirror;
}

void bongo_cat_live2d_set_render_options(BongoCatLive2D *rt,
    const BongoCatLive2DRenderOptions *options) {
    if (rt && rt->model && options) rt->model->render_options = *options;
}

void bongo_cat_live2d_set_dragging(BongoCatLive2D *rt, float x, float y) {
    if (rt && rt->model) l2d_look_set_target(&rt->model->look, x, y, false);
}

void bongo_cat_live2d_set_centered_dragging(BongoCatLive2D *rt, float x, float y) {
    if (rt && rt->model) l2d_look_set_target(&rt->model->look, x, y, true);
}

void bongo_cat_live2d_prepare_viewer_audit(BongoCatLive2D *rt) {
    if (rt && rt->model) l2d_model_prepare_viewer_audit(rt->model);
}

bool bongo_cat_live2d_prepare_cover_capture(BongoCatLive2D *rt) {
    return rt && rt->model && l2d_model_prepare_cover_capture(rt->model);
}

bool bongo_cat_live2d_set_parameter(BongoCatLive2D *rt, const char *id, float v) {
    return rt && rt->model && l2d_model_set_parameter(rt->model, id, v);
}

bool bongo_cat_live2d_parameter(BongoCatLive2D *rt, const char *id,
    BongoCatParameterRange *range) {
    return rt && rt->model && l2d_model_get_parameter(rt->model, id, range);
}

bool bongo_cat_live2d_start_motion(BongoCatLive2D *rt, const char *g, int idx) {
    return rt && rt->model && l2d_model_start_motion(rt->model, g, idx);
}

bool bongo_cat_live2d_restore_motion_state(BongoCatLive2D *rt, const char *g, int idx) {
    return rt && rt->model && l2d_model_restore_motion_state(rt->model, g, idx);
}

bool bongo_cat_live2d_preview_motion(BongoCatLive2D *rt, const char *g, int idx) {
    return rt && rt->model && l2d_model_preview_motion(rt->model, g, idx);
}

bool bongo_cat_live2d_restore_motion_preview(BongoCatLive2D *rt) {
    return rt && rt->model && l2d_model_restore_motion_preview(rt->model);
}

bool bongo_cat_live2d_commit_motion_preview(BongoCatLive2D *rt, const char *g, int idx) {
    return rt && rt->model && l2d_model_commit_motion_preview(rt->model, g, idx);
}

bool bongo_cat_live2d_motion_selected(const BongoCatLive2D *rt, const char *g, int idx) {
    return rt && rt->model && l2d_model_motion_selected(rt->model, g, idx);
}

bool bongo_cat_live2d_motion_persistent(const BongoCatLive2D *rt, const char *g, int idx) {
    return rt && rt->model && l2d_model_motion_persistent(rt->model, g, idx);
}

bool bongo_cat_live2d_motion_visible(const BongoCatLive2D *rt, const char *g, int idx) {
    return rt && rt->model && l2d_model_motion_visible(rt->model, g, idx);
}

bool bongo_cat_live2d_motion_same_toggle(const BongoCatLive2D *rt,
    const char *lg, int li, const char *rg, int ri) {
    return rt && rt->model && l2d_model_motion_same_toggle(rt->model, lg, li, rg, ri);
}

bool bongo_cat_live2d_set_expression(BongoCatLive2D *rt, int index) {
    return rt && rt->model && l2d_model_set_expression(rt->model, index);
}

int bongo_cat_live2d_expression(const BongoCatLive2D *rt) {
    return rt && rt->model ? rt->model->expression_index : -1;
}

bool bongo_cat_live2d_visual_state(const BongoCatLive2D *rt,
    BongoCatLive2DVisualState *state) {
    if (!rt || !rt->model || !state || !rt->model->visual_state_ready) return false;
    *state = rt->model->visual_state;
    return true;
}
