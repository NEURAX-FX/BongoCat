#include "live2d_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <yyjson.h>

static float ease_sine(float t) {
    if (t <= 0.0f) return 0.0f;
    if (t >= 1.0f) return 1.0f;
    return 0.5f - 0.5f * cosf(t * 3.14159265f);
}

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

bool l2d_expr_load(L2dExpression *out, const char *name,
    const unsigned char *bytes, size_t size, const csmModel *model) {
    memset(out, 0, sizeof(*out));
    yyjson_doc *doc = yyjson_read((const char *)bytes, size, 0);
    yyjson_val *root = doc ? yyjson_doc_get_root(doc) : NULL;
    if (!yyjson_is_obj(root)) {
        if (doc) yyjson_doc_free(doc);
        return false;
    }
    out->name = l2d_strdup(name);
    yyjson_val *fi = yyjson_obj_get(root, "FadeInTime");
    yyjson_val *fo = yyjson_obj_get(root, "FadeOutTime");
    out->fade_in = yyjson_is_num(fi) ? (float)yyjson_get_num(fi) : 1.0f;
    out->fade_out = yyjson_is_num(fo) ? (float)yyjson_get_num(fo) : 1.0f;
    if (out->fade_in < 0.0f) out->fade_in = 1.0f;
    if (out->fade_out < 0.0f) out->fade_out = 1.0f;

    yyjson_val *params = yyjson_obj_get(root, "Parameters");
    if (yyjson_is_arr(params) && yyjson_arr_size(params) > 0) {
        size_t cnt = yyjson_arr_size(params);
        out->params = (L2dExprParam *)calloc(cnt, sizeof(L2dExprParam));
        size_t i, n; yyjson_val *it;
        yyjson_arr_foreach(params, i, n, it) {
            if (!yyjson_is_obj(it)) continue;
            const char *id = yyjson_get_str(yyjson_obj_get(it, "Id"));
            yyjson_val *val = yyjson_obj_get(it, "Value");
            if (!id || !yyjson_is_num(val)) continue;
            const char *blend = yyjson_get_str(yyjson_obj_get(it, "Blend"));
            L2dExprParam *p = &out->params[out->param_count++];
            p->id = l2d_strdup(id);
            p->param_index = l2d_find_param(model, id);
            p->value = (float)yyjson_get_num(val);
            if (blend && strcmp(blend, "Multiply") == 0) p->blend = L2D_EXPR_MULTIPLY;
            else if (blend && strcmp(blend, "Overwrite") == 0) p->blend = L2D_EXPR_OVERWRITE;
            else p->blend = L2D_EXPR_ADD;
        }
    }
    yyjson_doc_free(doc);
    return true;
}

void l2d_expr_free(L2dExpression *e) {
    if (!e) return;
    free(e->name);
    for (size_t i = 0; i < e->param_count; ++i) free(e->params[i].id);
    free(e->params);
    memset(e, 0, sizeof(*e));
}

void l2d_expr_update(L2dModel *m, float dt) {
    if (!m || !m->model || m->expr_entry_count == 0) return;
    int pcount = csmGetParameterCount(m->model);
    float *vals = csmGetParameterValues(m->model);
    const float *mins = csmGetParameterMinimumValues(m->model);
    const float *maxs = csmGetParameterMaximumValues(m->model);
    float *add_acc = (float *)calloc((size_t)pcount, sizeof(float));
    float *mul_acc = (float *)malloc((size_t)pcount * sizeof(float));
    float *ovr_acc = (float *)malloc((size_t)pcount * sizeof(float));
    if (!add_acc || !mul_acc || !ovr_acc) {
        free(add_acc); free(mul_acc); free(ovr_acc);
        return;
    }
    for (int i = 0; i < pcount; ++i) {
        mul_acc[i] = 1.0f;
        ovr_acc[i] = vals[i];
    }

    size_t write = 0;
    for (size_t e = 0; e < m->expr_entry_count; ++e) {
        L2dExprEntry *ent = &m->expr_entries[e];
        const L2dExpression *expr = &m->expressions[ent->expr_index];
        ent->elapsed += dt;
        float w_in = expr->fade_in > 0.0f
            ? ease_sine(ent->elapsed / expr->fade_in) : 1.0f;
        float w = w_in;
        bool done = false;
        if (ent->fading_out) {
            ent->fade_out_elapsed += dt;
            float w_out = ent->fade_out_duration > 0.0f
                ? (1.0f - ease_sine(ent->fade_out_elapsed / ent->fade_out_duration))
                : 0.0f;
            w *= w_out;
            if (ent->fade_out_elapsed >= ent->fade_out_duration) done = true;
        }
        for (size_t i = 0; i < expr->param_count; ++i) {
            const L2dExprParam *p = &expr->params[i];
            if (p->param_index < 0 || p->param_index >= pcount) continue;
            int idx = p->param_index;
            if (p->blend == L2D_EXPR_ADD) {
                add_acc[idx] += p->value * w;
            } else if (p->blend == L2D_EXPR_MULTIPLY) {
                mul_acc[idx] *= (1.0f + (p->value - 1.0f) * w);
            } else {
                ovr_acc[idx] = ovr_acc[idx] * (1.0f - w) + p->value * w;
            }
        }
        if (!done) m->expr_entries[write++] = *ent;
    }
    m->expr_entry_count = write;

    for (int i = 0; i < pcount; ++i) {
        float v = (ovr_acc[i] + add_acc[i]) * mul_acc[i];
        vals[i] = clampf(v, mins[i], maxs[i]);
    }
    free(add_acc); free(mul_acc); free(ovr_acc);
}

bool l2d_model_set_expression(L2dModel *m, int index) {
    if (!m) return false;
    if (index == -1) {
        m->expression_index = -1;
        m->expression_frame_pending = false;
        m->expression_clearing = m->expr_entry_count > 0;
        if (!m->expression_clearing) return true;
        for (size_t i = 0; i < m->expr_entry_count; ++i) {
            L2dExprEntry *ent = &m->expr_entries[i];
            if (!ent->fading_out) {
                ent->fading_out = true;
                ent->fade_out_elapsed = 0.0f;
                ent->fade_out_duration = m->expressions[ent->expr_index].fade_out;
            }
        }
        return true;
    }
    if (index < 0 || (size_t)index >= m->expression_count) return false;
    for (size_t i = 0; i < m->expr_entry_count; ++i) {
        L2dExprEntry *ent = &m->expr_entries[i];
        if (!ent->fading_out) {
            ent->fading_out = true;
            ent->fade_out_elapsed = 0.0f;
            ent->fade_out_duration = m->expressions[ent->expr_index].fade_out;
        }
    }
    if (m->expr_entry_count == 8) {
        memmove(&m->expr_entries[0], &m->expr_entries[1],
            7 * sizeof(L2dExprEntry));
        m->expr_entry_count = 7;
    }
    L2dExprEntry *slot = &m->expr_entries[m->expr_entry_count++];
    memset(slot, 0, sizeof(*slot));
    slot->expr_index = index;
    m->expression_clearing = false;
    m->expression_index = index;
    m->expression_frame_pending = true;
    return true;
}

void l2d_model_settle_expression_for_cover(L2dModel *m) {
    if (!m || !m->expression_frame_pending || !m->model ||
        m->expression_index < 0 ||
        (size_t)m->expression_index >= m->expression_count) return;
    float fade_s = m->expressions[m->expression_index].fade_in;
    if (!isfinite(fade_s) || fade_s < 0.0f) fade_s = 0.0f;
    l2d_model_load_parameters(m);
    l2d_expr_update(m, 0.0f);
    if (fade_s > 0.0f) l2d_expr_update(m, fade_s);
    m->expression_frame_pending = false;
}

void l2d_model_expire_expression_fade(L2dModel *m) {
    if (!m || !m->expression_clearing) return;
    if (m->expr_entry_count == 0) m->expression_clearing = false;
}
