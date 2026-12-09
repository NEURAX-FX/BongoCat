#include "bongo_cat/frame_target.h"
#include "bongo_cat/gl_api.h"

#include <SDL3/SDL_log.h>
#include <stdlib.h>

#ifndef GL_READ_FRAMEBUFFER_BINDING
#define GL_READ_FRAMEBUFFER_BINDING 0x8CAA
#endif
#ifndef GL_MAX_SAMPLES
#define GL_MAX_SAMPLES 0x8D57
#endif

struct BongoCatFrameTarget {
    BongoCatGL gl;
    GLuint msaa_fbo;
    GLuint msaa_color_rb;
    GLuint resolve_fbo;
    GLuint color_texture;
    int width;
    int height;
    int requested_samples;
    int samples;
    bool valid;
};

static void release_storage(BongoCatFrameTarget *target) {
    if (!target) return;
    if (target->msaa_fbo) {
        target->gl.delete_framebuffers(1, &target->msaa_fbo);
        target->msaa_fbo = 0;
    }
    if (target->msaa_color_rb) {
        target->gl.delete_renderbuffers(1, &target->msaa_color_rb);
        target->msaa_color_rb = 0;
    }
    if (target->resolve_fbo) {
        target->gl.delete_framebuffers(1, &target->resolve_fbo);
        target->resolve_fbo = 0;
    }
    if (target->color_texture) {
        glDeleteTextures(1, &target->color_texture);
        target->color_texture = 0;
    }
    target->width = target->height = 0;
    target->samples = 0;
    target->valid = false;
}

static bool create_resolve_target(BongoCatFrameTarget *target,
    int width, int height) {
    glGenTextures(1, &target->color_texture);
    if (!target->color_texture) return false;
    glBindTexture(GL_TEXTURE_2D, target->color_texture);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0,
        GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glBindTexture(GL_TEXTURE_2D, 0);

    target->gl.gen_framebuffers(1, &target->resolve_fbo);
    if (!target->resolve_fbo) return false;
    target->gl.bind_framebuffer(GL_FRAMEBUFFER, target->resolve_fbo);
    target->gl.framebuffer_texture_2d(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
        GL_TEXTURE_2D, target->color_texture, 0);
    GLenum status = target->gl.check_framebuffer_status(GL_FRAMEBUFFER);
    target->gl.bind_framebuffer(GL_FRAMEBUFFER, 0);
    return status == GL_FRAMEBUFFER_COMPLETE;
}

static bool try_create_msaa_target(BongoCatFrameTarget *target,
    int width, int height, int samples) {
    target->gl.gen_renderbuffers(1, &target->msaa_color_rb);
    target->gl.gen_framebuffers(1, &target->msaa_fbo);
    if (!target->msaa_color_rb || !target->msaa_fbo) return false;
    target->gl.bind_renderbuffer(GL_RENDERBUFFER, target->msaa_color_rb);
    target->gl.renderbuffer_storage_multisample(GL_RENDERBUFFER, samples,
        GL_RGBA8, width, height);
    target->gl.bind_renderbuffer(GL_RENDERBUFFER, 0);
    target->gl.bind_framebuffer(GL_FRAMEBUFFER, target->msaa_fbo);
    target->gl.framebuffer_renderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
        GL_RENDERBUFFER, target->msaa_color_rb);
    GLenum status = target->gl.check_framebuffer_status(GL_FRAMEBUFFER);
    target->gl.bind_framebuffer(GL_FRAMEBUFFER, 0);
    if (status == GL_FRAMEBUFFER_COMPLETE) return true;
    target->gl.delete_framebuffers(1, &target->msaa_fbo);
    target->gl.delete_renderbuffers(1, &target->msaa_color_rb);
    target->msaa_fbo = 0;
    target->msaa_color_rb = 0;
    return false;
}

static bool rebuild_storage(BongoCatFrameTarget *target,
    int width, int height, int requested_samples) {
    release_storage(target);
    bongo_cat_gl_clear_errors();
    if (!create_resolve_target(target, width, height) ||
        glGetError() != GL_NO_ERROR) {
        release_storage(target);
        return false;
    }
    int active_samples = 0;
    if (requested_samples > 1) {
        GLint max_samples = 0;
        glGetIntegerv(GL_MAX_SAMPLES, &max_samples);
        int candidates[2] = {requested_samples, 2};
        for (size_t i = 0; i < 2; ++i) {
            int count = candidates[i];
            if (max_samples > 0 && count > max_samples) count = (int)max_samples;
            if (count <= 1) continue;
            if (i == 1 && count == candidates[0]) continue;
            bongo_cat_gl_clear_errors();
            if (try_create_msaa_target(target, width, height, count) &&
                glGetError() == GL_NO_ERROR) {
                active_samples = count;
                break;
            }
        }
    }
    target->width = width;
    target->height = height;
    target->requested_samples = requested_samples;
    target->samples = active_samples;
    target->valid = true;
    SDL_Log("[runtime] Offscreen frame target ready: size=%dx%d msaa=%d (requested=%d)",
        width, height, active_samples, requested_samples);
    return true;
}

BongoCatFrameTarget *bongo_cat_frame_target_create(BongoCatError *error) {
    BongoCatFrameTarget *target = calloc(1, sizeof(*target));
    if (!target) {
        bongo_cat_error_set(error, BONGO_CAT_ERROR_MEMORY,
            "Cannot allocate offscreen frame target");
        return NULL;
    }
    if (!bongo_cat_gl_load(&target->gl, error)) {
        free(target);
        return NULL;
    }
    return target;
}

void bongo_cat_frame_target_destroy(BongoCatFrameTarget *target) {
    if (!target) return;
    release_storage(target);
    free(target);
}

bool bongo_cat_frame_target_begin(BongoCatFrameTarget *target,
    int width, int height, int requested_samples) {
    if (!target || width < 1 || height < 1) return false;
    if (!target->valid || target->width != width || target->height != height ||
        target->requested_samples != requested_samples) {
        if (!rebuild_storage(target, width, height, requested_samples))
            return false;
    }
    target->gl.bind_framebuffer(GL_FRAMEBUFFER,
        target->msaa_fbo ? target->msaa_fbo : target->resolve_fbo);
    return true;
}

void bongo_cat_frame_target_resolve(BongoCatFrameTarget *target) {
    if (!target || !target->valid) return;
    if (target->msaa_fbo) {
        glDisable(GL_SCISSOR_TEST);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
        target->gl.bind_framebuffer(GL_READ_FRAMEBUFFER, target->msaa_fbo);
        target->gl.bind_framebuffer(GL_DRAW_FRAMEBUFFER, target->resolve_fbo);
        target->gl.blit_framebuffer(0, 0, target->width, target->height,
            0, 0, target->width, target->height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    }
    target->gl.bind_framebuffer(GL_FRAMEBUFFER, target->resolve_fbo);
}

void bongo_cat_frame_target_blit_to_screen(BongoCatFrameTarget *target,
    int width, int height) {
    if (!target || !target->valid) return;
    glDisable(GL_SCISSOR_TEST);
    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    target->gl.bind_framebuffer(GL_READ_FRAMEBUFFER, target->resolve_fbo);
    target->gl.bind_framebuffer(GL_DRAW_FRAMEBUFFER, 0);
    target->gl.blit_framebuffer(0, 0, target->width, target->height,
        0, 0, width, height, GL_COLOR_BUFFER_BIT, GL_NEAREST);
    target->gl.bind_framebuffer(GL_FRAMEBUFFER, 0);
}

bool bongo_cat_frame_target_read_pixel(const BongoCatFrameTarget *target,
    int x, int y, unsigned char rgba[4]) {
    if (!target || !target->valid || !rgba ||
        x < 0 || y < 0 || x >= target->width || y >= target->height)
        return false;
    GLint previous_fbo = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_fbo);
    target->gl.bind_framebuffer(GL_READ_FRAMEBUFFER, target->resolve_fbo);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(x, y, 1, 1, GL_RGBA, GL_UNSIGNED_BYTE, rgba);
    target->gl.bind_framebuffer(GL_READ_FRAMEBUFFER, (GLuint)previous_fbo);
    glReadBuffer(previous_fbo ? GL_COLOR_ATTACHMENT0 : GL_BACK);
    return glGetError() == GL_NO_ERROR;
}

bool bongo_cat_frame_target_read_rgba(const BongoCatFrameTarget *target,
    int width, int height, unsigned char *pixels) {
    if (!target || !target->valid || !pixels ||
        width != target->width || height != target->height)
        return false;
    GLint previous_fbo = 0;
    glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING, &previous_fbo);
    target->gl.bind_framebuffer(GL_READ_FRAMEBUFFER, target->resolve_fbo);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    target->gl.bind_framebuffer(GL_READ_FRAMEBUFFER, (GLuint)previous_fbo);
    glReadBuffer(previous_fbo ? GL_COLOR_ATTACHMENT0 : GL_BACK);
    return glGetError() == GL_NO_ERROR;
}

bool bongo_cat_frame_target_valid(const BongoCatFrameTarget *target) {
    return target && target->valid;
}

int bongo_cat_frame_target_samples(const BongoCatFrameTarget *target) {
    return target && target->valid ? target->samples : 0;
}

void bongo_cat_frame_target_size(const BongoCatFrameTarget *target,
    int *width, int *height) {
    if (width) *width = target && target->valid ? target->width : 0;
    if (height) *height = target && target->valid ? target->height : 0;
}
