#include "live2d_internal.h"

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

static bool apply_curve_val(L2dModel *m, const L2dMotionStateCurve *c, float v) {
    if (!m || !m->model) return false;
    int pc = csmGetParameterCount(m->model);
    if (c->parameter >= 0 && c->parameter < pc) {
        m->baseline_params[c->parameter] = v;
        float disp = (m->overrides_applied && m->override_flags[c->parameter])
            ? m->override_values[c->parameter] : v;
        csmGetParameterValues(m->model)[c->parameter] = disp;
        return true;
    }
    int partc = csmGetPartCount(m->model);
    if (c->part >= 0 && c->part < partc) {
        csmGetPartOpacities(m->model)[c->part] = v;
        return true;
    }
    if (c->model_opacity) { m->model_opacity = v; return true; }
    return false;
}

static void record_run(L2dModel *m, uint64_t handle, int canon, bool sel, bool com) {
    if (m->motion_run_count == 32) {
        memmove(&m->motion_runs[0], &m->motion_runs[1], 31 * sizeof(L2dMotionRun));
        m->motion_run_count = 31;
    }
    L2dMotionRun *r = &m->motion_runs[m->motion_run_count++];
    r->handle = handle; r->motion_idx = canon; r->selected = sel;
    r->committed = com; r->one_shot = !motion_is_persistent_idx(m, canon);
}

static void stop_runs_for(L2dModel *m, int canon) {
    size_t w = 0;
    for (size_t i = 0; i < m->motion_run_count; ++i)
        if (m->motion_runs[i].motion_idx != canon) m->motion_runs[w++] = m->motion_runs[i];
    m->motion_run_count = w;
}

static bool restore_defaults_idx(L2dModel *m, int canon) {
    bool had = false;
    for (size_t i = 0; i < m->motion_run_count; ++i)
        if (m->motion_runs[i].motion_idx == canon) { had = true; break; }
    stop_runs_for(m, canon);
    bool restored = false;
    const L2dMotionState *st = &m->motion_states[canon];
    for (size_t i = 0; i < st->curve_count; ++i)
        restored = apply_curve_val(m, &st->curves[i], st->curves[i].normal) || restored;
    if (!restored) return had;
    l2d_model_save_parameters(m);
    return true;
}

void l2d_model_clear_motion_runs(L2dModel *m) {
    if (m) m->motion_run_count = 0;
}

void l2d_model_expire_motion_runs(L2dModel *m) {
    size_t w = 0;
    for (size_t i = 0; i < m->motion_run_count; ++i) {
        L2dMotionRun r = m->motion_runs[i];
        if (l2d_motion_entry_active(m, r.handle)) {
            m->motion_runs[w++] = r;
            continue;
        }
        bool repl = false;
        for (size_t j = 0; j < m->motion_run_count; ++j)
            if (j != i && m->motion_runs[j].motion_idx == r.motion_idx &&
                l2d_motion_entry_active(m, m->motion_runs[j].handle)) { repl = true; break; }
        if (l2d_motion_run_clears_selection(r.one_shot, r.committed, repl))
            m->motion_selected[r.motion_idx] = false;
        if (!r.committed && m->preview_active && r.motion_idx == m->preview_canonical)
            m->preview_completed = true;
    }
    m->motion_run_count = w;
}

bool l2d_model_start_motion(L2dModel *m, const char *group, int index) {
    int idx = find_motion_idx(m, group, index);
    if (idx < 0) return false;
    int canon = m->toggle_owner[idx];
    int partner = m->toggle_partner[canon];
    bool active = m->motion_selected[canon];
    bool pers = motion_is_persistent_idx(m, canon);
    bool sel = pers ? !active : true;
    int play = (active && pers && partner < 0) ? -1
        : ((active && partner >= 0) ? partner : canon);
    if (play < 0) {
        if (!restore_defaults_idx(m, canon)) return false;
        m->motion_selected[canon] = false;
        return true;
    }
    uint64_t h = l2d_motion_queue_start(m, play, 2);
    if (!h) return false;
    m->motion_selected[canon] = sel;
    record_run(m, h, canon, sel, true);
    return true;
}

bool l2d_model_restore_motion_state(L2dModel *m, const char *group, int index) {
    int idx = find_motion_idx(m, group, index);
    if (idx < 0) return false;
    int canon = m->toggle_owner[idx];
    if (!motion_is_persistent_idx(m, canon)) return false;
    stop_runs_for(m, canon);
    bool restored = false;
    const L2dMotionState *st = &m->motion_states[canon];
    for (size_t i = 0; i < st->curve_count; ++i)
        restored = apply_curve_val(m, &st->curves[i], st->curves[i].end) || restored;
    if (!restored) return false;
    m->motion_selected[canon] = true;
    l2d_model_save_parameters(m);
    return true;
}

bool l2d_model_motion_selected(const L2dModel *m, const char *group, int index) {
    int idx = find_motion_idx(m, group, index);
    return idx >= 0 && m->motion_selected[m->toggle_owner[idx]];
}

bool l2d_model_motion_persistent(const L2dModel *m, const char *group, int index) {
    int idx = find_motion_idx(m, group, index);
    return idx >= 0 && motion_is_persistent_idx(m, idx);
}

bool l2d_model_motion_visible(const L2dModel *m, const char *group, int index) {
    int idx = find_motion_idx(m, group, index);
    if (idx < 0) return false;
    return m->toggle_owner[idx] == idx;
}

bool l2d_model_motion_same_toggle(const L2dModel *m, const char *lg, int li,
    const char *rg, int ri) {
    int a = find_motion_idx(m, lg, li), b = find_motion_idx(m, rg, ri);
    return a >= 0 && b >= 0 && m->toggle_owner[a] == m->toggle_owner[b];
}
