#include "live2d_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <yyjson.h>

static bool safe_path_val(yyjson_val *v) {
    const char *p = yyjson_is_str(v) ? yyjson_get_str(v) : NULL;
    if (!p || !p[0] || p[0] == '/' || p[0] == '\\' || strchr(p, ':')) return false;
    const char *cur = p;
    while (*cur) {
        while (*cur == '/' || *cur == '\\') ++cur;
        if (cur[0] == '.' && cur[1] == '.' &&
            (!cur[2] || cur[2] == '/' || cur[2] == '\\')) return false;
        const char *next = strpbrk(cur, "/\\");
        if (!next) break;
        cur = next;
    }
    return true;
}

static bool opt_path(yyjson_val *o, const char *k) {
    yyjson_val *v = yyjson_obj_get(o, k);
    return !v || safe_path_val(v);
}

static bool opt_num(yyjson_val *o, const char *k) {
    yyjson_val *v = yyjson_obj_get(o, k);
    return !v || yyjson_is_num(v);
}

static bool validate_model3(yyjson_val *root) {
    if (!yyjson_is_obj(root)) return false;
    yyjson_val *ver = yyjson_obj_get(root, "Version");
    if (!yyjson_is_int(ver) || yyjson_get_int(ver) != 3) return false;
    yyjson_val *refs = yyjson_obj_get(root, "FileReferences");
    if (!yyjson_is_obj(refs) || !safe_path_val(yyjson_obj_get(refs, "Moc"))) return false;
    yyjson_val *texs = yyjson_obj_get(refs, "Textures");
    if (!yyjson_is_arr(texs) || yyjson_arr_size(texs) == 0 || yyjson_arr_size(texs) > 256)
        return false;
    size_t i, n; yyjson_val *it;
    yyjson_arr_foreach(texs, i, n, it) if (!safe_path_val(it)) return false;
    if (!opt_path(refs, "Physics") || !opt_path(refs, "Pose") ||
        !opt_path(refs, "DisplayInfo") || !opt_path(refs, "UserData")) return false;
    yyjson_val *exps = yyjson_obj_get(refs, "Expressions");
    if (exps) {
        if (!yyjson_is_arr(exps) || yyjson_arr_size(exps) > 1024) return false;
        yyjson_arr_foreach(exps, i, n, it)
            if (!yyjson_is_obj(it) || !yyjson_is_str(yyjson_obj_get(it, "Name")) ||
                !safe_path_val(yyjson_obj_get(it, "File"))) return false;
    }
    yyjson_val *mots = yyjson_obj_get(refs, "Motions");
    if (mots) {
        if (!yyjson_is_obj(mots) || yyjson_obj_size(mots) > 1024) return false;
        yyjson_val *k, *g;
        yyjson_obj_foreach(mots, i, n, k, g) {
            if (!yyjson_is_str(k) || !yyjson_is_arr(g) || yyjson_arr_size(g) > 4096) return false;
            size_t j, m; yyjson_val *mi;
            yyjson_arr_foreach(g, j, m, mi)
                if (!yyjson_is_obj(mi) || !safe_path_val(yyjson_obj_get(mi, "File")) ||
                    !opt_path(mi, "Sound") || !opt_num(mi, "FadeInTime") ||
                    !opt_num(mi, "FadeOutTime")) return false;
        }
    }
    return true;
}

static void parse_layout(L2dLayout *l, yyjson_val *obj) {
    if (!yyjson_is_obj(obj)) return;
    size_t i, n; yyjson_val *k, *v;
    yyjson_obj_foreach(obj, i, n, k, v) {
        if (!yyjson_is_str(k) || !yyjson_is_num(v)) continue;
        const char *name = yyjson_get_str(k);
        float val = (float)yyjson_get_num(v);
        if (strcmp(name, "width") == 0) { l->has_width = true; l->width = val; }
        else if (strcmp(name, "height") == 0) { l->has_height = true; l->height = val; }
        else if (strcmp(name, "x") == 0) { l->has_x = true; l->x = val; }
        else if (strcmp(name, "y") == 0) { l->has_y = true; l->y = val; }
        else if (strcmp(name, "center_x") == 0) { l->has_center_x = true; l->center_x = val; }
        else if (strcmp(name, "center_y") == 0) { l->has_center_y = true; l->center_y = val; }
        else if (strcmp(name, "top") == 0) { l->has_top = true; l->top = val; }
        else if (strcmp(name, "bottom") == 0) { l->has_bottom = true; l->bottom = val; }
        else if (strcmp(name, "left") == 0) { l->has_left = true; l->left = val; }
        else if (strcmp(name, "right") == 0) { l->has_right = true; l->right = val; }
    }
}

bool l2d_setting_parse(L2dSetting *out, const unsigned char *json, size_t size,
    const char *setting_file, BongoCatError *error) {
    memset(out, 0, sizeof(*out));
    if (!json || size == 0 || size > 4 * 1024 * 1024) {
        bongo_cat_error_set(error, BONGO_CAT_ERROR_FORMAT,
            "Model setting is empty or too large: %s", setting_file ? setting_file : "");
        return false;
    }
    yyjson_read_err err = {0};
    yyjson_doc *doc = yyjson_read_opts((char *)json, size, 0, NULL, &err);
    yyjson_val *root = doc ? yyjson_doc_get_root(doc) : NULL;
    if (!validate_model3(root)) {
        if (doc) yyjson_doc_free(doc);
        bongo_cat_error_set(error, BONGO_CAT_ERROR_FORMAT,
            "Invalid model setting JSON: %s (%s)", setting_file ? setting_file : "",
            err.msg ? err.msg : "unsupported model3 schema");
        return false;
    }
    yyjson_val *refs = yyjson_obj_get(root, "FileReferences");
    out->moc_file = l2d_strdup(yyjson_get_str(yyjson_obj_get(refs, "Moc")));
    if (yyjson_is_str(yyjson_obj_get(refs, "Physics")))
        out->physics_file = l2d_strdup(yyjson_get_str(yyjson_obj_get(refs, "Physics")));
    if (yyjson_is_str(yyjson_obj_get(refs, "Pose")))
        out->pose_file = l2d_strdup(yyjson_get_str(yyjson_obj_get(refs, "Pose")));
    yyjson_val *texs = yyjson_obj_get(refs, "Textures");
    out->texture_count = yyjson_arr_size(texs);
    out->textures = (char **)calloc(out->texture_count, sizeof(char *));
    size_t i, n; yyjson_val *it;
    yyjson_arr_foreach(texs, i, n, it) out->textures[i] = l2d_strdup(yyjson_get_str(it));
    yyjson_val *exps = yyjson_obj_get(refs, "Expressions");
    if (yyjson_is_arr(exps) && yyjson_arr_size(exps) > 0) {
        out->expression_count = yyjson_arr_size(exps);
        out->expressions = (L2dExprRef *)calloc(out->expression_count, sizeof(L2dExprRef));
        yyjson_arr_foreach(exps, i, n, it) {
            out->expressions[i].name = l2d_strdup(yyjson_get_str(yyjson_obj_get(it, "Name")));
            out->expressions[i].file = l2d_strdup(yyjson_get_str(yyjson_obj_get(it, "File")));
        }
    }
    yyjson_val *mots = yyjson_obj_get(refs, "Motions");
    if (yyjson_is_obj(mots)) {
        size_t total = 0; yyjson_val *k, *g;
        yyjson_obj_foreach(mots, i, n, k, g) total += yyjson_arr_size(g);
        if (total > 0) {
            out->motions = (L2dMotionRef *)calloc(total, sizeof(L2dMotionRef));
            size_t pos = 0;
            yyjson_obj_foreach(mots, i, n, k, g) {
                const char *gname = yyjson_get_str(k);
                size_t j, m; yyjson_val *mi;
                yyjson_arr_foreach(g, j, m, mi) {
                    L2dMotionRef *r = &out->motions[pos++];
                    char keybuf[BONGO_CAT_ID_CAP + 16];
                    snprintf(keybuf, sizeof(keybuf), "%s_%zu", gname, j);
                    r->group = l2d_strdup(gname);
                    r->index = (int)j;
                    r->key = l2d_strdup(keybuf);
                    r->file = l2d_strdup(yyjson_get_str(yyjson_obj_get(mi, "File")));
                    yyjson_val *fi = yyjson_obj_get(mi, "FadeInTime");
                    yyjson_val *fo = yyjson_obj_get(mi, "FadeOutTime");
                    r->fade_in = yyjson_is_num(fi) ? (float)yyjson_get_num(fi) : -1.0f;
                    r->fade_out = yyjson_is_num(fo) ? (float)yyjson_get_num(fo) : -1.0f;
                }
            }
            out->motion_count = pos;
        }
    }
    yyjson_val *groups = yyjson_obj_get(root, "Groups");
    if (yyjson_is_arr(groups)) {
        yyjson_arr_foreach(groups, i, n, it) {
            const char *name = yyjson_get_str(yyjson_obj_get(it, "Name"));
            yyjson_val *ids = yyjson_obj_get(it, "Ids");
            if (!name || !yyjson_is_arr(ids) || yyjson_arr_size(ids) == 0) continue;
            size_t cnt = yyjson_arr_size(ids), j, m; yyjson_val *idv;
            if (strcmp(name, "EyeBlink") == 0 && !out->eye_blink_ids) {
                out->eye_blink_ids = (char **)calloc(cnt, sizeof(char *));
                out->eye_blink_count = cnt;
                yyjson_arr_foreach(ids, j, m, idv)
                    out->eye_blink_ids[j] = l2d_strdup(yyjson_get_str(idv));
            } else if (strcmp(name, "LipSync") == 0 && !out->lip_sync_ids) {
                out->lip_sync_ids = (char **)calloc(cnt, sizeof(char *));
                out->lip_sync_count = cnt;
                yyjson_arr_foreach(ids, j, m, idv)
                    out->lip_sync_ids[j] = l2d_strdup(yyjson_get_str(idv));
            }
        }
    }
    parse_layout(&out->layout, yyjson_obj_get(root, "Layout"));
    yyjson_doc_free(doc);
    return true;
}

void l2d_setting_free(L2dSetting *s) {
    if (!s) return;
    free(s->moc_file); free(s->physics_file); free(s->pose_file);
    for (size_t i = 0; i < s->texture_count; ++i) free(s->textures[i]);
    free(s->textures);
    for (size_t i = 0; i < s->expression_count; ++i) {
        free(s->expressions[i].name); free(s->expressions[i].file);
    }
    free(s->expressions);
    for (size_t i = 0; i < s->motion_count; ++i) {
        free(s->motions[i].group); free(s->motions[i].key); free(s->motions[i].file);
    }
    free(s->motions);
    for (size_t i = 0; i < s->eye_blink_count; ++i) free(s->eye_blink_ids[i]);
    free(s->eye_blink_ids);
    for (size_t i = 0; i < s->lip_sync_count; ++i) free(s->lip_sync_ids[i]);
    free(s->lip_sync_ids);
    memset(s, 0, sizeof(*s));
}
