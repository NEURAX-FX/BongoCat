#include "live2d_internal.h"

#include <stdlib.h>
#include <string.h>

static int find_motion_idx(const L2dModel *m, const char *group, int index) {
    if (!m || !group || index < 0) return -1;
    for (size_t i = 0; i < m->motion_count; ++i)
        if (m->motions[i].index == index && strcmp(m->motions[i].group, group) == 0)
            return (int)i;
    return -1;
}

static bool motion_is_persistent_idx(const L2dModel *m, int idx) {
    int canon = m->toggle_owner[idx];
    if (m->toggle_partner[canon] >= 0) return true;
    return l2d_motion_enables_state(&m->motion_states[canon]);
}

static void capture_preview(L2dModel *m) {
    if (!m || !m->model || m->preview_active) return;
    int pcount = csmGetParameterCount(m->model);
    int partc = csmGetPartCount(m->model);
    bool was_applied = m->overrides_applied;
    float *vals = csmGetParameterValues(m->model);
    float *cur = (float *)malloc((size_t)(pcount > 0 ? pcount : 1) * sizeof(float));
    if (!cur) return;
    memcpy(cur, vals, (size_t)pcount * sizeof(float));
    l2d_model_load_parameters(m);
    m->overrides_applied = false;
    memcpy(m->baseline_params, vals, (size_t)pcount * sizeof(float));
    free(m->preview_params);
    m->preview_params = (float *)malloc((size_t)(pcount > 0 ? pcount : 1) * sizeof(float));
    if (m->preview_params) memcpy(m->preview_params, vals, (size_t)pcount * sizeof(float));
    memcpy(vals, cur, (size_t)pcount * sizeof(float));
    free(cur);
    if (was_applied) l2d_model_apply_overrides(m);
    free(m->preview_parts);
    m->preview_parts = (float *)malloc((size_t)(partc > 0 ? partc : 1) * sizeof(float));
    if (m->preview_parts)
        memcpy(m->preview_parts, csmGetPartOpacities(m->model),
            (size_t)partc * sizeof(float));
    m->preview_opacity = m->model_opacity;
    m->preview_active = true;
}

static void restore_preview_state(L2dModel *m) {
    if (!m || !m->model || !m->preview_active) return;
    l2d_motion_queue_stop_all(m);
    l2d_model_clear_motion_runs(m);
    m->overrides_applied = false;
    int pcount = csmGetParameterCount(m->model);
    if (m->preview_params)
        memcpy(csmGetParameterValues(m->model), m->preview_params,
            (size_t)pcount * sizeof(float));
    l2d_model_save_parameters(m);
    int partc = csmGetPartCount(m->model);
    if (m->preview_parts)
        memcpy(csmGetPartOpacities(m->model), m->preview_parts,
            (size_t)partc * sizeof(float));
    m->model_opacity = m->preview_opacity;
    l2d_model_apply_overrides(m);
}

bool l2d_model_preview_motion(L2dModel *m, const char *group, int index) {
    if (!m || !m->model || !group || index < 0) return false;
    if (m->preview_active) restore_preview_state(m);
    else capture_preview(m);
    int idx = find_motion_idx(m, group, index);
    if (idx < 0) { l2d_model_restore_motion_preview(m); return false; }
    int canon = m->toggle_owner[idx];
    m->preview_canonical = canon;
    bool active = m->motion_selected[canon];
    bool pers = motion_is_persistent_idx(m, canon);
    int partner = m->toggle_partner[canon];
    m->preview_selected = pers ? !active : true;
    int play = (active && pers && partner < 0) ? -1
        : ((active && partner >= 0) ? partner : canon);
    if (active && !pers) { m->preview_selected = false; play = -1; }
    m->preview_completed = false;
    if (play < 0) {
        const L2dMotionState *st = &m->motion_states[canon];
        int pc = csmGetParameterCount(m->model);
        int partc = csmGetPartCount(m->model);
        for (size_t i = 0; i < st->curve_count; ++i) {
            const L2dMotionStateCurve *c = &st->curves[i];
            if (c->parameter >= 0 && c->parameter < pc) {
                m->baseline_params[c->parameter] = c->normal;
                csmGetParameterValues(m->model)[c->parameter] =
                    (m->overrides_applied && m->override_flags[c->parameter])
                        ? m->override_values[c->parameter] : c->normal;
            } else if (c->part >= 0 && c->part < partc) {
                csmGetPartOpacities(m->model)[c->part] = c->normal;
            } else if (c->model_opacity) {
                m->model_opacity = c->normal;
            }
        }
        l2d_model_save_parameters(m);
        return true;
    }
    uint64_t h = l2d_motion_queue_start(m, play, 2);
    if (!h) { l2d_model_restore_motion_preview(m); return false; }
    if (m->motion_run_count < 32) {
        L2dMotionRun *r = &m->motion_runs[m->motion_run_count++];
        r->handle = h; r->motion_idx = canon; r->selected = m->preview_selected;
        r->committed = false; r->one_shot = !pers;
    }
    return true;
}

bool l2d_model_commit_motion_preview(L2dModel *m, const char *group, int index) {
    if (!m || !m->preview_active || !group || index < 0) return false;
    int idx = find_motion_idx(m, group, index);
    if (idx < 0) return false;
    int canon = m->toggle_owner[idx];
    if (canon != m->preview_canonical) return false;
    m->motion_selected[canon] = m->preview_selected;
    for (size_t i = 0; i < m->motion_run_count; ++i)
        if (!m->motion_runs[i].committed && m->motion_runs[i].motion_idx == canon)
            m->motion_runs[i].committed = true;
    if (m->preview_completed && !motion_is_persistent_idx(m, canon))
        m->motion_selected[canon] = false;
    free(m->preview_params); m->preview_params = NULL;
    free(m->preview_parts); m->preview_parts = NULL;
    m->preview_active = false;
    m->preview_completed = false;
    return true;
}

bool l2d_model_restore_motion_preview(L2dModel *m) {
    if (!m || !m->preview_active) return false;
    restore_preview_state(m);
    free(m->preview_params); m->preview_params = NULL;
    free(m->preview_parts); m->preview_parts = NULL;
    m->preview_active = false;
    m->preview_completed = false;
    return true;
}
