#include "bongo_cat/gl_api.h"

#include <SDL3/SDL.h>
#include <string.h>

#define LOAD(member, type, name) do { \
    gl->member = (type)SDL_GL_GetProcAddress(name); \
    if (!gl->member) { bongo_cat_error_set(error, BONGO_CAT_ERROR_PLATFORM, \
        "Missing OpenGL function: %s", name); return false; } \
} while (0)

bool bongo_cat_gl_load(BongoCatGL *gl, BongoCatError *error) {
    if (!gl) return false;
    memset(gl, 0, sizeof(*gl));
    LOAD(create_shader, PFNGLCREATESHADERPROC, "glCreateShader");
    LOAD(shader_source, PFNGLSHADERSOURCEPROC, "glShaderSource");
    LOAD(compile_shader, PFNGLCOMPILESHADERPROC, "glCompileShader");
    LOAD(get_shader_iv, PFNGLGETSHADERIVPROC, "glGetShaderiv");
    LOAD(get_shader_log, PFNGLGETSHADERINFOLOGPROC, "glGetShaderInfoLog");
    LOAD(create_program, PFNGLCREATEPROGRAMPROC, "glCreateProgram");
    LOAD(attach_shader, PFNGLATTACHSHADERPROC, "glAttachShader");
    LOAD(link_program, PFNGLLINKPROGRAMPROC, "glLinkProgram");
    LOAD(get_program_iv, PFNGLGETPROGRAMIVPROC, "glGetProgramiv");
    LOAD(get_program_log, PFNGLGETPROGRAMINFOLOGPROC, "glGetProgramInfoLog");
    LOAD(delete_shader, PFNGLDELETESHADERPROC, "glDeleteShader");
    LOAD(delete_program, PFNGLDELETEPROGRAMPROC, "glDeleteProgram");
    LOAD(use_program, PFNGLUSEPROGRAMPROC, "glUseProgram");
    LOAD(gen_vertex_arrays, PFNGLGENVERTEXARRAYSPROC, "glGenVertexArrays");
    LOAD(bind_vertex_array, PFNGLBINDVERTEXARRAYPROC, "glBindVertexArray");
    LOAD(delete_vertex_arrays, PFNGLDELETEVERTEXARRAYSPROC, "glDeleteVertexArrays");
    LOAD(gen_buffers, PFNGLGENBUFFERSPROC, "glGenBuffers");
    LOAD(bind_buffer, PFNGLBINDBUFFERPROC, "glBindBuffer");
    LOAD(buffer_data, PFNGLBUFFERDATAPROC, "glBufferData");
    LOAD(buffer_sub_data, PFNGLBUFFERSUBDATAPROC, "glBufferSubData");
    LOAD(map_buffer_range, PFNGLMAPBUFFERRANGEPROC, "glMapBufferRange");
    LOAD(unmap_buffer, PFNGLUNMAPBUFFERPROC, "glUnmapBuffer");
    LOAD(delete_buffers, PFNGLDELETEBUFFERSPROC, "glDeleteBuffers");
    LOAD(enable_attribute, PFNGLENABLEVERTEXATTRIBARRAYPROC, "glEnableVertexAttribArray");
    LOAD(attribute_pointer, PFNGLVERTEXATTRIBPOINTERPROC, "glVertexAttribPointer");
    LOAD(uniform_location, PFNGLGETUNIFORMLOCATIONPROC, "glGetUniformLocation");
    LOAD(uniform_1i, PFNGLUNIFORM1IPROC, "glUniform1i");
    LOAD(uniform_matrix_4fv, PFNGLUNIFORMMATRIX4FVPROC, "glUniformMatrix4fv");
    LOAD(active_texture, PFNGLACTIVETEXTUREPROC, "glActiveTexture");
    LOAD(blend_equation, PFNGLBLENDEQUATIONPROC, "glBlendEquation");
    LOAD(blend_func_separate, PFNGLBLENDFUNCSEPARATEPROC, "glBlendFuncSeparate");
    LOAD(gen_framebuffers, PFNGLGENFRAMEBUFFERSPROC, "glGenFramebuffers");
    LOAD(bind_framebuffer, PFNGLBINDFRAMEBUFFERPROC, "glBindFramebuffer");
    LOAD(delete_framebuffers, PFNGLDELETEFRAMEBUFFERSPROC, "glDeleteFramebuffers");
    LOAD(framebuffer_texture_2d, PFNGLFRAMEBUFFERTEXTURE2DPROC, "glFramebufferTexture2D");
    LOAD(framebuffer_renderbuffer, PFNGLFRAMEBUFFERRENDERBUFFERPROC, "glFramebufferRenderbuffer");
    LOAD(check_framebuffer_status, PFNGLCHECKFRAMEBUFFERSTATUSPROC, "glCheckFramebufferStatus");
    LOAD(gen_renderbuffers, PFNGLGENRENDERBUFFERSPROC, "glGenRenderbuffers");
    LOAD(bind_renderbuffer, PFNGLBINDRENDERBUFFERPROC, "glBindRenderbuffer");
    LOAD(delete_renderbuffers, PFNGLDELETERENDERBUFFERSPROC, "glDeleteRenderbuffers");
    LOAD(renderbuffer_storage, PFNGLRENDERBUFFERSTORAGEPROC, "glRenderbufferStorage");
    LOAD(renderbuffer_storage_multisample, PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC,
        "glRenderbufferStorageMultisample");
    LOAD(blit_framebuffer, PFNGLBLITFRAMEBUFFERPROC, "glBlitFramebuffer");
    return true;
}

bool bongo_cat_gl_clear_errors(void) {
    for (unsigned attempt = 0; attempt < 16; ++attempt)
        if (glGetError() == GL_NO_ERROR) return true;
    return false;
}

static GLuint compile(BongoCatGL *gl, GLenum type, const char *source, BongoCatError *error) {
    GLuint shader = gl->create_shader(type);
    gl->shader_source(shader, 1, &source, NULL);
    gl->compile_shader(shader);
    GLint ok = GL_FALSE;
    gl->get_shader_iv(shader, GL_COMPILE_STATUS, &ok);
    if (ok) return shader;
    char message[512];
    gl->get_shader_log(shader, sizeof(message), NULL, message);
    bongo_cat_error_set(error, BONGO_CAT_ERROR_PLATFORM, "Shader compilation failed: %s", message);
    gl->delete_shader(shader);
    return 0;
}

unsigned int bongo_cat_gl_program(BongoCatGL *gl, const char *vertex, const char *fragment,
    BongoCatError *error) {
    GLuint vs = compile(gl, GL_VERTEX_SHADER, vertex, error);
    GLuint fs = compile(gl, GL_FRAGMENT_SHADER, fragment, error);
    if (!vs || !fs) return 0;
    GLuint program = gl->create_program();
    gl->attach_shader(program, vs);
    gl->attach_shader(program, fs);
    gl->link_program(program);
    gl->delete_shader(vs);
    gl->delete_shader(fs);
    GLint ok = GL_FALSE;
    gl->get_program_iv(program, GL_LINK_STATUS, &ok);
    if (ok) return program;
    char message[512];
    gl->get_program_log(program, sizeof(message), NULL, message);
    bongo_cat_error_set(error, BONGO_CAT_ERROR_PLATFORM, "Shader link failed: %s", message);
    gl->delete_program(program);
    return 0;
}

void bongo_cat_gl_upload_stream(BongoCatGL *gl, GLenum target, GLuint buffer,
    size_t *capacity, const void *data, size_t size) {
    if (!gl || !buffer || !data || !size) return;
    gl->bind_buffer(target, buffer);
    if (!capacity || *capacity < size) {
        gl->buffer_data(target, (GLsizeiptr)size, data, GL_STREAM_DRAW);
        if (capacity) *capacity = size;
        return;
    }
    void *mapped = gl->map_buffer_range(target, 0, (GLsizeiptr)size,
        GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_BUFFER_BIT);
    if (mapped) {
        memcpy(mapped, data, size);
        gl->unmap_buffer(target);
        return;
    }
    gl->buffer_data(target, (GLsizeiptr)*capacity, NULL, GL_STREAM_DRAW);
    gl->buffer_sub_data(target, 0, (GLsizeiptr)size, data);
}
