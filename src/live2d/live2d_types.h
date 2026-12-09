#ifndef BONGO_CAT_LIVE2D_TYPES_H
#define BONGO_CAT_LIVE2D_TYPES_H

#include "bongo_cat/gl_api.h"
#include "bongo_cat/image.h"
#include "bongo_cat/model.h"

#include <PurismCore.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct L2dMat4 { float m[16]; } L2dMat4;
typedef struct L2dBounds { float min_x, min_y, max_x, max_y; bool valid; } L2dBounds;
typedef struct L2dExprRef { char *name, *file; } L2dExprRef;

typedef struct L2dMotionRef {
    char *group, *key, *file;
    int index;
    float fade_in, fade_out;
} L2dMotionRef;

typedef struct L2dLayout {
    bool has_width, has_height, has_x, has_y, has_center_x, has_center_y;
    bool has_top, has_bottom, has_left, has_right;
    float width, height, x, y, center_x, center_y, top, bottom, left, right;
} L2dLayout;

typedef struct L2dSetting {
    char *moc_file, *physics_file, *pose_file;
    char **textures;
    size_t texture_count;
    L2dExprRef *expressions;
    size_t expression_count;
    L2dMotionRef *motions;
    size_t motion_count;
    char **eye_blink_ids, **lip_sync_ids;
    size_t eye_blink_count, lip_sync_count;
    L2dLayout layout;
} L2dSetting;

typedef enum L2dCurveTarget {
    L2D_TARGET_MODEL = 0,
    L2D_TARGET_PARAMETER = 1,
    L2D_TARGET_PART_OPACITY = 2
} L2dCurveTarget;

typedef struct L2dCurve {
    L2dCurveTarget target;
    char *id;
    int model_index;
    float fade_in, fade_out;
    float *segments;
    size_t segment_count;
} L2dCurve;

typedef struct L2dMotion {
    char *key, *group;
    int index;
    float duration, fade_in, fade_out;
    bool loop;
    L2dCurve *curves;
    size_t curve_count;
} L2dMotion;

typedef struct L2dMotionEntry {
    int motion_index, priority;
    uint64_t handle;
    float start_time, fade_in_start, end_time, state_time, fade_out_seconds;
    bool fading_out, finished;
} L2dMotionEntry;

typedef struct L2dMotionStateCurve {
    char target[16];
    char id[BONGO_CAT_ID_CAP];
    float start, end, normal;
    int parameter, part;
    bool model_opacity;
} L2dMotionStateCurve;

typedef struct L2dMotionState {
    char group[BONGO_CAT_ID_CAP];
    int index;
    bool self_contained;
    L2dMotionStateCurve *curves;
    size_t curve_count;
    char *signature;
} L2dMotionState;

typedef struct L2dMotionRun {
    uint64_t handle;
    int motion_idx;
    bool selected, committed, one_shot;
} L2dMotionRun;

typedef enum L2dExprBlend {
    L2D_EXPR_ADD = 0,
    L2D_EXPR_MULTIPLY = 1,
    L2D_EXPR_OVERWRITE = 2
} L2dExprBlend;

typedef struct L2dExprParam {
    char *id;
    int param_index;
    L2dExprBlend blend;
    float value;
} L2dExprParam;

typedef struct L2dExpression {
    char *name;
    float fade_in, fade_out;
    L2dExprParam *params;
    size_t param_count;
} L2dExpression;

typedef struct L2dExprEntry {
    int expr_index;
    float elapsed, fade_out_elapsed, fade_out_duration;
    bool fading_out;
} L2dExprEntry;

typedef struct L2dPhysParticle {
    float ix, iy, px, py, lx, ly, vx, vy, fx, fy;
    float mobility, delay, acceleration, radius;
} L2dPhysParticle;

typedef struct L2dPhysInput {
    int param_index, type;
    float weight;
    bool reflect;
} L2dPhysInput;

typedef struct L2dPhysOutput {
    int param_index, vertex_index, type;
    float scale, weight;
    bool reflect;
} L2dPhysOutput;

typedef struct L2dPhysSubRig {
    L2dPhysInput *inputs;
    size_t input_count;
    L2dPhysOutput *outputs;
    size_t output_count;
    L2dPhysParticle *particles;
    size_t particle_count;
    float norm_pos_min, norm_pos_max, norm_pos_def;
    float norm_ang_min, norm_ang_max, norm_ang_def;
} L2dPhysSubRig;

typedef struct L2dPhysics {
    L2dPhysSubRig *rigs;
    size_t rig_count;
    float gravity_x, gravity_y, wind_x, wind_y;
} L2dPhysics;

typedef struct L2dPosePart {
    int part_index;
    int *link_indices;
    size_t link_count;
} L2dPosePart;

typedef struct L2dPoseGroup {
    L2dPosePart *parts;
    size_t part_count;
} L2dPoseGroup;

typedef struct L2dPose {
    L2dPoseGroup *groups;
    size_t group_count;
    float fade_in;
} L2dPose;

typedef struct L2dLook {
    int param_idx[6], param_axis[6], param_count;
    float target_x, target_y, face_x, face_y, vel_x, vel_y;
    bool angle_z_enabled, initialized;
} L2dLook;

typedef struct L2dBreath {
    int param_idx[5], count;
    float offset[5], peak[5], cycle[5], weight[5], elapsed;
} L2dBreath;

typedef struct L2dEyeBlink {
    int *param_idx;
    size_t count;
    int state;
    float elapsed, state_start, next_blink;
    float closing_s, closed_s, opening_s, interval_s;
    uint32_t rng;
} L2dEyeBlink;

typedef struct L2dMaskGroup {
    int *masks, mask_count, tex_idx, channel;
} L2dMaskGroup;

typedef struct L2dRenderer {
    BongoCatGL gl;
    PFNGLUNIFORM1FPROC u1f;
    PFNGLUNIFORM2FPROC u2f;
    PFNGLUNIFORM4FPROC u4f;
    PFNGLUNIFORM4FVPROC u4fv;
    GLuint prog_draw, prog_masked, prog_mask_write;
    GLuint vao, vbo, ebo;
    size_t vbo_cap, ebo_cap;
    GLuint *mask_fbos, *mask_texs;
    int mask_buf_count, mask_size;
    L2dMaskGroup *mask_groups;
    int mask_group_count, drawable_cap;
    int *drawable_mask_group, *sorted_drawables;
    float *vertex_scratch;
    size_t vertex_scratch_cap;
    bool initialized;
} L2dRenderer;

typedef struct L2dModel {
    char directory[BONGO_CAT_PATH_CAP];
    bool direct_textures, automatic_idle, suppress_eye_blink, mirror;
    L2dSetting setting;
    void *moc_buf, *model_buf;
    csmMoc *moc;
    csmModel *model;
    float canvas_w_px, canvas_h_px, pixels_per_unit, origin_x, origin_y;
    L2dMat4 model_matrix;
    GLuint *textures;
    BongoCatImageAlphaMask *texture_alpha;
    size_t texture_count;
    L2dMotion *motions;
    L2dMotionState *motion_states;
    int *toggle_owner, *toggle_partner, *idle_indices;
    bool *motion_selected;
    size_t motion_count, idle_count;
    L2dMotionEntry motion_entries[16];
    size_t motion_entry_count;
    float motion_clock;
    uint64_t next_handle;
    L2dMotionRun motion_runs[32];
    size_t motion_run_count;
    L2dExpression *expressions;
    size_t expression_count;
    L2dExprEntry expr_entries[8];
    size_t expr_entry_count;
    int expression_index;
    bool expression_clearing, expression_frame_pending;
    L2dPhysics physics;
    L2dPose pose;
    L2dLook look;
    L2dBreath breath;
    L2dEyeBlink eye_blink;
    L2dRenderer renderer;
    float *saved_params, *saved_parts, *baseline_params;
    float *override_values, *param_snapshot, *part_snapshot;
    uint8_t *override_flags;
    bool overrides_applied;
    float model_opacity, opacity_snapshot;
    bool preview_active, preview_selected, preview_completed;
    int preview_canonical;
    float *preview_params, *preview_parts, preview_opacity;
    BongoCatLive2DRenderOptions render_options;
    BongoCatLive2DFrame frame;
    BongoCatLive2DVisualState visual_state;
    bool visual_state_ready;
    int width, height, vp_x, vp_y, vp_w, vp_h;
} L2dModel;

typedef struct L2dRetiredModel { L2dModel *model; unsigned frames_remaining; } L2dRetiredModel;

struct BongoCatLive2D {
    L2dModel *model;
    L2dRetiredModel retired[8];
    unsigned retired_count;
    int width, height;
};

#endif
