#include "live2d_internal.h"

#include <stdlib.h>

static void draw_mesh(L2dRenderer *r, const csmVector2 *pos, const csmVector2 *uv,
    int vcount, const unsigned short *idx, int icount) {
    size_t floats = (size_t)vcount * 4;
    if (floats > r->vertex_scratch_cap) {
        r->vertex_scratch = (float *)realloc(r->vertex_scratch, floats * sizeof(float));
        r->vertex_scratch_cap = floats;
    }
    for (int i = 0; i < vcount; ++i) {
        r->vertex_scratch[i * 4 + 0] = pos[i].X;
        r->vertex_scratch[i * 4 + 1] = pos[i].Y;
        r->vertex_scratch[i * 4 + 2] = uv[i].X;
        r->vertex_scratch[i * 4 + 3] = uv[i].Y;
    }
    bongo_cat_gl_upload_stream(&r->gl, GL_ARRAY_BUFFER, r->vbo, &r->vbo_cap,
        r->vertex_scratch, floats * sizeof(float));
    bongo_cat_gl_upload_stream(&r->gl, GL_ELEMENT_ARRAY_BUFFER, r->ebo, &r->ebo_cap,
        idx, (size_t)icount * sizeof(unsigned short));
    glDrawElements(GL_TRIANGLES, icount, GL_UNSIGNED_SHORT, NULL);
}

static void apply_blend_mode(BongoCatGL *gl, csmFlags flags, int ext_blend) {
    int color_mode = ext_blend & 0xFF;
    if (color_mode == csmColorBlendType_AddCompatible ||
        color_mode == csmColorBlendType_Add ||
        color_mode == csmColorBlendType_AddGlow ||
        (flags & csmBlendAdditive)) {
        gl->blend_func_separate(GL_ONE, GL_ONE, GL_ZERO, GL_ONE);
    } else if (color_mode == csmColorBlendType_MultiplyCompatible ||
        color_mode == csmColorBlendType_Multiply ||
        (flags & csmBlendMultiplicative)) {
        gl->blend_func_separate(GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA,
            GL_ZERO, GL_ONE);
    } else {
        gl->blend_func_separate(GL_ONE, GL_ONE_MINUS_SRC_ALPHA,
            GL_ONE, GL_ONE_MINUS_SRC_ALPHA);
    }
}

void l2d_renderer_draw(L2dModel *m, const L2dMat4 *mvp) {
    L2dRenderer *r = &m->renderer;
    if (!r->initialized || !m->model) return;
    int dc = csmGetDrawableCount(m->model);
    if (dc <= 0) return;
    BongoCatGL *gl = &r->gl;

    GLint prev_fbo = 0, prev_vp[4] = {0};
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo);
    glGetIntegerv(GL_VIEWPORT, prev_vp);

    const csmVector2 **pos = csmGetDrawableVertexPositions(m->model);
    const csmVector2 **uv = csmGetDrawableVertexUvs(m->model);
    const int *vcounts = csmGetDrawableVertexCounts(m->model);
    const int *icounts = csmGetDrawableIndexCounts(m->model);
    const unsigned short **indices = csmGetDrawableIndices(m->model);
    const int *texs = csmGetDrawableTextureIndices(m->model);
    const csmFlags *cflags = csmGetDrawableConstantFlags(m->model);
    const csmFlags *dflags = csmGetDrawableDynamicFlags(m->model);
    const float *opacities = csmGetDrawableOpacities(m->model);
    const csmVector4 *muls = csmGetDrawableMultiplyColors(m->model);
    const csmVector4 *scrs = csmGetDrawableScreenColors(m->model);
    const int *orders = csmGetRenderOrders(m->model);
    const int *blends = csmGetDrawableBlendModes(m->model);

    gl->bind_vertex_array(r->vao);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);

    if (r->mask_group_count > 0) {
        l2d_renderer_ensure_masks(r, prev_vp[2], prev_vp[3]);
        gl->use_program(r->prog_mask_write);
        gl->uniform_matrix_4fv(gl->uniform_location(r->prog_mask_write, "uMvp"),
            1, GL_FALSE, mvp->m);
        gl->uniform_1i(gl->uniform_location(r->prog_mask_write, "uTex"), 0);
        GLint u_chan = gl->uniform_location(r->prog_mask_write, "uChan");
        glDisable(GL_CULL_FACE);
        gl->blend_func_separate(GL_ONE, GL_ONE, GL_ONE, GL_ONE);
        glViewport(0, 0, r->mask_size, r->mask_size);
        for (int b = 0; b < r->mask_buf_count; ++b) {
            gl->bind_framebuffer(GL_FRAMEBUFFER, r->mask_fbos[b]);
            glClearColor(0.0f, 0.0f, 0.0f, 0.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            for (int g = b * 4; g < r->mask_group_count && g < (b + 1) * 4; ++g) {
                float ch[4] = {0, 0, 0, 0};
                ch[r->mask_groups[g].channel] = 1.0f;
                r->u4fv(u_chan, 1, ch);
                for (int mi = 0; mi < r->mask_groups[g].mask_count; ++mi) {
                    int md = r->mask_groups[g].masks[mi];
                    if (md < 0 || md >= dc || icounts[md] <= 0 || vcounts[md] <= 0) continue;
                    int ti = texs[md];
                    if (ti < 0 || (size_t)ti >= m->texture_count) continue;
                    gl->active_texture(GL_TEXTURE0);
                    glBindTexture(GL_TEXTURE_2D, m->textures[ti]);
                    draw_mesh(r, pos[md], uv[md], vcounts[md], indices[md], icounts[md]);
                }
            }
        }
        gl->bind_framebuffer(GL_FRAMEBUFFER, (GLuint)prev_fbo);
        glViewport(prev_vp[0], prev_vp[1], prev_vp[2], prev_vp[3]);
    }

    for (int d = 0; d < dc; ++d) r->sorted_drawables[orders[d]] = d;
    for (int i = 0; i < dc; ++i) {
        int d = r->sorted_drawables[i];
        if (!(dflags[d] & csmIsVisible) || opacities[d] <= 0.001f ||
            icounts[d] <= 0 || vcounts[d] <= 0) continue;
        int ti = texs[d];
        if (ti < 0 || (size_t)ti >= m->texture_count) continue;
        int mg = r->drawable_mask_group[d];
        GLuint prog = mg >= 0 ? r->prog_masked : r->prog_draw;
        gl->use_program(prog);
        gl->uniform_matrix_4fv(gl->uniform_location(prog, "uMvp"), 1, GL_FALSE, mvp->m);
        gl->uniform_1i(gl->uniform_location(prog, "uTex"), 0);
        r->u4f(gl->uniform_location(prog, "uBaseColor"),
            1.0f, 1.0f, 1.0f, opacities[d] * m->model_opacity);
        r->u4f(gl->uniform_location(prog, "uMulColor"),
            muls[d].X, muls[d].Y, muls[d].Z, muls[d].W);
        r->u4f(gl->uniform_location(prog, "uScrColor"),
            scrs[d].X, scrs[d].Y, scrs[d].Z, scrs[d].W);
        gl->active_texture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, m->textures[ti]);
        if (mg >= 0) {
            float ch[4] = {0, 0, 0, 0};
            ch[r->mask_groups[mg].channel] = 1.0f;
            gl->uniform_1i(gl->uniform_location(prog, "uMask"), 1);
            r->u2f(gl->uniform_location(prog, "uMaskRes"),
                (float)prev_vp[2], (float)prev_vp[3]);
            r->u4fv(gl->uniform_location(prog, "uChan"), 1, ch);
            r->u1f(gl->uniform_location(prog, "uInvert"),
                (cflags[d] & csmIsInvertedMask) ? 1.0f : 0.0f);
            gl->active_texture(GL_TEXTURE1);
            glBindTexture(GL_TEXTURE_2D, r->mask_texs[r->mask_groups[mg].tex_idx]);
        }
        if (cflags[d] & csmIsDoubleSided) glDisable(GL_CULL_FACE);
        else { glEnable(GL_CULL_FACE); glFrontFace(GL_CCW); glCullFace(GL_BACK); }
        apply_blend_mode(gl, cflags[d], blends[d]);
        draw_mesh(r, pos[d], uv[d], vcounts[d], indices[d], icounts[d]);
    }
    glDisable(GL_CULL_FACE);
    gl->active_texture(GL_TEXTURE0);
    gl->bind_vertex_array(0);
    gl->use_program(0);
}
