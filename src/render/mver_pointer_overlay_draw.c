#include "mver_pointer_overlay_internal.h"

#include "bongo_cat/gl_headers.h"
#include <math.h>

#define POINTER_BATCH_VERTEX_CAP 896
#define POINTER_BATCH_SPAN_CAP 8

typedef struct PointerVertex {
    float x, y, u, v;
    float r, g, b, a;
} PointerVertex;

typedef struct PointerSpan {
    unsigned int texture;
    int first;
    int count;
} PointerSpan;

typedef struct PointerBatch {
    PointerVertex vertices[POINTER_BATCH_VERTEX_CAP];
    PointerSpan spans[POINTER_BATCH_SPAN_CAP];
    size_t vertex_count;
    size_t span_count;
} PointerBatch;

static PointerVertex vertex(const BongoCatMverPointerOverlay *value,
    float x, float y, float u, float v, float r, float g, float b, float a) {
    return (PointerVertex){2.0f * x / value->reference_width - 1.0f,
        1.0f - 2.0f * y / value->reference_height, u, v, r, g, b, a};
}

static PointerVertex *batch_reserve(PointerBatch *batch, unsigned int texture,
    size_t count) {
    if (!batch || !count ||
        batch->vertex_count + count > POINTER_BATCH_VERTEX_CAP) return NULL;
    PointerVertex *out = &batch->vertices[batch->vertex_count];
    if (batch->span_count > 0 &&
        batch->spans[batch->span_count - 1].texture == texture) {
        batch->spans[batch->span_count - 1].count += (int)count;
    } else {
        if (batch->span_count >= POINTER_BATCH_SPAN_CAP) return NULL;
        batch->spans[batch->span_count++] = (PointerSpan){
            texture, (int)batch->vertex_count, (int)count};
    }
    batch->vertex_count += count;
    return out;
}

static void flush_batch(BongoCatMverPointerOverlay *value,
    const PointerBatch *batch) {
    if (!value || !batch || !batch->vertex_count || !batch->span_count) return;
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_CULL_FACE);
    glDisable(GL_STENCIL_TEST);
    glEnable(GL_BLEND);
    value->gl.blend_equation(GL_FUNC_ADD);
    value->gl.blend_func_separate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA,
        GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    value->gl.use_program(value->program);
    value->gl.uniform_1i(value->image_location, 0);
    value->gl.active_texture(GL_TEXTURE0);
    value->gl.bind_vertex_array(value->vao);
    bongo_cat_gl_upload_stream(&value->gl, GL_ARRAY_BUFFER, value->vbo,
        &value->vbo_capacity, batch->vertices,
        batch->vertex_count * sizeof(PointerVertex));
    int last_textured = -1;
    for (size_t i = 0; i < batch->span_count; ++i) {
        const PointerSpan *span = &batch->spans[i];
        int textured = span->texture != 0;
        if (textured != last_textured) {
            value->gl.uniform_1i(value->textured_location, textured);
            last_textured = textured;
        }
        glBindTexture(GL_TEXTURE_2D, span->texture);
        glDrawArrays(GL_TRIANGLES, span->first, span->count);
    }
    value->gl.bind_vertex_array(0);
}

static void batch_texture(const BongoCatMverPointerOverlay *value,
    PointerBatch *batch, const BongoCatPointerTexture *texture,
    float x, float y) {
    if (!texture->id) return;
    PointerVertex *out = batch_reserve(batch, texture->id, 6);
    if (!out) return;
    float right = x + texture->width * value->scale;
    float bottom = y + texture->height * value->scale;
    PointerVertex tl = vertex(value, x, y, 0, 0, 1, 1, 1, 1);
    PointerVertex bl = vertex(value, x, bottom, 0, 1, 1, 1, 1, 1);
    PointerVertex tr = vertex(value, right, y, 1, 0, 1, 1, 1, 1);
    PointerVertex br = vertex(value, right, bottom, 1, 1, 1, 1, 1, 1);
    out[0] = tl; out[1] = bl; out[2] = tr;
    out[3] = bl; out[4] = br; out[5] = tr;
}

static void batch_device(const BongoCatMverPointerOverlay *value,
    PointerBatch *batch, const BongoCatMverPointerGeometry *geometry) {
    if (value->mouse) {
        batch_texture(value, batch, &value->device,
            geometry->device_x, geometry->device_y);
        if (value->left_down)
            batch_texture(value, batch, &value->left,
                geometry->device_x, geometry->device_y);
        if (value->right_down)
            batch_texture(value, batch, &value->right,
                geometry->device_x, geometry->device_y);
        if (value->side_down)
            batch_texture(value, batch, &value->side,
                geometry->device_x, geometry->device_y);
        return;
    }
    const BongoCatPointerTexture *texture = value->right_down && value->right.id
        ? &value->right : value->left_down && value->left.id
        ? &value->left : &value->device;
    batch_texture(value, batch, texture, geometry->device_x, geometry->device_y);
}

static void batch_arm_fill(const BongoCatMverPointerOverlay *value,
    PointerBatch *batch, const BongoCatMverPointerGeometry *geometry) {
    float left = geometry->arm[0].x, right = left;
    float top = geometry->arm[0].y, bottom = top;
    for (size_t index = 1; index < BONGO_CAT_MVER_ARM_POINT_COUNT; ++index) {
        left = fminf(left, geometry->arm[index].x);
        right = fmaxf(right, geometry->arm[index].x);
        top = fminf(top, geometry->arm[index].y);
        bottom = fmaxf(bottom, geometry->arm[index].y);
    }
    float width = right - left, height = bottom - top;
    if (width <= 0.0f || height <= 0.0f) return;
    PointerVertex *out = batch_reserve(batch, value->arm.id,
        BONGO_CAT_MVER_ARM_POINT_COUNT * 3);
    if (!out) return;
    PointerVertex center = vertex(value, left + width * 0.5f,
        top + height * 0.5f, 0.5f, 0.5f, 1, 1, 1, 1);
    for (size_t index = 0; index < BONGO_CAT_MVER_ARM_POINT_COUNT; ++index) {
        const BongoCatMverPoint *p0 = &geometry->arm[index];
        const BongoCatMverPoint *p1 =
            &geometry->arm[(index + 1) % BONGO_CAT_MVER_ARM_POINT_COUNT];
        out[index * 3] = center;
        out[index * 3 + 1] = vertex(value, p0->x, p0->y,
            (p0->x - left) / width, (p0->y - top) / height, 1, 1, 1, 1);
        out[index * 3 + 2] = vertex(value, p1->x, p1->y,
            (p1->x - left) / width, (p1->y - top) / height, 1, 1, 1, 1);
    }
}

static void batch_circle(const BongoCatMverPointerOverlay *value,
    PointerBatch *batch, float x, float y, float radius,
    float r, float g, float b, float alpha) {
    enum { POINTS = 30 };
    PointerVertex *out = batch_reserve(batch, 0, POINTS * 3);
    if (!out) return;
    PointerVertex center = vertex(value, x, y, 0, 0, r, g, b, alpha);
    PointerVertex prev = vertex(value, x, y - radius, 0, 0, r, g, b, alpha);
    for (int index = 1; index <= POINTS; ++index) {
        float angle = (float)index * 6.28318530718f / POINTS - 1.57079632679f;
        PointerVertex curr = vertex(value, x + cosf(angle) * radius,
            y + sinf(angle) * radius, 0, 0, r, g, b, alpha);
        out[(size_t)(index - 1) * 3] = center;
        out[(size_t)(index - 1) * 3 + 1] = prev;
        out[(size_t)(index - 1) * 3 + 2] = curr;
        prev = curr;
    }
}

static void batch_line_layer(const BongoCatMverPointerOverlay *value,
    PointerBatch *batch, const BongoCatMverPointerGeometry *geometry,
    float width, float alpha, bool shadow) {
    PointerVertex edge[BONGO_CAT_MVER_ARM_POINT_COUNT * 2];
    batch_circle(value, batch, geometry->arm[0].x, geometry->arm[0].y,
        width * 0.5f, value->line_red, value->line_green,
        value->line_blue, alpha);
    for (size_t index = 0; index + 1 < BONGO_CAT_MVER_ARM_POINT_COUNT; ++index) {
        float dx = geometry->arm[index].x - geometry->arm[index + 1].x;
        float dy = geometry->arm[index].y - geometry->arm[index + 1].y;
        float length = hypotf(dx, dy);
        float r = shadow ? 0.0f : value->line_red;
        float g = shadow ? 0.0f : value->line_green;
        float b = shadow ? 0.0f : value->line_blue;
        if (length <= 0.0f) length = 1.0f;
        edge[index * 2] = vertex(value,
            geometry->arm[index].x + dy / length * width * 0.5f,
            geometry->arm[index].y - dx / length * width * 0.5f,
            0, 0, r, g, b, alpha);
        edge[index * 2 + 1] = vertex(value,
            geometry->arm[index].x - dy / length * width * 0.5f,
            geometry->arm[index].y + dx / length * width * 0.5f,
            0, 0, r, g, b, alpha);
        width -= 0.08f;
    }
    size_t last = BONGO_CAT_MVER_ARM_POINT_COUNT - 1;
    float dx = geometry->arm[last].x - geometry->arm[last - 1].x;
    float dy = geometry->arm[last].y - geometry->arm[last - 1].y;
    float length = hypotf(dx, dy);
    if (length <= 0.0f) length = 1.0f;
    edge[last * 2] = vertex(value,
        geometry->arm[last].x - dy / length * width * 0.5f,
        geometry->arm[last].y + dx / length * width * 0.5f,
        0, 0, value->line_red, value->line_green, value->line_blue, alpha);
    edge[last * 2 + 1] = vertex(value,
        geometry->arm[last].x + dy / length * width * 0.5f,
        geometry->arm[last].y - dx / length * width * 0.5f,
        0, 0, value->line_red, value->line_green, value->line_blue, alpha);
    size_t strip_tris = BONGO_CAT_MVER_ARM_POINT_COUNT * 2 - 2;
    PointerVertex *out = batch_reserve(batch, 0, strip_tris * 3);
    if (out) {
        for (size_t i = 0; i < strip_tris; ++i) {
            out[i * 3] = edge[i];
            out[i * 3 + 1] = edge[i + 1];
            out[i * 3 + 2] = edge[i + 2];
        }
    }
    batch_circle(value, batch, geometry->arm[last].x, geometry->arm[last].y,
        width * 0.5f, value->line_red, value->line_green,
        value->line_blue, alpha);
}

static bool geometry(BongoCatMverPointerOverlay *value,
    BongoCatMverPointerGeometry *output) {
    float x = value->left_handed ? 1.0f - value->x_ratio : value->x_ratio;
    return bongo_cat_mver_pointer_geometry(x, value->y_ratio,
        &value->geometry, output);
}

void bongo_cat_mver_pointer_overlay_draw_before_keys(
    BongoCatMverPointerOverlay *value) {
    BongoCatMverPointerGeometry current;
    if (!value || !value->enabled || !geometry(value, &current)) return;
    PointerBatch batch = {0};
    if (value->mouse) batch_device(value, &batch, &current);
    batch_arm_fill(value, &batch, &current);
    batch_line_layer(value, &batch, &current, 7.0f, 77.0f / 255.0f, true);
    batch_line_layer(value, &batch, &current, 6.0f, 1.0f, false);
    flush_batch(value, &batch);
}

void bongo_cat_mver_pointer_overlay_draw_after_keys(
    BongoCatMverPointerOverlay *value) {
    BongoCatMverPointerGeometry current;
    if (!value || !value->enabled || value->mouse ||
        !geometry(value, &current)) return;
    PointerBatch batch = {0};
    batch_device(value, &batch, &current);
    flush_batch(value, &batch);
}
