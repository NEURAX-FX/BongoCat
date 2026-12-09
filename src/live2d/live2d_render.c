#include "live2d_internal.h"

#include <SDL3/SDL_video.h>
#include <stdlib.h>
#include <string.h>

#ifdef BONGO_CAT_USE_GLES
#define L2D_GLSL_HDR "#version 300 es\nprecision highp float;\n"
#else
#define L2D_GLSL_HDR "#version 330 core\n"
#endif

static const char *L2D_VS =
    L2D_GLSL_HDR
    "layout(location=0) in vec2 aPos;\n"
    "layout(location=1) in vec2 aUv;\n"
    "uniform mat4 uMvp;\n"
    "out vec2 vUv;\n"
    "void main(){ gl_Position=uMvp*vec4(aPos,0.0,1.0); vUv=vec2(aUv.x,1.0-aUv.y); }\n";

static const char *L2D_FS_DRAW =
    L2D_GLSL_HDR
    "in vec2 vUv;\n"
    "uniform sampler2D uTex;\n"
    "uniform vec4 uBaseColor;\n"
    "uniform vec4 uMulColor;\n"
    "uniform vec4 uScrColor;\n"
    "out vec4 FragColor;\n"
    "void main(){\n"
    "  vec4 t=texture(uTex,vUv);\n"
    "  t.rgb*=uMulColor.rgb;\n"
    "  t.rgb=t.rgb+uScrColor.rgb-t.rgb*uScrColor.rgb;\n"
    "  vec4 c=t*uBaseColor;\n"
    "  FragColor=vec4(c.rgb*c.a,c.a);\n"
    "}\n";

static const char *L2D_FS_MASKED =
    L2D_GLSL_HDR
    "in vec2 vUv;\n"
    "uniform sampler2D uTex;\n"
    "uniform sampler2D uMask;\n"
    "uniform vec2 uMaskRes;\n"
    "uniform vec4 uChan;\n"
    "uniform float uInvert;\n"
    "uniform vec4 uBaseColor;\n"
    "uniform vec4 uMulColor;\n"
    "uniform vec4 uScrColor;\n"
    "out vec4 FragColor;\n"
    "void main(){\n"
    "  vec4 t=texture(uTex,vUv);\n"
    "  t.rgb*=uMulColor.rgb;\n"
    "  t.rgb=t.rgb+uScrColor.rgb-t.rgb*uScrColor.rgb;\n"
    "  vec4 c=t*uBaseColor;\n"
    "  float m=dot(texture(uMask,gl_FragCoord.xy/uMaskRes),uChan);\n"
    "  if(uInvert>0.5) m=1.0-m;\n"
    "  c.a*=m;\n"
    "  FragColor=vec4(c.rgb*c.a,c.a);\n"
    "}\n";

static const char *L2D_FS_MASK_WRITE =
    L2D_GLSL_HDR
    "in vec2 vUv;\n"
    "uniform sampler2D uTex;\n"
    "uniform vec4 uChan;\n"
    "out vec4 FragColor;\n"
    "void main(){ FragColor=texture(uTex,vUv).a*uChan; }\n";

static int cmp_int(const void *a, const void *b) {
    return (*(const int *)a) - (*(const int *)b);
}

static void build_mask_groups(L2dRenderer *r, const csmModel *model) {
    int dc = csmGetDrawableCount(model);
    r->drawable_cap = dc;
    r->drawable_mask_group = (int *)malloc((size_t)(dc > 0 ? dc : 1) * sizeof(int));
    r->sorted_drawables = (int *)malloc((size_t)(dc > 0 ? dc : 1) * sizeof(int));
    const int *mcounts = csmGetDrawableMaskCounts(model);
    const int **masks = csmGetDrawableMasks(model);
    int gcap = 16;
    r->mask_groups = (L2dMaskGroup *)calloc((size_t)gcap, sizeof(L2dMaskGroup));
    r->mask_group_count = 0;
    if (!r->drawable_mask_group || !r->sorted_drawables || !r->mask_groups) return;

    for (int d = 0; d < dc; ++d) {
        r->drawable_mask_group[d] = -1;
        if (mcounts[d] <= 0 || !masks[d]) continue;
        int mc = mcounts[d];
        int *sorted = (int *)malloc((size_t)mc * sizeof(int));
        if (!sorted) continue;
        memcpy(sorted, masks[d], (size_t)mc * sizeof(int));
        qsort(sorted, (size_t)mc, sizeof(int), cmp_int);
        int found = -1;
        for (int g = 0; g < r->mask_group_count; ++g) {
            if (r->mask_groups[g].mask_count == mc &&
                memcmp(r->mask_groups[g].masks, sorted, (size_t)mc * sizeof(int)) == 0) {
                found = g; break;
            }
        }
        if (found >= 0) {
            free(sorted);
            r->drawable_mask_group[d] = found;
        } else {
            if (r->mask_group_count == gcap) {
                gcap *= 2;
                L2dMaskGroup *ng = (L2dMaskGroup *)realloc(r->mask_groups,
                    (size_t)gcap * sizeof(L2dMaskGroup));
                if (!ng) { free(sorted); continue; }
                r->mask_groups = ng;
            }
            int gid = r->mask_group_count++;
            r->mask_groups[gid].masks = sorted;
            r->mask_groups[gid].mask_count = mc;
            r->mask_groups[gid].tex_idx = gid / 4;
            r->mask_groups[gid].channel = gid % 4;
            r->drawable_mask_group[d] = gid;
        }
    }
}

void l2d_renderer_ensure_masks(L2dRenderer *r, int w, int h) {
    int needed = (r->mask_group_count + 3) / 4;
    if (needed <= 0) return;
    int sz = w > h ? w : h;
    if (sz < 256) sz = 256;
    if (sz > 1024) sz = 1024;
    if (r->mask_buf_count == needed && r->mask_size == sz) return;
    if (r->mask_fbos) {
        r->gl.delete_framebuffers(r->mask_buf_count, r->mask_fbos);
        glDeleteTextures(r->mask_buf_count, r->mask_texs);
        free(r->mask_fbos); free(r->mask_texs);
    }
    r->mask_buf_count = needed;
    r->mask_size = sz;
    r->mask_fbos = (GLuint *)calloc((size_t)needed, sizeof(GLuint));
    r->mask_texs = (GLuint *)calloc((size_t)needed, sizeof(GLuint));
    r->gl.gen_framebuffers(needed, r->mask_fbos);
    glGenTextures(needed, r->mask_texs);
    GLint prev_fbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prev_fbo);
    for (int i = 0; i < needed; ++i) {
        glBindTexture(GL_TEXTURE_2D, r->mask_texs[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, sz, sz, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        r->gl.bind_framebuffer(GL_FRAMEBUFFER, r->mask_fbos[i]);
        r->gl.framebuffer_texture_2d(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
            GL_TEXTURE_2D, r->mask_texs[i], 0);
    }
    r->gl.bind_framebuffer(GL_FRAMEBUFFER, (GLuint)prev_fbo);
}

static bool load_uniform_procs(L2dRenderer *r) {
    SDL_FunctionPointer p1 = SDL_GL_GetProcAddress("glUniform1f");
    SDL_FunctionPointer p2 = SDL_GL_GetProcAddress("glUniform2f");
    SDL_FunctionPointer p4 = SDL_GL_GetProcAddress("glUniform4f");
    SDL_FunctionPointer p4v = SDL_GL_GetProcAddress("glUniform4fv");
    memcpy(&r->u1f, &p1, sizeof(r->u1f));
    memcpy(&r->u2f, &p2, sizeof(r->u2f));
    memcpy(&r->u4f, &p4, sizeof(r->u4f));
    memcpy(&r->u4fv, &p4v, sizeof(r->u4fv));
    return r->u1f && r->u2f && r->u4f && r->u4fv;
}

bool l2d_renderer_init(L2dRenderer *r, const csmModel *model, BongoCatError *error) {
    memset(r, 0, sizeof(*r));
    if (!bongo_cat_gl_load(&r->gl, error) || !load_uniform_procs(r)) {
        bongo_cat_error_set(error, BONGO_CAT_ERROR_CUBISM,
            "Failed to load OpenGL functions for Live2D renderer");
        return false;
    }
    r->prog_draw = bongo_cat_gl_program(&r->gl, L2D_VS, L2D_FS_DRAW, error);
    r->prog_masked = bongo_cat_gl_program(&r->gl, L2D_VS, L2D_FS_MASKED, error);
    r->prog_mask_write = bongo_cat_gl_program(&r->gl, L2D_VS, L2D_FS_MASK_WRITE, error);
    if (!r->prog_draw || !r->prog_masked || !r->prog_mask_write) {
        l2d_renderer_destroy(r);
        return false;
    }
    r->gl.gen_vertex_arrays(1, &r->vao);
    r->gl.gen_buffers(1, &r->vbo);
    r->gl.gen_buffers(1, &r->ebo);
    r->gl.bind_vertex_array(r->vao);
    r->gl.bind_buffer(GL_ARRAY_BUFFER, r->vbo);
    r->gl.bind_buffer(GL_ELEMENT_ARRAY_BUFFER, r->ebo);
    r->gl.enable_attribute(0);
    r->gl.attribute_pointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), (void *)0);
    r->gl.enable_attribute(1);
    r->gl.attribute_pointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
        (void *)(2 * sizeof(float)));
    r->gl.bind_vertex_array(0);
    build_mask_groups(r, model);
    r->initialized = true;
    return true;
}

void l2d_renderer_destroy(L2dRenderer *r) {
    if (!r) return;
    if (r->prog_draw && r->gl.delete_program) r->gl.delete_program(r->prog_draw);
    if (r->prog_masked && r->gl.delete_program) r->gl.delete_program(r->prog_masked);
    if (r->prog_mask_write && r->gl.delete_program) r->gl.delete_program(r->prog_mask_write);
    if (r->vao && r->gl.delete_vertex_arrays) r->gl.delete_vertex_arrays(1, &r->vao);
    if (r->vbo && r->gl.delete_buffers) r->gl.delete_buffers(1, &r->vbo);
    if (r->ebo && r->gl.delete_buffers) r->gl.delete_buffers(1, &r->ebo);
    if (r->mask_fbos) {
        if (r->gl.delete_framebuffers)
            r->gl.delete_framebuffers(r->mask_buf_count, r->mask_fbos);
        glDeleteTextures(r->mask_buf_count, r->mask_texs);
        free(r->mask_fbos); free(r->mask_texs);
    }
    for (int i = 0; i < r->mask_group_count; ++i) free(r->mask_groups[i].masks);
    free(r->mask_groups);
    free(r->drawable_mask_group);
    free(r->sorted_drawables);
    free(r->vertex_scratch);
    memset(r, 0, sizeof(*r));
}
