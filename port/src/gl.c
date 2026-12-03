#include "gl.h"

#include <SDL3/SDL_video.h>

#include "port.h"

/* Room for a shader's or program's error messages. */
#define INFO_LOG_SIZE 1024

GlFunctions gGl;

static SDL_FunctionPointer Gl_Find(const char *name) {
    SDL_FunctionPointer function = SDL_GL_GetProcAddress(name);

    if (function == NULL) {
        Port_Fatal("the OpenGL driver has no %s", name);
    }
    return function;
}

void Gl_Load(void) {
#define LOAD_OPENGL_FUNCTION(type, name) gGl.name = (type)Gl_Find("gl" #name);
    OPENGL_FUNCTIONS(LOAD_OPENGL_FUNCTION)
#undef LOAD_OPENGL_FUNCTION
}

static GLuint Gl_CompileShader(GLenum type, const char *source) {
    GLuint shader = gGl.CreateShader(type);
    GLint compiled;
    char log[INFO_LOG_SIZE];

    gGl.ShaderSource(shader, 1, &source, NULL);
    gGl.CompileShader(shader);
    gGl.GetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        gGl.GetShaderInfoLog(shader, sizeof(log), NULL, log);
        Port_Fatal("a shader doesn't compile:\n%s", log);
    }
    return shader;
}

/* Compiles a shader into a program. The program keeps what it needs: deleting the shader frees it along with it. */
static void Gl_AddShader(GLuint program, GLenum type, const char *source) {
    GLuint shader = Gl_CompileShader(type, source);

    gGl.AttachShader(program, shader);
    gGl.DeleteShader(shader);
}

GLuint Gl_CreateProgram(const char *vertex_source, const char *geometry_source, const char *fragment_source) {
    GLuint program = gGl.CreateProgram();
    GLint linked;
    char log[INFO_LOG_SIZE];

    Gl_AddShader(program, GL_VERTEX_SHADER, vertex_source);
    if (geometry_source != NULL) {
        Gl_AddShader(program, GL_GEOMETRY_SHADER, geometry_source);
    }
    Gl_AddShader(program, GL_FRAGMENT_SHADER, fragment_source);
    gGl.LinkProgram(program);
    gGl.GetProgramiv(program, GL_LINK_STATUS, &linked);
    if (!linked) {
        gGl.GetProgramInfoLog(program, sizeof(log), NULL, log);
        Port_Fatal("a shader program doesn't link:\n%s", log);
    }
    return program;
}

GLint Gl_UniformLocation(GLuint program, const char *name) {
    GLint location = gGl.GetUniformLocation(program, name);

    if (location < 0) {
        Port_Fatal("a shader program has no uniform %s", name);
    }
    return location;
}

GLint Gl_AttributeLocation(GLuint program, const char *name) {
    GLint location = gGl.GetAttribLocation(program, name);

    if (location < 0) {
        Port_Fatal("a shader program has no vertex input %s", name);
    }
    return location;
}

GLuint Gl_CreateTexture(GLsizei width, GLsizei height) {
    GLuint texture;

    gGl.GenTextures(1, &texture);
    gGl.BindTexture(GL_TEXTURE_2D, texture);
    gGl.TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    /* Without mipmaps, a texture is only complete, and can be read at all, with a filter that uses none. */
    gGl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    gGl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    gGl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    gGl.TexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    return texture;
}

/* Stops the port if the framebuffer bound can't be drawn into. */
static void Gl_CheckFramebuffer(GLsizei width, GLsizei height, GLsizei samples) {
    GLenum status = gGl.CheckFramebufferStatus(GL_FRAMEBUFFER);

    if (status != GL_FRAMEBUFFER_COMPLETE) {
        Port_Fatal("OpenGL can't draw into %dx%d pixels of %d samples (framebuffer status 0x%X)", width, height,
                   samples, status);
    }
}

GlFramebuffer Gl_CreateFramebuffer(GLsizei width, GLsizei height) {
    GlFramebuffer result = {0};

    result.texture = Gl_CreateTexture(width, height);
    gGl.GenFramebuffers(1, &result.framebuffer);
    gGl.BindFramebuffer(GL_FRAMEBUFFER, result.framebuffer);
    gGl.FramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, result.texture, 0);
    Gl_CheckFramebuffer(width, height, 1);
    return result;
}

GlFramebuffer Gl_CreateMultisampledFramebuffer(GLsizei width, GLsizei height, GLsizei samples) {
    GlFramebuffer result = {0};

    gGl.GenRenderbuffers(1, &result.renderbuffer);
    gGl.BindRenderbuffer(GL_RENDERBUFFER, result.renderbuffer);
    gGl.RenderbufferStorageMultisample(GL_RENDERBUFFER, samples, GL_RGBA8, width, height);
    gGl.GenFramebuffers(1, &result.framebuffer);
    gGl.BindFramebuffer(GL_FRAMEBUFFER, result.framebuffer);
    gGl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_RENDERBUFFER, result.renderbuffer);
    Gl_CheckFramebuffer(width, height, samples);
    return result;
}

/* A renderbuffer of no samples is one without multisampling. */
void Gl_AddDepthStencil(GlFramebuffer *framebuffer, GLsizei width, GLsizei height, GLsizei samples) {
    gGl.GenRenderbuffers(1, &framebuffer->depth_stencil);
    gGl.BindRenderbuffer(GL_RENDERBUFFER, framebuffer->depth_stencil);
    gGl.RenderbufferStorageMultisample(GL_RENDERBUFFER, samples > 1 ? samples : 0, GL_DEPTH24_STENCIL8, width,
                                       height);
    gGl.BindFramebuffer(GL_FRAMEBUFFER, framebuffer->framebuffer);
    gGl.FramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_RENDERBUFFER,
                                framebuffer->depth_stencil);
    Gl_CheckFramebuffer(width, height, samples);
}

/* OpenGL skips the name 0, so this deletes whichever of the texture and renderbuffers there are. */
void Gl_DeleteFramebuffer(const GlFramebuffer *framebuffer) {
    gGl.DeleteFramebuffers(1, &framebuffer->framebuffer);
    gGl.DeleteTextures(1, &framebuffer->texture);
    gGl.DeleteRenderbuffers(1, &framebuffer->renderbuffer);
    gGl.DeleteRenderbuffers(1, &framebuffer->depth_stencil);
}

void Gl_CheckForErrors(void) {
    GLenum error = gGl.GetError();

    if (error != GL_NO_ERROR) {
        Port_Fatal("OpenGL reports error 0x%X", error);
    }
}
