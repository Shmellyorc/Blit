#include "webgl_draw.h"
#include "blit_shader_vertex_glsl.h"
#include "blit_shader_fragment_glsl.h"

#include <GLES3/gl3.h>
#include <emscripten.h>
#include <emscripten/html5.h>
#include <stddef.h>
#include <stdlib.h>

// Emscripten's fullscreen restore looks up the canvas by bare ID internally.
EM_JS_DEPS(webgl_canvas_target, "$specialHTMLTargets")
EM_JS(void, register_fullscreen_canvas, (void), {
    const canvas = document.getElementById("blit-canvas");
    if (canvas) {
        specialHTMLTargets[canvas.id] = canvas;
    }
})

enum { VIEWPORT_UNIFORMS, FRAGMENT_UNIFORMS, UNIFORM_COUNT };

struct WebGlDraw {
    EMSCRIPTEN_WEBGL_CONTEXT_HANDLE context;
    GLuint program;
    GLuint array;
    GLuint vertex_buffer, index_buffer;
    GLuint uniform_buffers[UNIFORM_COUNT];
    GLuint samplers[2];
    GLuint white;
    uint8_t *upload;
    size_t upload_capacity;
    GLfloat orientation;
};

static GLuint build_shader(GLenum type, const unsigned char *code)
{
    GLuint shader = glCreateShader(type);
    const GLchar *source = (const GLchar *)code;
    // Emscripten 7.0.5 reads shader lengths as pointer-sized values in memory64.
    glShaderSource(shader, 1, &source, NULL);
    glCompileShader(shader);
    GLint compiled;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        GLchar message[512] = {0};
        glGetShaderInfoLog(shader, sizeof message, NULL, message);
        SDL_SetError("WebGL 2 shader compilation failed: %s", message);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

static GLuint build_program(void)
{
    GLuint vertex = build_shader(GL_VERTEX_SHADER, shader_vertex_glsl);
    if (!vertex) {
        return 0;
    }
    GLuint fragment = build_shader(GL_FRAGMENT_SHADER, shader_fragment_glsl);
    if (!fragment) {
        glDeleteShader(vertex);
        return 0;
    }
    GLuint program = glCreateProgram();
    glAttachShader(program, vertex);
    glAttachShader(program, fragment);
    glLinkProgram(program);
    glDeleteShader(vertex);
    glDeleteShader(fragment);
    GLint linked;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        GLchar message[512] = {0};
        glGetProgramInfoLog(program, sizeof message, NULL, message);
        SDL_SetError("WebGL 2 shader linking failed: %s", message);
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

static bool prepare_uniforms(WebGlDraw *draw)
{
    static const char *const block_names[UNIFORM_COUNT] = {"type_WebViewport", "type_ClipOptions"};
    static const GLsizeiptr sizes[UNIFORM_COUNT] = {4 * sizeof(GLfloat), (1 + GPU_EFFECT_VECTORS) * 4 * sizeof(GLfloat)};
    static const char *const sampler_names[GPU_DRAW_SAMPLERS] = {
        "texture0", "texture1", "texture2", "texture3", "clip_texture", "backdrop_texture",
    };
    glGenBuffers(UNIFORM_COUNT, draw->uniform_buffers);
    for (GLuint i = 0; i < UNIFORM_COUNT; ++i) {
        GLuint block = glGetUniformBlockIndex(draw->program, block_names[i]);
        if (block == GL_INVALID_INDEX) {
            return SDL_SetError("WebGL 2 shader lacks uniform block %s", block_names[i]);
        }
        glUniformBlockBinding(draw->program, block, i);
        glBindBuffer(GL_UNIFORM_BUFFER, draw->uniform_buffers[i]);
        glBufferData(GL_UNIFORM_BUFFER, sizes[i], NULL, GL_STREAM_DRAW);
        glBindBufferBase(GL_UNIFORM_BUFFER, i, draw->uniform_buffers[i]);
    }
    for (GLint i = 0; i < GPU_DRAW_SAMPLERS; ++i) {
        GLint binding = glGetUniformLocation(draw->program, sampler_names[i]);
        if (binding < 0) {
            return SDL_SetError("WebGL 2 shader lacks sampler %s", sampler_names[i]);
        }
        glUniform1i(binding, i);
    }
    return true;
}

static void prepare_vertices(WebGlDraw *draw)
{
    glGenVertexArrays(1, &draw->array);
    glGenBuffers(1, &draw->vertex_buffer);
    glBindVertexArray(draw->array);
    glBindBuffer(GL_ARRAY_BUFFER, draw->vertex_buffer);
    const GLsizei stride = sizeof(GpuVertex);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(GpuVertex, x));
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(GpuVertex, u));
    glVertexAttribPointer(2, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride, (void *)offsetof(GpuVertex, color));
    glVertexAttribIPointer(3, 1, GL_UNSIGNED_INT, stride, (void *)offsetof(GpuVertex, source));
    glVertexAttribPointer(4, 4, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(GpuVertex, bounds));
    glVertexAttribPointer(5, 1, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(GpuVertex, distance_smoothing));
    glVertexAttribPointer(6, 1, GL_FLOAT, GL_FALSE, stride, (void *)offsetof(GpuVertex, weight));
    for (GLuint i = 0; i < 7; ++i) {
        glEnableVertexAttribArray(i);
    }
}

WebGlDraw *webgl_create(void)
{
    WebGlDraw *draw = calloc(1, sizeof *draw);
    if (!draw) {
        SDL_OutOfMemory();
        return NULL;
    }
    EmscriptenWebGLContextAttributes options;
    emscripten_webgl_init_context_attributes(&options);
    options.majorVersion = 2;
    options.alpha = false;
    options.depth = false;
    options.stencil = false;
    options.antialias = false;
    register_fullscreen_canvas();
    draw->context = emscripten_webgl_create_context("#blit-canvas", &options);
    if (draw->context <= 0 ||
        emscripten_webgl_make_context_current(draw->context) != EMSCRIPTEN_RESULT_SUCCESS) {
        SDL_SetError("The browser could not open a WebGL 2 context.");
        webgl_destroy(draw);
        return NULL;
    }
    draw->program = build_program();
    if (!draw->program) {
        webgl_destroy(draw);
        return NULL;
    }
    glUseProgram(draw->program);
    if (!prepare_uniforms(draw)) {
        webgl_destroy(draw);
        return NULL;
    }
    prepare_vertices(draw);
    glGenSamplers(2, draw->samplers);
    for (size_t i = 0; i < 2; ++i) {
        GLint filter = i ? GL_LINEAR : GL_NEAREST;
        glSamplerParameteri(draw->samplers[i], GL_TEXTURE_MIN_FILTER, filter);
        glSamplerParameteri(draw->samplers[i], GL_TEXTURE_MAG_FILTER, filter);
        glSamplerParameteri(draw->samplers[i], GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glSamplerParameteri(draw->samplers[i], GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    }
    const uint8_t pixel[] = {255, 255, 255, 255};
    glGenTextures(1, &draw->white);
    glBindTexture(GL_TEXTURE_2D, draw->white);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1, 1, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixel);
    glDisable(GL_DITHER);
    if (glGetError() != GL_NO_ERROR) {
        SDL_SetError("The game could not initialize WebGL 2 resources.");
        webgl_destroy(draw);
        return NULL;
    }
    return draw;
}

void webgl_destroy(WebGlDraw *draw)
{
    if (!draw) {
        return;
    }
    if (draw->context > 0) {
        if (emscripten_webgl_get_current_context() == draw->context) {
            glDeleteTextures(1, &draw->white);
            glDeleteSamplers(2, draw->samplers);
            glDeleteBuffers(UNIFORM_COUNT, draw->uniform_buffers);
            glDeleteBuffers(1, &draw->vertex_buffer);
            glDeleteBuffers(1, &draw->index_buffer);
            glDeleteVertexArrays(1, &draw->array);
            glDeleteProgram(draw->program);
        }
        emscripten_webgl_destroy_context(draw->context);
    }
    free(draw->upload);
    free(draw);
}

bool webgl_context_alive(const WebGlDraw *draw)
{
    return !emscripten_is_webgl_context_lost(draw->context) || SDL_SetError("The browser lost the WebGL 2 context.");
}

bool webgl_texture_create(GpuTexture *texture, const SDL_GPUTextureCreateInfo *info)
{
    glGenTextures(1, &texture->gl_texture);
    glBindTexture(GL_TEXTURE_2D, texture->gl_texture);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, (GLsizei)info->width, (GLsizei)info->height);
    bool complete = true;
    if (info->usage & SDL_GPU_TEXTUREUSAGE_COLOR_TARGET) {
        glGenFramebuffers(1, &texture->gl_framebuffer);
        glBindFramebuffer(GL_FRAMEBUFFER, texture->gl_framebuffer);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, texture->gl_texture, 0);
        complete = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    }
    if (glGetError() != GL_NO_ERROR || !complete) {
        webgl_texture_destroy(texture);
        return SDL_SetError("WebGL 2 could not allocate a %ux%u texture", info->width, info->height);
    }
    return true;
}

void webgl_texture_destroy(GpuTexture *texture)
{
    glDeleteFramebuffers(1, &texture->gl_framebuffer);
    glDeleteTextures(1, &texture->gl_texture);
}

bool webgl_texture_upload(WebGlDraw *draw, GpuTexture *texture, ImageView image,
                          GpuUploadRegion region, Uint32 width, Uint32 height)
{
    size_t pitch = (size_t)width * 4;
    size_t length = pitch * height;
    if (draw->upload_capacity < length) {
        uint8_t *resized = realloc(draw->upload, length);
        if (!resized) {
            return SDL_OutOfMemory();
        }
        draw->upload = resized;
        draw->upload_capacity = length;
    }
    image_copy_premultiplied(draw->upload, pitch, image, region.padding, region.rotated);
    glBindTexture(GL_TEXTURE_2D, texture->gl_texture);
    glTexSubImage2D(GL_TEXTURE_2D, 0, region.x, region.y, (GLsizei)width, (GLsizei)height,
                    GL_RGBA, GL_UNSIGNED_BYTE, draw->upload);
    return true;
}

static void clear_bound(SDL_FColor color)
{
    glDisable(GL_SCISSOR_TEST);
    glClearColor(color.r, color.g, color.b, color.a);
    glClear(GL_COLOR_BUFFER_BIT);
}

void webgl_clear(const GpuTexture *texture, SDL_FColor color)
{
    glBindFramebuffer(GL_FRAMEBUFFER, texture->gl_framebuffer);
    clear_bound(color);
}

void webgl_copy(const GpuTexture *from, const GpuTexture *to, int x, int y, int width, int height)
{
    glBindFramebuffer(GL_READ_FRAMEBUFFER, from->gl_framebuffer);
    glBindTexture(GL_TEXTURE_2D, to->gl_texture);
    glCopyTexSubImage2D(GL_TEXTURE_2D, 0, x, y, x, y, width, height);
}

bool webgl_read(const GpuTexture *texture, int width, int height, uint8_t *pixels)
{
    glBindFramebuffer(GL_READ_FRAMEBUFFER, texture->gl_framebuffer);
    glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    return glGetError() == GL_NO_ERROR || SDL_SetError("WebGL 2 could not read canvas pixels.");
}

bool webgl_draw_triangles(WebGlDraw *draw, GpuTarget target, const GpuDrawSource *sources,
                          size_t source_count, bool presenting, const GpuComposition *composition,
                          const GpuMesh *mesh, const float *fragment_uniforms)
{
    glBindFramebuffer(GL_FRAMEBUFFER, target.texture ? target.texture->gl_framebuffer : 0);
    glViewport(0, 0, target.width, target.height);
    if (target.clear) {
        clear_bound(target.clear_color);
    }
    if (composition && composition->scissor) {
        SDL_Rect rect = *composition->scissor;
        glEnable(GL_SCISSOR_TEST);
        glScissor(rect.x, rect.y, rect.w, rect.h);
    } else {
        glDisable(GL_SCISSOR_TEST);
    }
    GpuBlend blend = composition ? composition->blend : BLEND_ALPHA;
    if (composition && composition->coverage) {
        glEnable(GL_BLEND);
        if (composition->coverage == COVERAGE_SUM) glBlendFunc(GL_ONE, GL_ONE);
        else glBlendFunc(GL_ZERO, GL_SRC_ALPHA);
    } else if (blend >= BLEND_REPLACE) {
        glDisable(GL_BLEND);
    } else {
        glEnable(GL_BLEND);
        GLenum source = blend == BLEND_ERASE ? GL_ZERO : GL_ONE;
        glBlendFuncSeparate(source, blend == BLEND_SCREEN ? GL_ONE_MINUS_SRC_COLOR : GL_ONE_MINUS_SRC_ALPHA,
                            source, GL_ONE_MINUS_SRC_ALPHA);
    }
    // Offscreen row zero lives at GL y=0, matching top-first image uploads and readback.
    GLfloat orientation = presenting ? 1.0f : -1.0f;
    if (draw->orientation != orientation) {
        const GLfloat viewport[4] = {orientation};
        glBindBuffer(GL_UNIFORM_BUFFER, draw->uniform_buffers[VIEWPORT_UNIFORMS]);
        glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof viewport, viewport);
        draw->orientation = orientation;
    }
    glBindBuffer(GL_UNIFORM_BUFFER, draw->uniform_buffers[FRAGMENT_UNIFORMS]);
    glBufferSubData(GL_UNIFORM_BUFFER, 0, (1 + GPU_EFFECT_VECTORS) * 4 * sizeof(GLfloat), fragment_uniforms);
    GpuDrawSource material[GPU_DRAW_SAMPLERS] = {0};
    for (size_t i = 0; i < source_count; ++i) {
        material[i] = sources[i];
    }
    if (composition) {
        material[GPU_DRAW_SOURCES].texture = composition->clip;
        material[GPU_DRAW_SOURCES + 1].texture = composition->backdrop;
    }
    for (GLuint i = 0; i < GPU_DRAW_SAMPLERS; ++i) {
        glActiveTexture(GL_TEXTURE0 + i);
        glBindTexture(GL_TEXTURE_2D, material[i].texture ? material[i].texture->gl_texture : draw->white);
        glBindSampler(i, draw->samplers[material[i].linear]);
    }
    glBindBuffer(GL_ARRAY_BUFFER, draw->vertex_buffer);
    glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)(mesh->count * sizeof *mesh->vertices), mesh->vertices, GL_STREAM_DRAW);
    if (mesh->index_count) {
        if (!draw->index_buffer) glGenBuffers(1, &draw->index_buffer);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, draw->index_buffer);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, (GLsizeiptr)(mesh->index_count * sizeof *mesh->indices),
                     mesh->indices, GL_STREAM_DRAW);
        glDrawElements(GL_TRIANGLES, (GLsizei)mesh->index_count, GL_UNSIGNED_SHORT, NULL);
    } else {
        glDrawArrays(GL_TRIANGLES, 0, (GLsizei)mesh->count);
    }
    return true;
}
