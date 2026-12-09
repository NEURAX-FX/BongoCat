#include "live2d_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <yyjson.h>

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

static int parse_axis_type(const char *s) {
    if (!s) return 0;
    if (strcmp(s, "Y") == 0) return 1;
    if (strcmp(s, "Angle") == 0) return 2;
    return 0;
}

void l2d_physics_load(L2dPhysics *out, const unsigned char *bytes, size_t size,
    const csmModel *model) {
    memset(out, 0, sizeof(*out));
    out->gravity_y = -1.0f;
    yyjson_doc *doc = yyjson_read((const char *)bytes, size, 0);
    yyjson_val *root = doc ? yyjson_doc_get_root(doc) : NULL;
    yyjson_val *meta = yyjson_is_obj(root) ? yyjson_obj_get(root, "Meta") : NULL;
    yyjson_val *eff = yyjson_is_obj(meta) ? yyjson_obj_get(meta, "EffectiveForces") : NULL;
    if (yyjson_is_obj(eff)) {
        yyjson_val *g = yyjson_obj_get(eff, "Gravity");
        yyjson_val *w = yyjson_obj_get(eff, "Wind");
        if (yyjson_is_obj(g)) {
            out->gravity_x = (float)yyjson_get_num(yyjson_obj_get(g, "X"));
            out->gravity_y = (float)yyjson_get_num(yyjson_obj_get(g, "Y"));
        }
        if (yyjson_is_obj(w)) {
            out->wind_x = (float)yyjson_get_num(yyjson_obj_get(w, "X"));
            out->wind_y = (float)yyjson_get_num(yyjson_obj_get(w, "Y"));
        }
    }
    yyjson_val *settings = yyjson_is_obj(root) ? yyjson_obj_get(root, "PhysicsSettings") : NULL;
    if (!yyjson_is_arr(settings) || yyjson_arr_size(settings) == 0) {
        if (doc) yyjson_doc_free(doc);
        return;
    }
    size_t rc = yyjson_arr_size(settings);
    out->rigs = (L2dPhysSubRig *)calloc(rc, sizeof(L2dPhysSubRig));
    out->rig_count = rc;
    size_t i, n; yyjson_val *s;
    yyjson_arr_foreach(settings, i, n, s) {
        L2dPhysSubRig *rig = &out->rigs[i];
        rig->norm_pos_min = -10.0f; rig->norm_pos_max = 10.0f;
        rig->norm_ang_min = -10.0f; rig->norm_ang_max = 10.0f;
        yyjson_val *norm = yyjson_obj_get(s, "Normalization");
        if (yyjson_is_obj(norm)) {
            yyjson_val *np = yyjson_obj_get(norm, "Position");
            yyjson_val *na = yyjson_obj_get(norm, "Angle");
            if (yyjson_is_obj(np)) {
                rig->norm_pos_min = (float)yyjson_get_num(yyjson_obj_get(np, "Minimum"));
                rig->norm_pos_max = (float)yyjson_get_num(yyjson_obj_get(np, "Maximum"));
                rig->norm_pos_def = (float)yyjson_get_num(yyjson_obj_get(np, "Default"));
            }
            if (yyjson_is_obj(na)) {
                rig->norm_ang_min = (float)yyjson_get_num(yyjson_obj_get(na, "Minimum"));
                rig->norm_ang_max = (float)yyjson_get_num(yyjson_obj_get(na, "Maximum"));
                rig->norm_ang_def = (float)yyjson_get_num(yyjson_obj_get(na, "Default"));
            }
        }
        yyjson_val *ins = yyjson_obj_get(s, "Input");
        if (yyjson_is_arr(ins) && yyjson_arr_size(ins) > 0) {
            rig->input_count = yyjson_arr_size(ins);
            rig->inputs = (L2dPhysInput *)calloc(rig->input_count, sizeof(L2dPhysInput));
            size_t j, m; yyjson_val *it;
            yyjson_arr_foreach(ins, j, m, it) {
                yyjson_val *src = yyjson_obj_get(it, "Source");
                const char *id = yyjson_is_obj(src) ? yyjson_get_str(yyjson_obj_get(src, "Id")) : NULL;
                rig->inputs[j].param_index = l2d_find_param(model, id);
                rig->inputs[j].type = parse_axis_type(yyjson_get_str(yyjson_obj_get(it, "Type")));
                rig->inputs[j].weight = (float)yyjson_get_num(yyjson_obj_get(it, "Weight"));
                rig->inputs[j].reflect = yyjson_get_bool(yyjson_obj_get(it, "Reflect"));
            }
        }
        yyjson_val *outs = yyjson_obj_get(s, "Output");
        if (yyjson_is_arr(outs) && yyjson_arr_size(outs) > 0) {
            rig->output_count = yyjson_arr_size(outs);
            rig->outputs = (L2dPhysOutput *)calloc(rig->output_count, sizeof(L2dPhysOutput));
            size_t j, m; yyjson_val *it;
            yyjson_arr_foreach(outs, j, m, it) {
                yyjson_val *dst = yyjson_obj_get(it, "Destination");
                const char *id = yyjson_is_obj(dst) ? yyjson_get_str(yyjson_obj_get(dst, "Id")) : NULL;
                rig->outputs[j].param_index = l2d_find_param(model, id);
                rig->outputs[j].vertex_index = (int)yyjson_get_int(yyjson_obj_get(it, "VertexIndex"));
                rig->outputs[j].type = parse_axis_type(yyjson_get_str(yyjson_obj_get(it, "Type")));
                rig->outputs[j].scale = (float)yyjson_get_num(yyjson_obj_get(it, "Scale"));
                rig->outputs[j].weight = (float)yyjson_get_num(yyjson_obj_get(it, "Weight"));
                rig->outputs[j].reflect = yyjson_get_bool(yyjson_obj_get(it, "Reflect"));
            }
        }
        yyjson_val *verts = yyjson_obj_get(s, "Vertices");
        if (yyjson_is_arr(verts) && yyjson_arr_size(verts) > 0) {
            rig->particle_count = yyjson_arr_size(verts);
            rig->particles = (L2dPhysParticle *)calloc(rig->particle_count, sizeof(L2dPhysParticle));
            size_t j, m; yyjson_val *it;
            yyjson_arr_foreach(verts, j, m, it) {
                L2dPhysParticle *pt = &rig->particles[j];
                yyjson_val *pos = yyjson_obj_get(it, "Position");
                if (yyjson_is_obj(pos)) {
                    pt->ix = pt->px = pt->lx = (float)yyjson_get_num(yyjson_obj_get(pos, "X"));
                    pt->iy = pt->py = pt->ly = (float)yyjson_get_num(yyjson_obj_get(pos, "Y"));
                }
                pt->mobility = (float)yyjson_get_num(yyjson_obj_get(it, "Mobility"));
                pt->delay = (float)yyjson_get_num(yyjson_obj_get(it, "Delay"));
                pt->acceleration = (float)yyjson_get_num(yyjson_obj_get(it, "Acceleration"));
                pt->radius = (float)yyjson_get_num(yyjson_obj_get(it, "Radius"));
            }
        }
    }
    yyjson_doc_free(doc);
}

void l2d_physics_free(L2dPhysics *p) {
    if (!p) return;
    for (size_t i = 0; i < p->rig_count; ++i) {
        free(p->rigs[i].inputs);
        free(p->rigs[i].outputs);
        free(p->rigs[i].particles);
    }
    free(p->rigs);
    memset(p, 0, sizeof(*p));
}

static float norm_param(float v, float pmin, float pmax, float pdef,
    float nmin, float nmax, float ndef, bool reflect) {
    float c = clampf(v, pmin, pmax);
    float offset = c - pdef;
    float res = ndef;
    if (offset > 0.0f && pmax > pdef)
        res = ndef + (nmax - ndef) * (offset / (pmax - pdef));
    else if (offset < 0.0f && pdef > pmin)
        res = ndef - (ndef - nmin) * (-offset / (pdef - pmin));
    return reflect ? -res : res;
}

void l2d_physics_evaluate(L2dPhysics *p, csmModel *model, float dt, bool mver) {
    if (!p || !model || p->rig_count == 0 || dt <= 0.0f) return;
    float *vals = csmGetParameterValues(model);
    const float *mins = csmGetParameterMinimumValues(model);
    const float *maxs = csmGetParameterMaximumValues(model);
    const float *defs = csmGetParameterDefaultValues(model);
    int pcount = csmGetParameterCount(model);
    const float air_res = 5.0f;

    for (size_t r = 0; r < p->rig_count; ++r) {
        L2dPhysSubRig *rig = &p->rigs[r];
        if (rig->particle_count == 0) continue;
        float tx = 0.0f, ty = 0.0f, tang = 0.0f;
        for (size_t i = 0; i < rig->input_count; ++i) {
            const L2dPhysInput *in = &rig->inputs[i];
            if (in->param_index < 0 || in->param_index >= pcount) continue;
            float w = in->weight * 0.01f;
            bool refl = mver ? rig->inputs[0].reflect : in->reflect;
            if (in->type == 2) {
                tang += norm_param(vals[in->param_index], mins[in->param_index],
                    maxs[in->param_index], defs[in->param_index],
                    rig->norm_ang_min, rig->norm_ang_max, rig->norm_ang_def, refl) * w;
            } else {
                float nv = norm_param(vals[in->param_index], mins[in->param_index],
                    maxs[in->param_index], defs[in->param_index],
                    rig->norm_pos_min, rig->norm_pos_max, rig->norm_pos_def, refl) * w;
                if (in->type == 0) tx += nv; else ty += nv;
            }
        }
        float rad = -tang * (3.14159265f / 180.0f);
        float c = cosf(rad), s = sinf(rad);
        float rx = tx * c - ty * s;
        float ry = (mver ? rx : tx) * s + ty * c;
        rig->particles[0].px = rx;
        rig->particles[0].py = ry;

        float thresh = 0.001f * rig->norm_pos_max;
        for (size_t i = 1; i < rig->particle_count; ++i) {
            L2dPhysParticle *cur = &rig->particles[i];
            const L2dPhysParticle *prev = &rig->particles[i - 1];
            cur->fx = p->gravity_x * cur->acceleration + p->wind_x;
            cur->fy = p->gravity_y * cur->acceleration + p->wind_y;
            cur->lx = cur->px; cur->ly = cur->py;
            float delay = cur->delay * dt * 30.0f;
            float dx = cur->px - prev->px, dy = cur->py - prev->py;
            float cr = atan2f(dy, dx) + tang * (3.14159265f / 180.0f);
            float dirx = cosf(cr), diry = sinf(cr);
            cur->px = prev->px + dirx * cur->radius;
            cur->py = prev->py + diry * cur->radius;
            cur->px += cur->vx * delay + cur->fx * delay * delay;
            cur->py += cur->vy * delay + cur->fy * delay * delay;
            float ndx = cur->px - prev->px, ndy = cur->py - prev->py;
            float dist = sqrtf(ndx * ndx + ndy * ndy);
            if (dist > 1e-6f) {
                cur->px = prev->px + (ndx / dist) * cur->radius;
                cur->py = prev->py + (ndy / dist) * cur->radius;
            }
            if (fabsf(cur->px) < thresh) cur->px = 0.0f;
            if (delay > 1e-6f) {
                cur->vx = (cur->px - cur->lx) / delay * cur->mobility;
                cur->vy = (cur->py - cur->ly) / delay * cur->mobility;
                float damp = powf(0.5f, dt * air_res);
                cur->vx *= damp; cur->vy *= damp;
            }
        }

        for (size_t i = 0; i < rig->output_count; ++i) {
            L2dPhysOutput *o = &rig->outputs[i];
            int vi = o->vertex_index;
            if (vi < 1 || (size_t)vi >= rig->particle_count) break;
            if (o->param_index < 0 || o->param_index >= pcount) continue;
            float dx = rig->particles[vi].px - rig->particles[vi - 1].px;
            float dy = rig->particles[vi].py - rig->particles[vi - 1].py;
            float ov = 0.0f;
            if (o->type == 0) ov = dx;
            else if (o->type == 1) ov = dy;
            else {
                float px = (vi >= 2) ? (rig->particles[vi - 1].px - rig->particles[vi - 2].px)
                                     : -p->gravity_x;
                float py = (vi >= 2) ? (rig->particles[vi - 1].py - rig->particles[vi - 2].py)
                                     : -p->gravity_y;
                ov = atan2f(px * dy - py * dx, px * dx + py * dy);
            }
            if (o->reflect) ov = -ov;
            ov *= o->scale;
            float w = clampf(o->weight * 0.01f, 0.0f, 1.0f);
            float cur_v = vals[o->param_index];
            vals[o->param_index] = clampf(cur_v * (1.0f - w) + ov * w,
                mins[o->param_index], maxs[o->param_index]);
        }
    }
}
