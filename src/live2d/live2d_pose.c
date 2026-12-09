#include "live2d_internal.h"

#include <stdlib.h>
#include <string.h>
#include <yyjson.h>

static float clampf(float v, float lo, float hi) {
    return v < lo ? lo : (v > hi ? hi : v);
}

void l2d_pose_load(L2dPose *out, const unsigned char *bytes, size_t size,
    const csmModel *model) {
    memset(out, 0, sizeof(*out));
    out->fade_in = 0.5f;
    yyjson_doc *doc = yyjson_read((const char *)bytes, size, 0);
    yyjson_val *root = doc ? yyjson_doc_get_root(doc) : NULL;
    if (!yyjson_is_obj(root)) { if (doc) yyjson_doc_free(doc); return; }
    yyjson_val *fi = yyjson_obj_get(root, "FadeInTime");
    if (yyjson_is_num(fi) && yyjson_get_num(fi) >= 0.0)
        out->fade_in = (float)yyjson_get_num(fi);
    yyjson_val *groups = yyjson_obj_get(root, "Groups");
    if (yyjson_is_arr(groups) && yyjson_arr_size(groups) > 0) {
        out->group_count = yyjson_arr_size(groups);
        out->groups = (L2dPoseGroup *)calloc(out->group_count, sizeof(L2dPoseGroup));
        size_t i, n; yyjson_val *g;
        yyjson_arr_foreach(groups, i, n, g) {
            if (!yyjson_is_arr(g)) continue;
            L2dPoseGroup *pg = &out->groups[i];
            pg->part_count = yyjson_arr_size(g);
            pg->parts = (L2dPosePart *)calloc(pg->part_count, sizeof(L2dPosePart));
            size_t j, m; yyjson_val *p;
            yyjson_arr_foreach(g, j, m, p) {
                pg->parts[j].part_index = l2d_find_part(model,
                    yyjson_get_str(yyjson_obj_get(p, "Id")));
                yyjson_val *links = yyjson_obj_get(p, "Link");
                if (yyjson_is_arr(links) && yyjson_arr_size(links) > 0) {
                    pg->parts[j].link_count = yyjson_arr_size(links);
                    pg->parts[j].link_indices = (int *)malloc(
                        pg->parts[j].link_count * sizeof(int));
                    size_t k, l; yyjson_val *lv;
                    yyjson_arr_foreach(links, k, l, lv)
                        pg->parts[j].link_indices[k] = l2d_find_part(model, yyjson_get_str(lv));
                }
            }
        }
    }
    yyjson_doc_free(doc);
}

void l2d_pose_free(L2dPose *p) {
    if (!p) return;
    for (size_t i = 0; i < p->group_count; ++i) {
        for (size_t j = 0; j < p->groups[i].part_count; ++j)
            free(p->groups[i].parts[j].link_indices);
        free(p->groups[i].parts);
    }
    free(p->groups);
    memset(p, 0, sizeof(*p));
}

void l2d_pose_update(const L2dPose *p, csmModel *model, float dt) {
    if (!p || !model || p->group_count == 0) return;
    float *ops = csmGetPartOpacities(model);
    int pcount = csmGetPartCount(model);
    float fade = p->fade_in > 0.0f ? (dt / p->fade_in) : 1.0f;
    for (size_t g = 0; g < p->group_count; ++g) {
        const L2dPoseGroup *pg = &p->groups[g];
        int visible = -1;
        float vis_op = 1.0f;
        for (size_t i = 0; i < pg->part_count; ++i) {
            int pi = pg->parts[i].part_index;
            if (pi >= 0 && pi < pcount && ops[pi] > 0.0001f) {
                visible = (int)i;
                vis_op = clampf(ops[pi] + fade, 0.0f, 1.0f);
                break;
            }
        }
        if (visible < 0) continue;
        for (size_t i = 0; i < pg->part_count; ++i) {
            int pi = pg->parts[i].part_index;
            if (pi < 0 || pi >= pcount) continue;
            float op = ((int)i == visible) ? vis_op
                : clampf(ops[pi] * (1.0f - vis_op), 0.0f, 1.0f);
            ops[pi] = op;
            for (size_t k = 0; k < pg->parts[i].link_count; ++k) {
                int li = pg->parts[i].link_indices[k];
                if (li >= 0 && li < pcount) ops[li] = op;
            }
        }
    }
}
