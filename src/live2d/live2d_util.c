#include "live2d_internal.h"
#include "bongo_cat/file.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void *l2d_aligned_alloc(size_t alignment, size_t size) {
    if (alignment < sizeof(void *)) alignment = sizeof(void *);
    if (size == 0) size = alignment;
    void *raw = malloc(size + alignment + sizeof(void *));
    if (!raw) return NULL;
    uintptr_t addr = (uintptr_t)raw + sizeof(void *);
    uintptr_t aligned = (addr + alignment - 1u) & ~(alignment - 1u);
    ((void **)aligned)[-1] = raw;
    return (void *)aligned;
}

void l2d_aligned_free(void *ptr) {
    if (!ptr) return;
    free(((void **)ptr)[-1]);
}

unsigned char *l2d_read_file(const char *path, size_t max_bytes, size_t *out_size) {
    if (out_size) *out_size = 0;
    if (!path || !path[0]) return NULL;
    FILE *stream = bongo_cat_file_open(path, "rb");
    if (!stream || fseek(stream, 0, SEEK_END) != 0) {
        if (stream) fclose(stream);
        return NULL;
    }
    long sz = ftell(stream);
    if (sz <= 0 || (size_t)sz > max_bytes || fseek(stream, 0, SEEK_SET) != 0) {
        fclose(stream);
        return NULL;
    }
    unsigned char *buf = (unsigned char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(stream);
        return NULL;
    }
    bool ok = fread(buf, 1, (size_t)sz, stream) == (size_t)sz;
    fclose(stream);
    if (!ok) {
        free(buf);
        return NULL;
    }
    buf[sz] = '\0';
    if (out_size) *out_size = (size_t)sz;
    return buf;
}

char *l2d_strdup(const char *s) {
    if (!s) return NULL;
    size_t len = strlen(s);
    char *copy = (char *)malloc(len + 1);
    if (copy) memcpy(copy, s, len + 1);
    return copy;
}

int l2d_find_param(const csmModel *model, const char *id) {
    if (!model || !id) return -1;
    int count = csmGetParameterCount(model);
    const char **ids = csmGetParameterIds(model);
    for (int i = 0; i < count; ++i)
        if (ids[i] && strcmp(ids[i], id) == 0) return i;
    return -1;
}

int l2d_find_part(const csmModel *model, const char *id) {
    if (!model || !id) return -1;
    int count = csmGetPartCount(model);
    const char **ids = csmGetPartIds(model);
    for (int i = 0; i < count; ++i)
        if (ids[i] && strcmp(ids[i], id) == 0) return i;
    return -1;
}

void l2d_mat4_identity(L2dMat4 *m) {
    memset(m->m, 0, sizeof(m->m));
    m->m[0] = m->m[5] = m->m[10] = m->m[15] = 1.0f;
}

void l2d_mat4_scale(L2dMat4 *m, float sx, float sy) {
    m->m[0] *= sx; m->m[1] *= sx; m->m[2] *= sx; m->m[3] *= sx;
    m->m[4] *= sy; m->m[5] *= sy; m->m[6] *= sy; m->m[7] *= sy;
}

void l2d_mat4_translate(L2dMat4 *m, float tx, float ty) {
    m->m[12] += m->m[0] * tx + m->m[4] * ty;
    m->m[13] += m->m[1] * tx + m->m[5] * ty;
}

void l2d_mat4_multiply(L2dMat4 *dst, const L2dMat4 *a, const L2dMat4 *b) {
    L2dMat4 r;
    for (int col = 0; col < 4; ++col) {
        for (int row = 0; row < 4; ++row) {
            r.m[col * 4 + row] =
                a->m[0 * 4 + row] * b->m[col * 4 + 0] +
                a->m[1 * 4 + row] * b->m[col * 4 + 1] +
                a->m[2 * 4 + row] * b->m[col * 4 + 2] +
                a->m[3 * 4 + row] * b->m[col * 4 + 3];
        }
    }
    *dst = r;
}

float l2d_mat4_tx(const L2dMat4 *m, float x) {
    return m->m[0] * x + m->m[12];
}

float l2d_mat4_ty(const L2dMat4 *m, float y) {
    return m->m[5] * y + m->m[13];
}

void l2d_setup_model_matrix(L2dMat4 *mat, const L2dLayout *l,
    float cw, float ch) {
    l2d_mat4_identity(mat);
    float s = (ch > 0.0f) ? (2.0f / ch) : 1.0f;
    if (l && l->has_width && cw > 0.0f) s = l->width / cw;
    else if (l && l->has_height && ch > 0.0f) s = l->height / ch;
    l2d_mat4_scale(mat, s, s);
    if (!l) return;
    float w = cw * s, h = ch * s;
    if (l->has_center_x) mat->m[12] = l->center_x;
    else if (l->has_x) mat->m[12] = l->x + w * 0.5f;
    else if (l->has_left) mat->m[12] = l->left + w * 0.5f;
    else if (l->has_right) mat->m[12] = l->right - w * 0.5f;
    if (l->has_center_y) mat->m[13] = l->center_y;
    else if (l->has_y) mat->m[13] = l->y - h * 0.5f;
    else if (l->has_top) mat->m[13] = l->top - h * 0.5f;
    else if (l->has_bottom) mat->m[13] = l->bottom + h * 0.5f;
}
