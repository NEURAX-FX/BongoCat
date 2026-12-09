#include "live2d_internal.h"

#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>

static float minf(float a, float b) { return a < b ? a : b; }
static float maxf(float a, float b) { return a > b ? a : b; }

bool l2d_model_canvas_size(const L2dModel *m, int *w, int *h) {
    if (!m || !m->model || !w || !h) return false;
    float cw = m->canvas_w_px, ch = m->canvas_h_px;
    float mx = (float)INT_MAX;
    if (!isfinite(cw) || !isfinite(ch) || cw <= 0.0f || ch <= 0.0f ||
        cw > mx || ch > mx) return false;
    int rw = (int)lroundf(cw), rh = (int)lroundf(ch);
    if (rw <= 0 || rh <= 0) return false;
    *w = rw; *h = rh;
    return true;
}

static int sample_alpha(const BongoCatImageAlphaMask *mask, float u, float v) {
    if (!mask || !mask->width || !mask->height) return 255;
    int x = (int)(u * (float)mask->width);
    int y = (int)(v * (float)mask->height);
    if (x < 0) x = 0; else if (x >= mask->width) x = mask->width - 1;
    if (y < 0) y = 0; else if (y >= mask->height) y = mask->height - 1;
    return (int)mask->pixels[(size_t)y * (size_t)mask->width + (size_t)x];
}

typedef struct DrawBounds {
    L2dBounds b;
    float area;
} DrawBounds;

L2dBounds l2d_model_capture_visible_bounds(const L2dModel *m) {
    L2dBounds out = {0, 0, 0, 0, false};
    if (!m || !m->model) return out;
    int dc = csmGetDrawableCount(m->model);
    if (dc <= 0) return out;
    DrawBounds *list = (DrawBounds *)malloc((size_t)dc * sizeof(DrawBounds));
    if (!list) return out;
    size_t count = 0, largest = 0;

    const csmFlags *dflags = csmGetDrawableDynamicFlags(m->model);
    const float *ops = csmGetDrawableOpacities(m->model);
    const csmVector2 **pos = csmGetDrawableVertexPositions(m->model);
    const csmVector2 **uvs = csmGetDrawableVertexUvs(m->model);
    const int *vcounts = csmGetDrawableVertexCounts(m->model);
    const int *icounts = csmGetDrawableIndexCounts(m->model);
    const unsigned short **indices = csmGetDrawableIndices(m->model);
    const int *texs = csmGetDrawableTextureIndices(m->model);

    for (int i = 0; i < dc; ++i) {
        if (!(dflags[i] & csmIsVisible) || ops[i] <= 0.001f) continue;
        int vc = vcounts[i], ic = icounts[i];
        if (!pos[i] || vc <= 0 || !indices[i] || !uvs[i]) continue;
        int ti = texs[i];
        const BongoCatImageAlphaMask *mask = (ti >= 0 && (size_t)ti < m->texture_count)
            ? &m->texture_alpha[ti] : NULL;
        L2dBounds db = {FLT_MAX, FLT_MAX, -FLT_MAX, -FLT_MAX, true};
        float vis_area = 0.0f;
        for (int j = 0; j + 2 < ic; j += 3) {
            int a = indices[i][j], b = indices[i][j + 1], c = indices[i][j + 2];
            if (a >= vc || b >= vc || c >= vc) continue;
            float ax = pos[i][a].X, ay = pos[i][a].Y;
            float bx = pos[i][b].X, by = pos[i][b].Y;
            float cx = pos[i][c].X, cy = pos[i][c].Y;
            float u = (uvs[i][a].X + uvs[i][b].X + uvs[i][c].X) / 3.0f;
            float v = (uvs[i][a].Y + uvs[i][b].Y + uvs[i][c].Y) / 3.0f;
            int op = sample_alpha(mask, u, v);
            int o1 = sample_alpha(mask, (uvs[i][a].X + uvs[i][b].X) * 0.5f,
                (uvs[i][a].Y + uvs[i][b].Y) * 0.5f);
            int o2 = sample_alpha(mask, (uvs[i][b].X + uvs[i][c].X) * 0.5f,
                (uvs[i][b].Y + uvs[i][c].Y) * 0.5f);
            int o3 = sample_alpha(mask, (uvs[i][c].X + uvs[i][a].X) * 0.5f,
                (uvs[i][c].Y + uvs[i][a].Y) * 0.5f);
            if (o1 > op) op = o1;
            if (o2 > op) op = o2;
            if (o3 > op) op = o3;
            if (op <= 8) continue;
            float area = fabsf((bx - ax) * (cy - ay) - (by - ay) * (cx - ax));
            vis_area += area * (float)op / 255.0f;
            db.min_x = minf(db.min_x, minf(ax, minf(bx, cx)));
            db.min_y = minf(db.min_y, minf(ay, minf(by, cy)));
            db.max_x = maxf(db.max_x, maxf(ax, maxf(bx, cx)));
            db.max_y = maxf(db.max_y, maxf(ay, maxf(by, cy)));
        }
        if (vis_area <= FLT_EPSILON) continue;
        list[count].b = db;
        list[count].area = vis_area;
        if (vis_area > list[largest].area) largest = count;
        count++;
    }
    if (count == 0) { free(list); return out; }
    DrawBounds anchor = list[largest];
    float extent = maxf(anchor.b.max_x - anchor.b.min_x,
        anchor.b.max_y - anchor.b.min_y);
    float pad = extent * 0.35f;
    out = anchor.b;
    for (size_t i = 0; i < count; ++i) {
        float dx = maxf(anchor.b.min_x - list[i].b.max_x,
            maxf(list[i].b.min_x - anchor.b.max_x, 0.0f));
        float dy = maxf(anchor.b.min_y - list[i].b.max_y,
            maxf(list[i].b.min_y - anchor.b.max_y, 0.0f));
        if (list[i].area < anchor.area * 0.05f && (dx > pad || dy > pad)) continue;
        out.min_x = minf(out.min_x, list[i].b.min_x);
        out.min_y = minf(out.min_y, list[i].b.min_y);
        out.max_x = maxf(out.max_x, list[i].b.max_x);
        out.max_y = maxf(out.max_y, list[i].b.max_y);
    }
    free(list);
    return out;
}

void l2d_model_build_projection(L2dModel *m, L2dMat4 *proj, int w, int h) {
    l2d_mat4_identity(proj);
    if (!m || !m->model || w <= 0 || h <= 0) return;
    float cw = m->pixels_per_unit > 0.0f ? (m->canvas_w_px / m->pixels_per_unit) : 2.0f;
    if (m->render_options.mver_projection) {
        float aspect = (float)m->render_options.reference_width /
            (float)m->render_options.reference_height;
        l2d_mat4_scale(proj, (m->mirror ? -1.0f : 1.0f) * m->render_options.projection_scale,
            m->render_options.projection_scale * aspect);
        l2d_mat4_translate(proj, m->render_options.offset_x, m->render_options.offset_y);
    } else if (cw > 1.0f && w < h) {
        float s = 2.0f / cw;
        m->model_matrix.m[0] = s; m->model_matrix.m[5] = s;
        l2d_mat4_scale(proj, m->mirror ? -1.0f : 1.0f, (float)w / (float)h);
    } else {
        l2d_mat4_scale(proj, (m->mirror ? -1.0f : 1.0f) * (float)h / (float)w, 1.0f);
    }
    l2d_mat4_multiply(proj, proj, &m->model_matrix);
    if (m->render_options.mver_projection) {
        proj->m[0] *= 0.5f; proj->m[1] *= 0.5f;
        proj->m[4] *= 0.5f; proj->m[5] *= 0.5f;
    }
}

void l2d_model_update_viewport(L2dModel *m) {
    float horiz = 1.0f + m->frame.left + m->frame.right;
    float vert = 1.0f + m->frame.top + m->frame.bottom;
    if (!isfinite(horiz) || !isfinite(vert) || horiz <= 0.0f || vert <= 0.0f ||
        m->width <= 0 || m->height <= 0) {
        m->vp_x = m->vp_y = 0;
        m->vp_w = m->width > 1 ? m->width : 1;
        m->vp_h = m->height > 1 ? m->height : 1;
        return;
    }
    float cw = (float)m->width / horiz, ch = (float)m->height / vert;
    int left = (int)lroundf(m->frame.left * cw);
    int right = (int)lroundf(m->frame.right * cw);
    int bottom = (int)lroundf(m->frame.bottom * ch);
    int top = (int)lroundf(m->frame.top * ch);
    m->vp_x = left < 0 ? 0 : (left >= m->width ? m->width - 1 : left);
    m->vp_y = bottom < 0 ? 0 : (bottom >= m->height ? m->height - 1 : bottom);
    int vw = m->width - m->vp_x - (right > 0 ? right : 0);
    int vh = m->height - m->vp_y - (top > 0 ? top : 0);
    m->vp_w = vw > 1 ? vw : 1;
    m->vp_h = vh > 1 ? vh : 1;
}

void l2d_model_apply_viewport_projection(const L2dModel *m, L2dMat4 *proj) {
    if (m->width <= 0 || m->height <= 0 || m->vp_w <= 0 || m->vp_h <= 0) return;
    float sx = (float)m->vp_w / (float)m->width;
    float sy = (float)m->vp_h / (float)m->height;
    float tx = (2.0f * (float)m->vp_x + (float)m->vp_w) / (float)m->width - 1.0f;
    float ty = (2.0f * (float)m->vp_y + (float)m->vp_h) / (float)m->height - 1.0f;
    proj->m[0] *= sx; proj->m[4] *= sx; proj->m[12] = proj->m[12] * sx + tx;
    proj->m[1] *= sy; proj->m[5] *= sy; proj->m[13] = proj->m[13] * sy + ty;
}

static float frame_margin(float overflow, float pad) {
    return overflow > 0.03f ? (overflow + pad) * 0.5f : 0.0f;
}

void l2d_model_prepare_expression_frame(L2dModel *m) {
    m->frame = (BongoCatLive2DFrame){0};
    if (!m->model || m->render_options.mver_projection) {
        l2d_model_update_viewport(m);
        return;
    }
    int pc = csmGetParameterCount(m->model);
    float *vals = csmGetParameterValues(m->model);
    const float *mins = csmGetParameterMinimumValues(m->model);
    const float *maxs = csmGetParameterMaximumValues(m->model);
    float *base = (float *)malloc((size_t)(pc > 0 ? pc : 1) * sizeof(float));
    if (!base) { l2d_model_update_viewport(m); return; }
    for (int i = 0; i < pc; ++i) base[i] = vals[i];
    csmUpdateModel(m->model);
    L2dBounds env = l2d_model_capture_visible_bounds(m);
    for (size_t e = 0; e < m->expression_count; ++e) {
        for (int i = 0; i < pc; ++i) vals[i] = base[i];
        const L2dExpression *ex = &m->expressions[e];
        for (size_t k = 0; k < ex->param_count; ++k) {
            int pi = ex->params[k].param_index;
            if (pi < 0 || pi >= pc) continue;
            if (ex->params[k].blend == L2D_EXPR_ADD) vals[pi] += ex->params[k].value;
            else if (ex->params[k].blend == L2D_EXPR_MULTIPLY) vals[pi] *= ex->params[k].value;
            else vals[pi] = ex->params[k].value;
            if (vals[pi] < mins[pi]) vals[pi] = mins[pi];
            if (vals[pi] > maxs[pi]) vals[pi] = maxs[pi];
        }
        csmUpdateModel(m->model);
        L2dBounds b = l2d_model_capture_visible_bounds(m);
        if (b.valid) {
            if (!env.valid) env = b;
            else {
                env.min_x = minf(env.min_x, b.min_x); env.min_y = minf(env.min_y, b.min_y);
                env.max_x = maxf(env.max_x, b.max_x); env.max_y = maxf(env.max_y, b.max_y);
            }
        }
    }
    for (int i = 0; i < pc; ++i) vals[i] = base[i];
    free(base);
    csmUpdateModel(m->model);
    int rw = 0, rh = 0;
    if (!l2d_model_canvas_size(m, &rw, &rh) || !env.valid) {
        l2d_model_update_viewport(m); return;
    }
    L2dMat4 proj;
    l2d_model_build_projection(m, &proj, rw, rh);
    float x0 = l2d_mat4_tx(&proj, env.min_x), x1 = l2d_mat4_tx(&proj, env.max_x);
    float y0 = l2d_mat4_ty(&proj, env.min_y), y1 = l2d_mat4_ty(&proj, env.max_y);
    float mn_x = minf(x0, x1), mx_x = maxf(x0, x1), mn_y = minf(y0, y1), mx_y = maxf(y0, y1);
    if (isfinite(mn_x) && isfinite(mx_x) && isfinite(mn_y) && isfinite(mx_y)) {
        float span = maxf(mx_x - mn_x, mx_y - mn_y);
        float pad = maxf(0.04f, minf(0.16f, span * 0.05f));
        float horiz = maxf(frame_margin(-1.0f - mn_x, pad), frame_margin(mx_x - 1.0f, pad));
        m->frame.left = horiz; m->frame.right = horiz;
        m->frame.bottom = frame_margin(-1.0f - mn_y, pad);
        m->frame.top = frame_margin(mx_y - 1.0f, pad);
    }
    l2d_model_update_viewport(m);
}

void l2d_model_record_visible_state(L2dModel *m, const L2dMat4 *proj) {
    int dc = csmGetDrawableCount(m->model);
    const csmFlags *df = csmGetDrawableDynamicFlags(m->model);
    const float *ops = csmGetDrawableOpacities(m->model);
    m->visual_state.drawable_count = dc;
    for (int i = 0; i < dc; ++i) {
        if ((df[i] & csmIsVisible) && ops[i] > 0.001f) m->visual_state.drawable_visible++;
        if (df[i] & csmVertexPositionsDidChange) m->visual_state.drawable_vertex_changed++;
    }
    int oc = csmGetOffscreenCount(m->model);
    const float *oops = csmGetOffscreenOpacities(m->model);
    m->visual_state.offscreen_count = oc;
    for (int i = 0; i < oc; ++i) if (oops[i] > 0.001f) m->visual_state.offscreen_positive++;
    int pc = csmGetPartCount(m->model);
    const float *pops = csmGetPartOpacities(m->model);
    m->visual_state.part_count = pc;
    for (int i = 0; i < pc; ++i) if (pops[i] > 0.001f) m->visual_state.part_positive++;
    L2dBounds b = l2d_model_capture_visible_bounds(m);
    if (!b.valid) return;
    float x0 = l2d_mat4_tx(proj, b.min_x), x1 = l2d_mat4_tx(proj, b.max_x);
    float y0 = l2d_mat4_ty(proj, b.min_y), y1 = l2d_mat4_ty(proj, b.max_y);
    m->visual_state.visible_min_x = minf(x0, x1); m->visual_state.visible_max_x = maxf(x0, x1);
    m->visual_state.visible_min_y = minf(y0, y1); m->visual_state.visible_max_y = maxf(y0, y1);
    m->visual_state.visible = true;
}
