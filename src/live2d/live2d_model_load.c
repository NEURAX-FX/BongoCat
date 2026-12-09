#include "live2d_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void join_rel(char *dst, size_t cap, const char *dir, const char *rel) {
    snprintf(dst, cap, "%s%s", dir ? dir : "", rel ? rel : "");
}

static void release_textures(L2dModel *m) {
    if (!m) return;
    for (size_t i = 0; i < m->texture_count; ++i)
        if (m->textures && m->textures[i]) glDeleteTextures(1, &m->textures[i]);
    free(m->textures); m->textures = NULL;
    free(m->texture_alpha); m->texture_alpha = NULL;
    m->texture_count = 0;
}

void l2d_model_destroy(L2dModel *m) {
    if (!m) return;
    l2d_renderer_destroy(&m->renderer);
    release_textures(m);
    for (size_t i = 0; i < m->motion_count; ++i) {
        l2d_motion_free(&m->motions[i]);
        l2d_motion_state_free(&m->motion_states[i]);
    }
    free(m->motions); free(m->motion_states);
    free(m->toggle_owner); free(m->toggle_partner);
    free(m->motion_selected); free(m->idle_indices);
    for (size_t i = 0; i < m->expression_count; ++i) l2d_expr_free(&m->expressions[i]);
    free(m->expressions);
    l2d_physics_free(&m->physics);
    l2d_pose_free(&m->pose);
    l2d_eye_blink_free(&m->eye_blink);
    free(m->saved_params); free(m->saved_parts);
    free(m->baseline_params); free(m->override_values);
    free(m->override_flags); free(m->param_snapshot); free(m->part_snapshot);
    free(m->preview_params); free(m->preview_parts);
    l2d_aligned_free(m->model_buf);
    l2d_aligned_free(m->moc_buf);
    l2d_setting_free(&m->setting);
    free(m);
}

static bool load_moc_core(L2dModel *m, BongoCatError *error) {
    char full[BONGO_CAT_PATH_CAP];
    join_rel(full, sizeof(full), m->directory, m->setting.moc_file);
    size_t msz = 0;
    unsigned char *raw_moc = l2d_read_file(full, 64 * 1024 * 1024, &msz);
    if (!raw_moc) {
        bongo_cat_error_set(error, BONGO_CAT_ERROR_IO,
            "Cannot read moc3: %s", m->setting.moc_file);
        return false;
    }
    m->moc_buf = l2d_aligned_alloc(csmAlignofMoc, msz);
    if (!m->moc_buf) { free(raw_moc); return false; }
    memcpy(m->moc_buf, raw_moc, msz);
    free(raw_moc);
    if (!csmHasMocConsistency(m->moc_buf, (unsigned int)msz)) {
        bongo_cat_error_set(error, BONGO_CAT_ERROR_CUBISM,
            "PurismCore rejected moc3 consistency: %s", m->setting.moc_file);
        return false;
    }
    m->moc = csmReviveMocInPlace(m->moc_buf, (unsigned int)msz);
    if (!m->moc) {
        bongo_cat_error_set(error, BONGO_CAT_ERROR_CUBISM,
            "PurismCore rejected moc3: %s", m->setting.moc_file);
        return false;
    }
    unsigned int mod_sz = csmGetSizeofModel(m->moc);
    m->model_buf = l2d_aligned_alloc(csmAlignofModel, mod_sz);
    if (!m->model_buf) return false;
    m->model = csmInitializeModelInPlace(m->moc, m->model_buf, mod_sz);
    if (!m->model) {
        bongo_cat_error_set(error, BONGO_CAT_ERROR_CUBISM,
            "PurismCore failed to initialize model: %s", m->setting.moc_file);
        return false;
    }
    csmVector2 size_px = {0, 0}, origin_px = {0, 0};
    csmReadCanvasInfo(m->model, &size_px, &origin_px, &m->pixels_per_unit);
    m->canvas_w_px = size_px.X; m->canvas_h_px = size_px.Y;
    m->origin_x = origin_px.X; m->origin_y = origin_px.Y;
    float cw = m->pixels_per_unit > 0.0f ? (m->canvas_w_px / m->pixels_per_unit) : 2.0f;
    float ch = m->pixels_per_unit > 0.0f ? (m->canvas_h_px / m->pixels_per_unit) : 2.0f;
    l2d_setup_model_matrix(&m->model_matrix, &m->setting.layout, cw, ch);
    return true;
}

bool l2d_model_load(L2dModel *m, const char *dir, const char *setting_file,
    bool direct_textures, BongoCatLive2DLoadProgress progress, void *userdata,
    BongoCatError *error) {
    if (!m || !dir || !setting_file) return false;
    m->direct_textures = direct_textures;
    m->automatic_idle = true;
    m->expression_index = -1;
    m->model_opacity = 1.0f;
    m->opacity_snapshot = 1.0f;
    size_t dlen = strlen(dir);
    if (dlen > 0 && dir[dlen - 1] != '/' && dir[dlen - 1] != '\\')
        snprintf(m->directory, sizeof(m->directory), "%s/", dir);
    else
        snprintf(m->directory, sizeof(m->directory), "%s", dir);

    char full[BONGO_CAT_PATH_CAP];
    join_rel(full, sizeof(full), m->directory, setting_file);
    size_t jsz = 0;
    unsigned char *jbuf = l2d_read_file(full, 4 * 1024 * 1024, &jsz);
    if (!jbuf) {
        bongo_cat_error_set(error, BONGO_CAT_ERROR_IO,
            "Cannot read model setting: %s", setting_file);
        return false;
    }
    bool parsed = l2d_setting_parse(&m->setting, jbuf, jsz, setting_file, error);
    free(jbuf);
    if (!parsed) return false;
    if (progress) progress(userdata, 0.10f);
    if (!load_moc_core(m, error)) return false;

    int pc = csmGetParameterCount(m->model), partc = csmGetPartCount(m->model);
    size_t psz = (size_t)(pc > 0 ? pc : 1), ptsz = (size_t)(partc > 0 ? partc : 1);
    m->saved_params = (float *)calloc(psz, sizeof(float));
    m->saved_parts = (float *)calloc(ptsz, sizeof(float));
    m->baseline_params = (float *)calloc(psz, sizeof(float));
    m->override_values = (float *)calloc(psz, sizeof(float));
    m->override_flags = (uint8_t *)calloc(psz, sizeof(uint8_t));
    m->param_snapshot = (float *)calloc(psz, sizeof(float));
    m->part_snapshot = (float *)calloc(ptsz, sizeof(float));
    if (progress) progress(userdata, 0.25f);

    if (m->setting.expression_count > 0) {
        m->expressions = (L2dExpression *)calloc(m->setting.expression_count,
            sizeof(L2dExpression));
        for (size_t i = 0; i < m->setting.expression_count; ++i) {
            join_rel(full, sizeof(full), m->directory, m->setting.expressions[i].file);
            size_t esz = 0;
            unsigned char *ebuf = l2d_read_file(full, 4 * 1024 * 1024, &esz);
            if (!ebuf) continue;
            if (l2d_expr_load(&m->expressions[m->expression_count],
                    m->setting.expressions[i].name, ebuf, esz, m->model))
                m->expression_count++;
            free(ebuf);
        }
    }
    if (progress) progress(userdata, 0.31f);

    if (m->setting.physics_file) {
        join_rel(full, sizeof(full), m->directory, m->setting.physics_file);
        size_t bsz = 0;
        unsigned char *buf = l2d_read_file(full, 4 * 1024 * 1024, &bsz);
        if (buf) { l2d_physics_load(&m->physics, buf, bsz, m->model); free(buf); }
    }
    if (m->setting.pose_file) {
        join_rel(full, sizeof(full), m->directory, m->setting.pose_file);
        size_t bsz = 0;
        unsigned char *buf = l2d_read_file(full, 4 * 1024 * 1024, &bsz);
        if (buf) { l2d_pose_load(&m->pose, buf, bsz, m->model); free(buf); }
    }
    l2d_look_init(&m->look, m->model);
    l2d_breath_init(&m->breath, m->model);
    l2d_eye_blink_init(&m->eye_blink, m->model,
        m->setting.eye_blink_ids, m->setting.eye_blink_count);
    if (progress) progress(userdata, 0.35f);

    if (m->setting.motion_count > 0) {
        size_t cap = m->setting.motion_count;
        m->motions = (L2dMotion *)calloc(cap, sizeof(L2dMotion));
        m->motion_states = (L2dMotionState *)calloc(cap, sizeof(L2dMotionState));
        m->toggle_owner = (int *)calloc(cap, sizeof(int));
        m->toggle_partner = (int *)calloc(cap, sizeof(int));
        m->motion_selected = (bool *)calloc(cap, sizeof(bool));
        m->idle_indices = (int *)calloc(cap, sizeof(int));
        for (size_t i = 0; i < cap; ++i) {
            if (progress) progress(userdata, 0.35f + 0.14f * (float)(i + 1) / (float)cap);
            join_rel(full, sizeof(full), m->directory, m->setting.motions[i].file);
            size_t bsz = 0;
            unsigned char *buf = l2d_read_file(full, 16 * 1024 * 1024, &bsz);
            if (!buf) continue;
            size_t idx = m->motion_count;
            if (l2d_motion_load(&m->motions[idx], &m->setting.motions[i],
                    buf, bsz, m->model)) {
                l2d_motion_state_load(m, idx, &m->setting.motions[i], buf, bsz);
                if (strcmp(m->setting.motions[i].group, "Idle") == 0)
                    m->idle_indices[m->idle_count++] = (int)idx;
                m->motion_count++;
            }
            free(buf);
        }
        l2d_motion_states_pair(m);
    }
    l2d_model_save_parameters(m);
    if (progress) progress(userdata, 0.49f);
    return true;
}

typedef struct TexProgCtx {
    BongoCatLive2DLoadProgress cb;
    void *userdata;
    float start, span;
} TexProgCtx;

static void tex_prog_cb(void *ud, float p) {
    TexProgCtx *c = (TexProgCtx *)ud;
    if (c && c->cb) c->cb(c->userdata, c->start + c->span * p);
}

bool l2d_model_load_textures(L2dModel *m, BongoCatError *error,
    BongoCatLive2DLoadProgress progress, void *userdata) {
    release_textures(m);
    size_t count = m->setting.texture_count;
    m->textures = (GLuint *)calloc(count > 0 ? count : 1, sizeof(GLuint));
    m->texture_alpha = (BongoCatImageAlphaMask *)calloc(
        count > 0 ? count : 1, sizeof(BongoCatImageAlphaMask));
    m->texture_count = count;
    TexProgCtx ctx = {progress, userdata, 0.50f,
        0.45f / (float)(count > 0 ? count : 1)};
    for (size_t i = 0; i < count; ++i) {
        char full[BONGO_CAT_PATH_CAP];
        join_rel(full, sizeof(full), m->directory, m->setting.textures[i]);
        ctx.start = 0.50f + 0.45f * (float)i / (float)count;
        m->textures[i] = bongo_cat_image_texture_model(full, m->direct_textures,
            NULL, NULL, &m->texture_alpha[i],
            progress ? tex_prog_cb : NULL, &ctx, error);
        if (!m->textures[i]) { release_textures(m); return false; }
        if (progress) progress(userdata, 0.50f + 0.45f * (float)(i + 1) / (float)count);
    }
    l2d_model_prepare_expression_frame(m);
    l2d_renderer_destroy(&m->renderer);
    if (!l2d_renderer_init(&m->renderer, m->model, error)) {
        release_textures(m);
        return false;
    }
    return true;
}
