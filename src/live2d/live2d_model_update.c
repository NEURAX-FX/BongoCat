#include "live2d_internal.h"

#include <math.h>
#include <string.h>

void l2d_model_save_parameters(L2dModel *m) {
    if (!m || !m->model) return;
    int pc = csmGetParameterCount(m->model);
    float *vals = csmGetParameterValues(m->model);
    if (!m->overrides_applied) {
        memcpy(m->baseline_params, vals, (size_t)pc * sizeof(float));
        memcpy(m->saved_params, vals, (size_t)pc * sizeof(float));
    } else {
        memcpy(m->saved_params, m->baseline_params, (size_t)pc * sizeof(float));
    }
    int partc = csmGetPartCount(m->model);
    memcpy(m->saved_parts, csmGetPartOpacities(m->model), (size_t)partc * sizeof(float));
}

void l2d_model_load_parameters(L2dModel *m) {
    if (!m || !m->model) return;
    int pc = csmGetParameterCount(m->model);
    memcpy(csmGetParameterValues(m->model), m->saved_params, (size_t)pc * sizeof(float));
}

void l2d_model_apply_overrides(L2dModel *m) {
    if (!m || !m->model) return;
    int pc = csmGetParameterCount(m->model);
    float *vals = csmGetParameterValues(m->model);
    const float *mins = csmGetParameterMinimumValues(m->model);
    const float *maxs = csmGetParameterMaximumValues(m->model);
    for (int i = 0; i < pc; ++i) {
        if (!m->override_flags[i]) continue;
        float v = m->override_values[i];
        if (v < mins[i]) v = mins[i];
        if (v > maxs[i]) v = maxs[i];
        vals[i] = v;
    }
    m->overrides_applied = true;
}

static bool snap_changed(float *snap, const float *cur, int count) {
    bool ch = false;
    for (int i = 0; i < count; ++i) {
        if (!ch && fabsf(snap[i] - cur[i]) > 0.00001f) ch = true;
        snap[i] = cur[i];
    }
    return ch;
}

bool l2d_model_update(L2dModel *m, float dt) {
    if (!m || !m->model || dt <= 0.0f) return false;
    if (dt > 0.25f) dt = 0.25f;
    bool motion_updated = m->suppress_eye_blink;
    l2d_model_load_parameters(m);
    m->overrides_applied = false;
    if (m->automatic_idle && l2d_motion_queue_finished(m) && m->idle_count > 0)
        l2d_motion_queue_start(m, m->idle_indices[0], 1);
    else if (!l2d_motion_queue_finished(m))
        motion_updated = l2d_motion_queue_update(m, dt) || motion_updated;
    l2d_model_expire_motion_runs(m);
    l2d_model_save_parameters(m);

    l2d_expr_update(m, dt);
    l2d_eye_blink_update(&m->eye_blink, m->model, dt, motion_updated);
    l2d_look_update(&m->look, m->model, dt);
    l2d_breath_update(&m->breath, m->model, dt);
    l2d_model_apply_overrides(m);
    l2d_physics_evaluate(&m->physics, m->model, dt, m->render_options.mver_projection);
    l2d_pose_update(&m->pose, m->model, dt);

    m->expression_frame_pending = false;
    l2d_model_expire_expression_fade(m);
    l2d_model_apply_overrides(m);
    csmResetDrawableDynamicFlags(m->model);
    csmUpdateModel(m->model);

    bool ch = snap_changed(m->param_snapshot, csmGetParameterValues(m->model),
        csmGetParameterCount(m->model));
    ch = snap_changed(m->part_snapshot, csmGetPartOpacities(m->model),
        csmGetPartCount(m->model)) || ch;
    if (fabsf(m->opacity_snapshot - m->model_opacity) > 0.00001f) ch = true;
    m->opacity_snapshot = m->model_opacity;
    return ch;
}

void l2d_model_draw(L2dModel *m) {
    if (!m || !m->model || m->width <= 0 || m->height <= 0) return;
    L2dMat4 proj;
    l2d_model_build_projection(m, &proj, m->vp_w, m->vp_h);
    l2d_model_apply_viewport_projection(m, &proj);
    m->visual_state = (BongoCatLive2DVisualState){0};
    m->visual_state.fit_scale = 1.0f;
    m->visual_state.mver_projection = m->render_options.mver_projection;
    l2d_model_record_visible_state(m, &proj);
    m->visual_state_ready = true;
    l2d_renderer_draw(m, &proj);
}

void l2d_model_prepare_viewer_audit(L2dModel *m) {
    if (!m || !m->model) return;
    m->automatic_idle = false;
    m->suppress_eye_blink = true;
    l2d_motion_queue_stop_all(m);
    l2d_model_clear_motion_runs(m);
    int pc = csmGetParameterCount(m->model);
    memset(m->override_flags, 0, (size_t)pc);
    memset(m->override_values, 0, (size_t)pc * sizeof(float));
    m->overrides_applied = false;
    memcpy(csmGetParameterValues(m->model), csmGetParameterDefaultValues(m->model),
        (size_t)pc * sizeof(float));
    l2d_model_save_parameters(m);
}

bool l2d_model_prepare_cover_capture(L2dModel *m) {
    if (!m || !m->model) return false;
    l2d_model_settle_expression_for_cover(m);
    l2d_model_apply_overrides(m);
    csmUpdateModel(m->model);
    return true;
}

bool l2d_model_set_parameter(L2dModel *m, const char *id, float value) {
    if (!m || !m->model || !id) return false;
    int idx = l2d_find_param(m->model, id);
    if (idx < 0) return false;
    m->override_values[idx] = value;
    m->override_flags[idx] = 1;
    if (m->overrides_applied) {
        const float *mins = csmGetParameterMinimumValues(m->model);
        const float *maxs = csmGetParameterMaximumValues(m->model);
        if (value < mins[idx]) value = mins[idx];
        if (value > maxs[idx]) value = maxs[idx];
        csmGetParameterValues(m->model)[idx] = value;
    } else {
        l2d_model_apply_overrides(m);
    }
    return true;
}

bool l2d_model_get_parameter(const L2dModel *m, const char *id,
    BongoCatParameterRange *range) {
    if (!m || !m->model || !id || !range) return false;
    int idx = l2d_find_param(m->model, id);
    if (idx < 0) return false;
    range->minimum = csmGetParameterMinimumValues(m->model)[idx];
    range->maximum = csmGetParameterMaximumValues(m->model)[idx];
    range->value = csmGetParameterValues(m->model)[idx];
    return true;
}
