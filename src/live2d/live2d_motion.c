#include "live2d_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <yyjson.h>

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static float ease_sine(float t) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    return 0.5f - 0.5f * cosf(t * 3.14159265f);
}

static float eval_bezier(float t, float x0, float y0, float x1, float y1,
    float x2, float y2, float x3, float y3) {
    float span = x3 - x0;
    float u = span > 1e-6f ? clampf((t - x0) / span, 0.0f, 1.0f) : 0.0f;
    for (int iter = 0; iter < 5; ++iter) {
        float inv = 1.0f - u;
        float bx = inv * inv * inv * x0 + 3.0f * inv * inv * u * x1 +
            3.0f * inv * u * u * x2 + u * u * u * x3;
        float dx = 3.0f * inv * inv * (x1 - x0) + 6.0f * inv * u * (x2 - x1) +
            3.0f * u * u * (x3 - x2);
        if (fabsf(dx) < 1e-6f) break;
        u = clampf(u - (bx - t) / dx, 0.0f, 1.0f);
    }
    float inv = 1.0f - u;
    return inv * inv * inv * y0 + 3.0f * inv * inv * u * y1 +
        3.0f * inv * u * u * y2 + u * u * u * y3;
}

static float eval_curve(const L2dCurve *c, float time) {
    if (!c || c->segment_count < 2) return 0.0f;
    const float *s = c->segments;
    size_t n = c->segment_count;
    float px = s[0], py = s[1];
    if (time <= px) return py;
    size_t cursor = 2;
    while (cursor < n) {
        int kind = (int)s[cursor++];
        if (kind == 0 && cursor + 1 < n) {
            float nx = s[cursor], ny = s[cursor + 1];
            cursor += 2;
            if (time <= nx) {
                float span = nx - px;
                float u = span > 1e-6f ? (time - px) / span : 0.0f;
                return py + (ny - py) * u;
            }
            px = nx; py = ny;
        } else if (kind == 1 && cursor + 5 < n) {
            float cx1 = s[cursor], cy1 = s[cursor + 1];
            float cx2 = s[cursor + 2], cy2 = s[cursor + 3];
            float nx = s[cursor + 4], ny = s[cursor + 5];
            cursor += 6;
            if (time <= nx)
                return eval_bezier(time, px, py, cx1, cy1, cx2, cy2, nx, ny);
            px = nx; py = ny;
        } else if (kind == 2 && cursor + 1 < n) {
            float nx = s[cursor], ny = s[cursor + 1];
            cursor += 2;
            if (time < nx) return py;
            px = nx; py = ny;
        } else if (kind == 3 && cursor + 1 < n) {
            float nx = s[cursor], ny = s[cursor + 1];
            cursor += 2;
            if (time <= nx) return ny;
            px = nx; py = ny;
        } else {
            break;
        }
    }
    return py;
}

bool l2d_motion_load(L2dMotion *out, const L2dMotionRef *ref,
    const unsigned char *bytes, size_t size, const csmModel *model) {
    memset(out, 0, sizeof(*out));
    yyjson_doc *doc = yyjson_read((const char *)bytes, size, 0);
    yyjson_val *root = doc ? yyjson_doc_get_root(doc) : NULL;
    yyjson_val *meta = yyjson_is_obj(root) ? yyjson_obj_get(root, "Meta") : NULL;
    if (!yyjson_is_obj(meta)) {
        if (doc) yyjson_doc_free(doc);
        return false;
    }
    out->key = l2d_strdup(ref->key);
    out->group = l2d_strdup(ref->group);
    out->index = ref->index;
    yyjson_val *dur = yyjson_obj_get(meta, "Duration");
    yyjson_val *loop = yyjson_obj_get(meta, "Loop");
    yyjson_val *fi = yyjson_obj_get(meta, "FadeInTime");
    yyjson_val *fo = yyjson_obj_get(meta, "FadeOutTime");
    out->duration = yyjson_is_num(dur) ? (float)yyjson_get_num(dur) : 0.0f;
    out->loop = yyjson_is_bool(loop) ? yyjson_get_bool(loop) : false;
    out->fade_in = ref->fade_in >= 0.0f ? ref->fade_in
        : (yyjson_is_num(fi) ? (float)yyjson_get_num(fi) : 1.0f);
    out->fade_out = ref->fade_out >= 0.0f ? ref->fade_out
        : (yyjson_is_num(fo) ? (float)yyjson_get_num(fo) : 1.0f);
    if (out->fade_in < 0.0f) out->fade_in = 1.0f;
    if (out->fade_out < 0.0f) out->fade_out = 1.0f;

    yyjson_val *curves = yyjson_obj_get(root, "Curves");
    if (yyjson_is_arr(curves) && yyjson_arr_size(curves) > 0) {
        size_t cap = yyjson_arr_size(curves);
        out->curves = (L2dCurve *)calloc(cap, sizeof(L2dCurve));
        size_t i, n; yyjson_val *cv;
        yyjson_arr_foreach(curves, i, n, cv) {
            if (!yyjson_is_obj(cv)) continue;
            const char *tgt = yyjson_get_str(yyjson_obj_get(cv, "Target"));
            const char *id = yyjson_get_str(yyjson_obj_get(cv, "Id"));
            yyjson_val *segs = yyjson_obj_get(cv, "Segments");
            if (!tgt || !id || !yyjson_is_arr(segs) || yyjson_arr_size(segs) < 2)
                continue;
            L2dCurve *c = &out->curves[out->curve_count++];
            c->id = l2d_strdup(id);
            c->model_index = -1;
            if (strcmp(tgt, "Parameter") == 0) {
                c->target = L2D_TARGET_PARAMETER;
                c->model_index = l2d_find_param(model, id);
            } else if (strcmp(tgt, "PartOpacity") == 0) {
                c->target = L2D_TARGET_PART_OPACITY;
                c->model_index = l2d_find_part(model, id);
            } else {
                c->target = L2D_TARGET_MODEL;
            }
            yyjson_val *cfi = yyjson_obj_get(cv, "FadeInTime");
            yyjson_val *cfo = yyjson_obj_get(cv, "FadeOutTime");
            c->fade_in = yyjson_is_num(cfi) ? (float)yyjson_get_num(cfi) : -1.0f;
            c->fade_out = yyjson_is_num(cfo) ? (float)yyjson_get_num(cfo) : -1.0f;
            size_t sc = yyjson_arr_size(segs), j, m; yyjson_val *sv;
            c->segments = (float *)malloc(sc * sizeof(float));
            c->segment_count = sc;
            yyjson_arr_foreach(segs, j, m, sv)
                c->segments[j] = yyjson_is_num(sv) ? (float)yyjson_get_num(sv) : 0.0f;
        }
    }
    yyjson_doc_free(doc);
    return true;
}

void l2d_motion_free(L2dMotion *m) {
    if (!m) return;
    free(m->key); free(m->group);
    for (size_t i = 0; i < m->curve_count; ++i) {
        free(m->curves[i].id);
        free(m->curves[i].segments);
    }
    free(m->curves);
    memset(m, 0, sizeof(*m));
}

uint64_t l2d_motion_queue_start(L2dModel *m, int motion_idx, int priority) {
    if (!m || motion_idx < 0 || (size_t)motion_idx >= m->motion_count) return 0;
    const L2dMotion *mot = &m->motions[motion_idx];
    for (size_t i = 0; i < m->motion_entry_count; ++i) {
        L2dMotionEntry *e = &m->motion_entries[i];
        if (!e->fading_out) {
            float fo = m->motions[e->motion_index].fade_out;
            e->fading_out = true;
            e->fade_out_seconds = fo;
            e->end_time = m->motion_clock + fo;
        }
    }
    if (m->motion_entry_count == 16) {
        memmove(&m->motion_entries[0], &m->motion_entries[1],
            15 * sizeof(L2dMotionEntry));
        m->motion_entry_count = 15;
    }
    L2dMotionEntry *e = &m->motion_entries[m->motion_entry_count++];
    memset(e, 0, sizeof(*e));
    e->motion_index = motion_idx;
    e->handle = ++m->next_handle;
    e->start_time = m->motion_clock;
    e->fade_in_start = m->motion_clock;
    e->end_time = mot->loop ? -1.0f : (m->motion_clock + mot->duration);
    e->state_time = m->motion_clock;
    e->priority = priority;
    return e->handle;
}

void l2d_motion_queue_stop_all(L2dModel *m) {
    if (m) m->motion_entry_count = 0;
}

bool l2d_motion_queue_finished(const L2dModel *m) {
    return !m || m->motion_entry_count == 0;
}

bool l2d_motion_entry_active(const L2dModel *m, uint64_t handle) {
    if (!m || handle == 0) return false;
    for (size_t i = 0; i < m->motion_entry_count; ++i)
        if (m->motion_entries[i].handle == handle && !m->motion_entries[i].finished)
            return true;
    return false;
}

bool l2d_motion_queue_update(L2dModel *m, float dt) {
    if (!m || !m->model || m->motion_entry_count == 0) return false;
    m->motion_clock += dt;
    float *pvals = csmGetParameterValues(m->model);
    const float *pmins = csmGetParameterMinimumValues(m->model);
    const float *pmaxs = csmGetParameterMaximumValues(m->model);
    int pcount = csmGetParameterCount(m->model);
    float *part_op = csmGetPartOpacities(m->model);
    int part_count = csmGetPartCount(m->model);
    bool updated = false;

    size_t write = 0;
    for (size_t i = 0; i < m->motion_entry_count; ++i) {
        L2dMotionEntry *e = &m->motion_entries[i];
        const L2dMotion *mot = &m->motions[e->motion_index];
        float local_t = m->motion_clock - e->start_time;
        if (local_t < 0.0f) local_t = 0.0f;
        if (mot->loop && mot->duration > 0.0f)
            local_t = fmodf(local_t, mot->duration);
        else if (local_t > mot->duration)
            local_t = mot->duration;
        e->state_time = m->motion_clock;

        float w_in = mot->fade_in > 0.0f
            ? ease_sine((m->motion_clock - e->fade_in_start) / mot->fade_in) : 1.0f;
        float w_out = 1.0f;
        if (e->end_time >= 0.0f) {
            float fo = e->fading_out ? e->fade_out_seconds : mot->fade_out;
            if (fo > 0.0f) w_out = ease_sine((e->end_time - m->motion_clock) / fo);
            else if (m->motion_clock >= e->end_time) w_out = 0.0f;
        }
        float fw = clampf(w_in * w_out, 0.0f, 1.0f);

        for (size_t c = 0; c < mot->curve_count; ++c) {
            const L2dCurve *cv = &mot->curves[c];
            float v = eval_curve(cv, local_t);
            if (cv->target == L2D_TARGET_PARAMETER &&
                cv->model_index >= 0 && cv->model_index < pcount) {
                int idx = cv->model_index;
                pvals[idx] = clampf(pvals[idx] + (v - pvals[idx]) * fw,
                    pmins[idx], pmaxs[idx]);
                updated = true;
            } else if (cv->target == L2D_TARGET_PART_OPACITY &&
                cv->model_index >= 0 && cv->model_index < part_count) {
                part_op[cv->model_index] = clampf(v, 0.0f, 1.0f);
                updated = true;
            } else if (cv->target == L2D_TARGET_MODEL &&
                strcmp(cv->id, "Opacity") == 0) {
                m->model_opacity = clampf(v, 0.0f, 1.0f);
                updated = true;
            }
        }
        if (e->end_time >= 0.0f && m->motion_clock >= e->end_time)
            e->finished = true;
        if (!e->finished) m->motion_entries[write++] = *e;
    }
    m->motion_entry_count = write;
    return updated;
}
