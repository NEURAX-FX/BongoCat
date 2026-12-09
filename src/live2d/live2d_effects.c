#include "live2d_internal.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

/* ---- Viewer Look (spring-damper pointer tracking) ---- */

void l2d_look_init(L2dLook *look, const csmModel *model) {
    static const char *names[6] = {
        "ParamAngleX", "ParamAngleY", "ParamAngleZ",
        "ParamEyeBallX", "ParamEyeBallY", "ParamBodyAngleX"
    };
    static const int axes[6] = {0, 1, 2, 0, 1, 0};
    memset(look, 0, sizeof(*look));
    for (int i = 0; i < 6; ++i) {
        int idx = l2d_find_param(model, names[i]);
        if (idx >= 0) {
            look->param_idx[look->param_count] = idx;
            look->param_axis[look->param_count] = axes[i];
            look->param_count++;
        }
    }
}

void l2d_look_set_target(L2dLook *look, float x, float y, bool angle_z) {
    if (!look) return;
    look->target_x = clampf(x, -1.0f, 1.0f);
    look->target_y = clampf(y, -1.0f, 1.0f);
    look->angle_z_enabled = angle_z;
}

void l2d_look_update(L2dLook *look, csmModel *model, float dt) {
    if (!look || !model) return;
    const float frame_rate = 30.0f;
    const float max_speed = 7.2727275f / frame_rate;
    const float accel_time = 0.15f;
    const float eps = 0.001f;
    const float gain = 1.2f;

    if (!look->initialized) {
        look->initialized = true;
    } else {
        float dw = dt * frame_rate;
        float max_accel = dw * max_speed / (accel_time * frame_rate);
        float dx = look->target_x - look->face_x;
        float dy = look->target_y - look->face_y;
        if (fabsf(dx) > eps || fabsf(dy) > eps) {
            float dist = sqrtf(dx * dx + dy * dy);
            float vx_des = max_speed * dx / dist;
            float vy_des = max_speed * dy / dist;
            float ax = vx_des - look->vel_x;
            float ay = vy_des - look->vel_y;
            float a = sqrtf(ax * ax + ay * ay);
            if (a > max_accel && a > 0.0f) {
                ax *= max_accel / a;
                ay *= max_accel / a;
            }
            look->vel_x += ax;
            look->vel_y += ay;
            float stop_v = 0.5f * (sqrtf(max_accel * max_accel +
                8.0f * max_accel * dist) - max_accel);
            float spd = sqrtf(look->vel_x * look->vel_x +
                look->vel_y * look->vel_y);
            if (spd > stop_v && spd > 0.0f) {
                look->vel_x *= stop_v / spd;
                look->vel_y *= stop_v / spd;
            }
            look->face_x += look->vel_x;
            look->face_y += look->vel_y;
        }
    }

    float ix = fabsf(look->face_x) < eps ? 0.0f : look->face_x;
    float iy = fabsf(look->face_y) < eps ? 0.0f : look->face_y;
    float *vals = csmGetParameterValues(model);
    const float *mins = csmGetParameterMinimumValues(model);
    const float *maxs = csmGetParameterMaximumValues(model);
    for (int i = 0; i < look->param_count; ++i) {
        int idx = look->param_idx[i];
        int axis = look->param_axis[i];
        if (axis == 2 && !look->angle_z_enabled) continue;
        float input = (axis == 0) ? ix : iy;
        float g = gain;
        float bound = vals[idx] >= 0.0f ? maxs[idx] : mins[idx];
        if (axis == 2) {
            input = -ix * iy;
            g = 1.0f;
            bound = input >= 0.0f ? maxs[idx] : mins[idx];
        }
        vals[idx] = clampf(vals[idx] + input * fabsf(bound) * g, mins[idx], maxs[idx]);
    }
}

/* ---- Breath ---- */

void l2d_breath_init(L2dBreath *b, const csmModel *model) {
    static const char *names[5] = {
        "ParamAngleX", "ParamAngleY", "ParamAngleZ",
        "ParamBodyAngleX", "ParamBreath"
    };
    static const float offsets[5] = {0.0f, 0.0f, 0.0f, 0.0f, 0.5f};
    static const float peaks[5]   = {15.0f, 8.0f, 10.0f, 4.0f, 0.5f};
    static const float cycles[5]  = {6.5345f, 3.5345f, 5.5345f, 15.5345f, 3.2345f};
    memset(b, 0, sizeof(*b));
    for (int i = 0; i < 5; ++i) {
        int idx = l2d_find_param(model, names[i]);
        if (idx >= 0) {
            b->param_idx[b->count] = idx;
            b->offset[b->count] = offsets[i];
            b->peak[b->count] = peaks[i];
            b->cycle[b->count] = cycles[i];
            b->weight[b->count] = 0.5f;
            b->count++;
        }
    }
}

void l2d_breath_update(L2dBreath *b, csmModel *model, float dt) {
    if (!b || !model || b->count <= 0) return;
    b->elapsed += dt;
    float t = b->elapsed * 3.14159265f * 2.0f;
    float *vals = csmGetParameterValues(model);
    const float *mins = csmGetParameterMinimumValues(model);
    const float *maxs = csmGetParameterMaximumValues(model);
    for (int i = 0; i < b->count; ++i) {
        int idx = b->param_idx[i];
        float v = b->offset[i] + b->peak[i] * sinf(t / b->cycle[i]);
        vals[idx] = clampf(vals[idx] + v * b->weight[i], mins[idx], maxs[idx]);
    }
}

/* ---- EyeBlink ---- */

static float blink_rand01(L2dEyeBlink *eb) {
    eb->rng = eb->rng * 1664525u + 1013904223u;
    return (float)(eb->rng >> 8) / (float)(1u << 24);
}

void l2d_eye_blink_init(L2dEyeBlink *eb, const csmModel *model,
    char **ids, size_t count) {
    memset(eb, 0, sizeof(*eb));
    eb->closing_s = 0.1f;
    eb->closed_s = 0.05f;
    eb->opening_s = 0.15f;
    eb->interval_s = 4.0f;
    eb->rng = 0x5A17C3E1u;
    if (!model || !ids || count == 0) return;
    eb->param_idx = (int *)malloc(count * sizeof(int));
    if (!eb->param_idx) return;
    for (size_t i = 0; i < count; ++i) {
        int idx = l2d_find_param(model, ids[i]);
        if (idx >= 0) eb->param_idx[eb->count++] = idx;
    }
}

void l2d_eye_blink_free(L2dEyeBlink *eb) {
    if (!eb) return;
    free(eb->param_idx);
    memset(eb, 0, sizeof(*eb));
}

void l2d_eye_blink_update(L2dEyeBlink *eb, csmModel *model, float dt,
    bool motion_updated) {
    if (!eb || !model || eb->count == 0 || motion_updated) return;
    eb->elapsed += dt;
    float value = 1.0f;
    switch (eb->state) {
    case 1: { /* closing */
        float t = (eb->elapsed - eb->state_start) / eb->closing_s;
        if (t >= 1.0f) {
            t = 1.0f;
            eb->state = 2;
            eb->state_start = eb->elapsed;
        }
        value = 1.0f - t;
        break;
    }
    case 2: /* closed */
        if ((eb->elapsed - eb->state_start) / eb->closed_s >= 1.0f) {
            eb->state = 3;
            eb->state_start = eb->elapsed;
        }
        value = 0.0f;
        break;
    case 3: { /* opening */
        float t = (eb->elapsed - eb->state_start) / eb->opening_s;
        if (t >= 1.0f) {
            t = 1.0f;
            eb->state = 4;
            eb->next_blink = eb->elapsed +
                (2.0f * eb->interval_s - 1.0f) * blink_rand01(eb);
        }
        value = t;
        break;
    }
    case 4: /* interval */
        if (eb->next_blink < eb->elapsed) {
            eb->state = 1;
            eb->state_start = eb->elapsed;
        }
        value = 1.0f;
        break;
    default: /* start */
        eb->state = 4;
        eb->next_blink = eb->elapsed +
            (2.0f * eb->interval_s - 1.0f) * blink_rand01(eb);
        value = 1.0f;
        break;
    }
    float *vals = csmGetParameterValues(model);
    const float *mins = csmGetParameterMinimumValues(model);
    const float *maxs = csmGetParameterMaximumValues(model);
    for (size_t i = 0; i < eb->count; ++i) {
        int idx = eb->param_idx[i];
        vals[idx] = clampf(value, mins[idx], maxs[idx]);
    }
}
