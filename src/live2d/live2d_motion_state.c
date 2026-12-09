#include "live2d_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <yyjson.h>

static bool curve_endpoints(yyjson_val *segs, float *start, float *end) {
    if (!yyjson_is_arr(segs) || yyjson_arr_size(segs) < 2) return false;
    yyjson_val *first = yyjson_arr_get(segs, 1);
    yyjson_val *last = yyjson_arr_get(segs, yyjson_arr_size(segs) - 1);
    if (!yyjson_is_num(first) || !yyjson_is_num(last)) return false;
    *start = (float)yyjson_get_num(first);
    *end = (float)yyjson_get_num(last);
    return true;
}

static bool curve_returns_default(yyjson_val *segs, float normal) {
    float s = 0.0f, e = 0.0f;
    if (!curve_endpoints(segs, &s, &e) ||
        fabsf(s - normal) > 0.0001f || fabsf(e - normal) > 0.0001f) return false;
    bool dev = false;
    size_t cur = 2, cnt = yyjson_arr_size(segs);
    while (cur < cnt) {
        yyjson_val *kv = yyjson_arr_get(segs, cur);
        if (!yyjson_is_int(kv) && !yyjson_is_uint(kv)) return false;
        int kind = (int)yyjson_get_int(kv);
        size_t pts = kind == 1 ? 3 : ((kind == 0 || kind == 2 || kind == 3) ? 1 : 0);
        if (!pts || cur + pts * 2 >= cnt) return false;
        for (size_t p = 0; p < pts; ++p) {
            yyjson_val *val = yyjson_arr_get(segs, cur + 2 + p * 2);
            if (!yyjson_is_num(val)) return false;
            if (fabsf((float)yyjson_get_num(val) - normal) > 0.0001f) dev = true;
        }
        cur += 1 + pts * 2;
    }
    return dev;
}

static bool curve_has_target(const L2dMotionStateCurve *c) {
    return c->parameter >= 0 || c->part >= 0 || c->model_opacity;
}

static int cmp_state_curve(const void *pa, const void *pb) {
    const L2dMotionStateCurve *a = (const L2dMotionStateCurve *)pa;
    const L2dMotionStateCurve *b = (const L2dMotionStateCurve *)pb;
    int t = strcmp(a->target, b->target);
    return t != 0 ? t : strcmp(a->id, b->id);
}

static int cmp_str_ptr(const void *pa, const void *pb) {
    return strcmp(*(const char *const *)pa, *(const char *const *)pb);
}

void l2d_motion_state_load(L2dModel *m, size_t idx, const L2dMotionRef *ref,
    const unsigned char *bytes, size_t size) {
    L2dMotionState *st = &m->motion_states[idx];
    memset(st, 0, sizeof(*st));
    snprintf(st->group, sizeof(st->group), "%s", ref->group ? ref->group : "");
    st->index = ref->index;
    yyjson_doc *doc = yyjson_read((const char *)bytes, size, 0);
    yyjson_val *root = doc ? yyjson_doc_get_root(doc) : NULL;
    yyjson_val *curves = yyjson_is_obj(root) ? yyjson_obj_get(root, "Curves") : NULL;
    if (!yyjson_is_arr(curves)) {
        if (doc) yyjson_doc_free(doc);
        return;
    }
    size_t cap = yyjson_arr_size(curves);
    st->curves = (L2dMotionStateCurve *)calloc(cap, sizeof(L2dMotionStateCurve));
    char **tlist = (char **)calloc(cap, sizeof(char *));
    size_t tcnt = 0;
    const float *pdefs = csmGetParameterDefaultValues(m->model);
    const float *part_op = csmGetPartOpacities(m->model);
    int pcount = csmGetParameterCount(m->model);
    int part_count = csmGetPartCount(m->model);

    size_t i, n; yyjson_val *cv;
    yyjson_arr_foreach(curves, i, n, cv) {
        const char *tgt = yyjson_get_str(yyjson_obj_get(cv, "Target"));
        const char *id = yyjson_get_str(yyjson_obj_get(cv, "Id"));
        if (!tgt || !id) continue;
        size_t tlen = strlen(tgt) + strlen(id) + 2;
        char *tag = (char *)malloc(tlen);
        if (tag) { snprintf(tag, tlen, "%s:%s", tgt, id); tlist[tcnt++] = tag; }
        L2dMotionStateCurve val;
        memset(&val, 0, sizeof(val));
        snprintf(val.target, sizeof(val.target), "%s", tgt);
        snprintf(val.id, sizeof(val.id), "%s", id);
        val.parameter = -1; val.part = -1;
        yyjson_val *segs = yyjson_obj_get(cv, "Segments");
        if (strcmp(tgt, "Parameter") == 0) {
            int pi = l2d_find_param(m->model, id);
            if (pi >= 0 && pi < pcount) { val.parameter = pi; val.normal = pdefs[pi]; }
        } else if (strcmp(tgt, "PartOpacity") == 0) {
            int pi = l2d_find_part(m->model, id);
            if (pi >= 0 && pi < part_count) { val.part = pi; val.normal = part_op[pi]; }
        } else if (strcmp(tgt, "Model") == 0 && strcmp(id, "Opacity") == 0) {
            val.model_opacity = true; val.normal = m->model_opacity;
        }
        if (curve_has_target(&val) && curve_returns_default(segs, val.normal))
            st->self_contained = true;
        if (curve_endpoints(segs, &val.start, &val.end))
            st->curves[st->curve_count++] = val;
    }
    yyjson_doc_free(doc);
    if (st->curve_count > 1)
        qsort(st->curves, st->curve_count, sizeof(L2dMotionStateCurve), cmp_state_curve);
    if (tcnt > 0) {
        qsort(tlist, tcnt, sizeof(char *), cmp_str_ptr);
        size_t total = 1;
        for (size_t k = 0; k < tcnt; ++k)
            if (k == 0 || strcmp(tlist[k], tlist[k - 1]) != 0)
                total += strlen(tlist[k]) + 1;
        st->signature = (char *)malloc(total);
        if (st->signature) {
            char *dst = st->signature;
            for (size_t k = 0; k < tcnt; ++k) {
                if (k > 0 && strcmp(tlist[k], tlist[k - 1]) == 0) continue;
                size_t l = strlen(tlist[k]);
                memcpy(dst, tlist[k], l); dst += l; *dst++ = '\n';
            }
            *dst = '\0';
        }
    }
    for (size_t k = 0; k < tcnt; ++k) free(tlist[k]);
    free(tlist);
}

void l2d_motion_state_free(L2dMotionState *s) {
    if (!s) return;
    free(s->curves); free(s->signature);
    memset(s, 0, sizeof(*s));
}

bool l2d_motion_toggle_pair(const L2dMotionState *a, const L2dMotionState *b,
    bool *first_enabled) {
    if (!a || !b || !first_enabled || strcmp(a->group, b->group) != 0 ||
        a->curve_count != b->curve_count || a->curve_count == 0) return false;
    bool dir_known = false;
    for (size_t i = 0; i < a->curve_count; ++i) {
        const L2dMotionStateCurve *l = &a->curves[i], *r = &b->curves[i];
        if (strcmp(l->target, r->target) != 0 || strcmp(l->id, r->id) != 0) return false;
        bool same = fabsf(l->start - r->start) <= 0.0001f && fabsf(l->end - r->end) <= 0.0001f;
        bool rev = fabsf(l->start - r->end) <= 0.0001f && fabsf(l->end - r->start) <= 0.0001f;
        if (!same && !rev) return false;
        if (!rev || same) continue;
        if (!curve_has_target(l) || !curve_has_target(r)) return false;
        bool ln = fabsf(l->end - l->normal) <= 0.0001f;
        bool rn = fabsf(r->end - r->normal) <= 0.0001f;
        if (ln == rn) return false;
        bool en = !ln;
        if (dir_known && en != *first_enabled) return false;
        *first_enabled = en;
        dir_known = true;
    }
    return dir_known;
}

bool l2d_motion_enables_state(const L2dMotionState *s) {
    if (!s || s->self_contained) return false;
    for (size_t i = 0; i < s->curve_count; ++i)
        if (curve_has_target(&s->curves[i]) &&
            fabsf(s->curves[i].end - s->curves[i].normal) > 0.0001f) return true;
    return false;
}

bool l2d_motion_run_clears_selection(bool one_shot, bool committed,
    bool replacement_running) {
    return one_shot && committed && !replacement_running;
}

static size_t pair_candidates(const L2dModel *m, size_t idx, int *cand, bool *en) {
    const L2dMotionState *src = &m->motion_states[idx];
    if (!src->signature || !src->signature[0]) return 0;
    size_t count = 0;
    for (size_t j = 0; j < m->motion_count; ++j) {
        if (j == idx) continue;
        const L2dMotionState *dst = &m->motion_states[j];
        if (!dst->signature || strcmp(src->signature, dst->signature) != 0) continue;
        bool e = false;
        if (!l2d_motion_toggle_pair(src, dst, &e)) continue;
        if (++count == 1) {
            if (cand) *cand = (int)j;
            if (en) *en = e;
        }
    }
    return count;
}

void l2d_motion_states_pair(L2dModel *m) {
    for (size_t i = 0; i < m->motion_count; ++i) {
        m->toggle_owner[i] = (int)i;
        m->toggle_partner[i] = -1;
    }
    for (size_t i = 0; i < m->motion_count; ++i) {
        if (m->toggle_partner[m->toggle_owner[i]] >= 0) continue;
        int cand = -1; bool en = false;
        if (pair_candidates(m, i, &cand, &en) != 1 ||
            pair_candidates(m, (size_t)cand, NULL, NULL) != 1) continue;
        int owner = en ? (int)i : cand;
        int partner = en ? cand : (int)i;
        m->toggle_partner[owner] = partner;
        m->toggle_owner[owner] = owner;
        m->toggle_owner[partner] = owner;
    }
}
