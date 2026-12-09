#ifndef BONGO_CAT_LIVE2D_INTERNAL_H
#define BONGO_CAT_LIVE2D_INTERNAL_H

#include "live2d_types.h"

/* Utility & Setting */
void *l2d_aligned_alloc(size_t alignment, size_t size);
void l2d_aligned_free(void *ptr);
unsigned char *l2d_read_file(const char *path, size_t max_bytes, size_t *out_size);
char *l2d_strdup(const char *s);
int l2d_find_param(const csmModel *model, const char *id);
int l2d_find_part(const csmModel *model, const char *id);
void l2d_mat4_identity(L2dMat4 *m);
void l2d_mat4_scale(L2dMat4 *m, float sx, float sy);
void l2d_mat4_translate(L2dMat4 *m, float tx, float ty);
void l2d_mat4_multiply(L2dMat4 *dst, const L2dMat4 *a, const L2dMat4 *b);
float l2d_mat4_tx(const L2dMat4 *m, float x);
float l2d_mat4_ty(const L2dMat4 *m, float y);
void l2d_setup_model_matrix(L2dMat4 *mat, const L2dLayout *layout,
    float canvas_w_units, float canvas_h_units);
bool l2d_setting_parse(L2dSetting *out, const unsigned char *json, size_t size,
    const char *setting_file, BongoCatError *error);
void l2d_setting_free(L2dSetting *s);

/* Motion & Motion State */
bool l2d_motion_load(L2dMotion *out, const L2dMotionRef *ref,
    const unsigned char *bytes, size_t size, const csmModel *model);
void l2d_motion_free(L2dMotion *m);
uint64_t l2d_motion_queue_start(L2dModel *m, int motion_idx, int priority);
void l2d_motion_queue_stop_all(L2dModel *m);
bool l2d_motion_queue_finished(const L2dModel *m);
bool l2d_motion_queue_update(L2dModel *m, float dt);
bool l2d_motion_entry_active(const L2dModel *m, uint64_t handle);
void l2d_motion_state_load(L2dModel *m, size_t idx, const L2dMotionRef *ref,
    const unsigned char *bytes, size_t size);
void l2d_motion_state_free(L2dMotionState *s);
void l2d_motion_states_pair(L2dModel *m);
bool l2d_motion_toggle_pair(const L2dMotionState *a, const L2dMotionState *b,
    bool *first_enabled);
bool l2d_motion_enables_state(const L2dMotionState *s);
bool l2d_motion_run_clears_selection(bool one_shot, bool committed,
    bool replacement_running);
bool l2d_model_start_motion(L2dModel *m, const char *group, int index);
bool l2d_model_restore_motion_state(L2dModel *m, const char *group, int index);
bool l2d_model_preview_motion(L2dModel *m, const char *group, int index);
bool l2d_model_restore_motion_preview(L2dModel *m);
bool l2d_model_commit_motion_preview(L2dModel *m, const char *group, int index);
bool l2d_model_motion_selected(const L2dModel *m, const char *group, int index);
bool l2d_model_motion_persistent(const L2dModel *m, const char *group, int index);
bool l2d_model_motion_visible(const L2dModel *m, const char *group, int index);
bool l2d_model_motion_same_toggle(const L2dModel *m, const char *lg, int li,
    const char *rg, int ri);
void l2d_model_expire_motion_runs(L2dModel *m);
void l2d_model_clear_motion_runs(L2dModel *m);

/* Expressions */
bool l2d_expr_load(L2dExpression *out, const char *name,
    const unsigned char *bytes, size_t size, const csmModel *model);
void l2d_expr_free(L2dExpression *e);
void l2d_expr_update(L2dModel *m, float dt);
bool l2d_model_set_expression(L2dModel *m, int index);
void l2d_model_settle_expression_for_cover(L2dModel *m);
void l2d_model_expire_expression_fade(L2dModel *m);

/* Physics & Pose */
void l2d_physics_load(L2dPhysics *out, const unsigned char *bytes, size_t size,
    const csmModel *model);
void l2d_physics_free(L2dPhysics *p);
void l2d_physics_evaluate(L2dPhysics *p, csmModel *model, float dt, bool mver);
void l2d_pose_load(L2dPose *out, const unsigned char *bytes, size_t size,
    const csmModel *model);
void l2d_pose_free(L2dPose *p);
void l2d_pose_update(const L2dPose *p, csmModel *model, float dt);

/* Effects */
void l2d_look_init(L2dLook *look, const csmModel *model);
void l2d_look_set_target(L2dLook *look, float x, float y, bool angle_z);
void l2d_look_update(L2dLook *look, csmModel *model, float dt);
void l2d_breath_init(L2dBreath *b, const csmModel *model);
void l2d_breath_update(L2dBreath *b, csmModel *model, float dt);
void l2d_eye_blink_init(L2dEyeBlink *eb, const csmModel *model,
    char **ids, size_t count);
void l2d_eye_blink_free(L2dEyeBlink *eb);
void l2d_eye_blink_update(L2dEyeBlink *eb, csmModel *model, float dt,
    bool motion_updated);

/* Renderer */
bool l2d_renderer_init(L2dRenderer *r, const csmModel *model, BongoCatError *error);
void l2d_renderer_destroy(L2dRenderer *r);
void l2d_renderer_ensure_masks(L2dRenderer *r, int w, int h);
void l2d_renderer_draw(L2dModel *m, const L2dMat4 *mvp);

/* Bounds & Viewport */
bool l2d_model_canvas_size(const L2dModel *m, int *w, int *h);
L2dBounds l2d_model_capture_visible_bounds(const L2dModel *m);
void l2d_model_prepare_expression_frame(L2dModel *m);
void l2d_model_update_viewport(L2dModel *m);
void l2d_model_build_projection(L2dModel *m, L2dMat4 *proj, int w, int h);
void l2d_model_apply_viewport_projection(const L2dModel *m, L2dMat4 *proj);
void l2d_model_record_visible_state(L2dModel *m, const L2dMat4 *proj);

/* Model lifecycle */
void l2d_model_destroy(L2dModel *m);
bool l2d_model_load(L2dModel *m, const char *dir, const char *setting,
    bool direct_textures, BongoCatLive2DLoadProgress progress, void *userdata,
    BongoCatError *error);
bool l2d_model_load_textures(L2dModel *m, BongoCatError *error,
    BongoCatLive2DLoadProgress progress, void *userdata);
bool l2d_model_update(L2dModel *m, float dt);
void l2d_model_draw(L2dModel *m);
void l2d_model_save_parameters(L2dModel *m);
void l2d_model_load_parameters(L2dModel *m);
void l2d_model_apply_overrides(L2dModel *m);
void l2d_model_prepare_viewer_audit(L2dModel *m);
bool l2d_model_prepare_cover_capture(L2dModel *m);
bool l2d_model_set_parameter(L2dModel *m, const char *id, float value);
bool l2d_model_get_parameter(const L2dModel *m, const char *id,
    BongoCatParameterRange *range);

#endif
