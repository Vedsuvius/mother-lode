#ifndef GL_H
#define GL_H

/* Every function is called through a pointer the driver gives: SDL's header gives their types, and no prototypes. */
#define SDL_OPENGL_1_NO_PROTOTYPES
#define SDL_OPENGL_1_FUNCTION_TYPEDEFS
#include <SDL3/SDL_opengl.h>

/*
 * The OpenGL functions the port calls, loaded from the driver once the
 * window has its context. They are called through gGl, as gGl.BindTexture
 * and so on, rather than by their usual names, which the system's OpenGL
 * library has too.
 */
#define OPENGL_FUNCTIONS(X)                                    \
    X(PFNGLATTACHSHADERPROC, AttachShader)                     \
    X(PFNGLBINDBUFFERPROC, BindBuffer)                         \
    X(PFNGLBINDFRAMEBUFFERPROC, BindFramebuffer)               \
    X(PFNGLBINDRENDERBUFFERPROC, BindRenderbuffer)             \
    X(PFNGLBINDTEXTUREPROC, BindTexture)                       \
    X(PFNGLBINDVERTEXARRAYPROC, BindVertexArray)               \
    X(PFNGLBLENDCOLORPROC, BlendColor)                         \
    X(PFNGLBLENDEQUATIONSEPARATEPROC, BlendEquationSeparate)   \
    X(PFNGLBLENDFUNCSEPARATEPROC, BlendFuncSeparate)           \
    X(PFNGLBLITFRAMEBUFFERPROC, BlitFramebuffer)               \
    X(PFNGLBUFFERDATAPROC, BufferData)                         \
    X(PFNGLCHECKFRAMEBUFFERSTATUSPROC, CheckFramebufferStatus) \
    X(PFNGLCLEARCOLORPROC, ClearColor)                         \
    X(PFNGLCLEARPROC, Clear)                                   \
    X(PFNGLCOLORMASKPROC, ColorMask)                           \
    X(PFNGLCOMPILESHADERPROC, CompileShader)                   \
    X(PFNGLCREATEPROGRAMPROC, CreateProgram)                   \
    X(PFNGLCREATESHADERPROC, CreateShader)                     \
    X(PFNGLDELETEFRAMEBUFFERSPROC, DeleteFramebuffers)         \
    X(PFNGLDELETERENDERBUFFERSPROC, DeleteRenderbuffers)       \
    X(PFNGLDELETESHADERPROC, DeleteShader)                     \
    X(PFNGLDELETETEXTURESPROC, DeleteTextures)                 \
    X(PFNGLDEPTHFUNCPROC, DepthFunc)                           \
    X(PFNGLDEPTHMASKPROC, DepthMask)                           \
    X(PFNGLDISABLEPROC, Disable)                               \
    X(PFNGLDRAWARRAYSPROC, DrawArrays)                         \
    X(PFNGLENABLEPROC, Enable)                                 \
    X(PFNGLENABLEVERTEXATTRIBARRAYPROC, EnableVertexAttribArray) \
    X(PFNGLFRAMEBUFFERRENDERBUFFERPROC, FramebufferRenderbuffer) \
    X(PFNGLFRAMEBUFFERTEXTURE2DPROC, FramebufferTexture2D)     \
    X(PFNGLGENBUFFERSPROC, GenBuffers)                         \
    X(PFNGLGENFRAMEBUFFERSPROC, GenFramebuffers)               \
    X(PFNGLGENRENDERBUFFERSPROC, GenRenderbuffers)             \
    X(PFNGLGENTEXTURESPROC, GenTextures)                       \
    X(PFNGLGENVERTEXARRAYSPROC, GenVertexArrays)               \
    X(PFNGLGETATTRIBLOCATIONPROC, GetAttribLocation)           \
    X(PFNGLGETERRORPROC, GetError)                             \
    X(PFNGLGETINTEGERVPROC, GetIntegerv)                       \
    X(PFNGLGETPROGRAMINFOLOGPROC, GetProgramInfoLog)           \
    X(PFNGLGETPROGRAMIVPROC, GetProgramiv)                     \
    X(PFNGLGETSHADERINFOLOGPROC, GetShaderInfoLog)             \
    X(PFNGLGETSHADERIVPROC, GetShaderiv)                       \
    X(PFNGLGETUNIFORMLOCATIONPROC, GetUniformLocation)         \
    X(PFNGLLINKPROGRAMPROC, LinkProgram)                       \
    X(PFNGLMINSAMPLESHADINGPROC, MinSampleShading)             \
    X(PFNGLPIXELSTOREIPROC, PixelStorei)                       \
    X(PFNGLREADPIXELSPROC, ReadPixels)                         \
    X(PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC, RenderbufferStorageMultisample) \
    X(PFNGLSCISSORPROC, Scissor)                               \
    X(PFNGLSHADERSOURCEPROC, ShaderSource)                     \
    X(PFNGLSTENCILFUNCPROC, StencilFunc)                       \
    X(PFNGLSTENCILOPPROC, StencilOp)                           \
    X(PFNGLTEXIMAGE2DPROC, TexImage2D)                         \
    X(PFNGLTEXPARAMETERIPROC, TexParameteri)                   \
    X(PFNGLTEXSUBIMAGE2DPROC, TexSubImage2D)                   \
    X(PFNGLUNIFORM1FPROC, Uniform1f)                           \
    X(PFNGLUNIFORM1IPROC, Uniform1i)                           \
    X(PFNGLUNIFORM1IVPROC, Uniform1iv)                         \
    X(PFNGLUNIFORM2IPROC, Uniform2i)                           \
    X(PFNGLUNIFORM3FVPROC, Uniform3fv)                         \
    X(PFNGLUNIFORMMATRIX3FVPROC, UniformMatrix3fv)             \
    X(PFNGLUSEPROGRAMPROC, UseProgram)                         \
    X(PFNGLVERTEXATTRIBIPOINTERPROC, VertexAttribIPointer)     \
    X(PFNGLVERTEXATTRIBPOINTERPROC, VertexAttribPointer)       \
    X(PFNGLVIEWPORTPROC, Viewport)

#define DECLARE_OPENGL_FUNCTION(type, name) type name;
typedef struct GlFunctions {
    OPENGL_FUNCTIONS(DECLARE_OPENGL_FUNCTION)
} GlFunctions;
#undef DECLARE_OPENGL_FUNCTION

extern GlFunctions gGl;

/* A line of GLSL that #defines a C macro to the same value, for shaders to share the C code's constants. */
#define GLSL_DEFINE(name) "#define " #name " " GLSL_EXPANDED_STRING(name) "\n"
#define GLSL_EXPANDED_STRING(macro) GLSL_STRING(macro)
#define GLSL_STRING(text) #text

/* Loads the functions from the context current on this thread. */
void Gl_Load(void);

/*
 * Compiles and links a program from its vertex and fragment shaders' GLSL,
 * with a geometry shader between them if `geometry_source` isn't NULL. Any
 * error stops the port.
 */
GLuint Gl_CreateProgram(const char *vertex_source, const char *geometry_source, const char *fragment_source);

/* The location of a program's uniform or vertex input; one the program doesn't use stops the port. */
GLint Gl_UniformLocation(GLuint program, const char *name);
GLint Gl_AttributeLocation(GLuint program, const char *name);

/*
 * A texture of 8-bit red, green, blue and alpha. Sampling it filters
 * linearly, for showing the picture; texelFetch and blits read it exactly.
 */
GLuint Gl_CreateTexture(GLsizei width, GLsizei height);

/* A framebuffer and what it draws into: a texture, or a multisampled renderbuffer, which can't be read as one. */
typedef struct GlFramebuffer {
    GLuint framebuffer;
    GLuint texture;       /* 0 if multisampled */
    GLuint renderbuffer;  /* 0 if not */
    GLuint depth_stencil; /* a renderbuffer of a depth and a stencil value for each sample, or 0 */
} GlFramebuffer;

GlFramebuffer Gl_CreateFramebuffer(GLsizei width, GLsizei height);

/*
 * A framebuffer that keeps `samples` samples of each pixel, at as many
 * points in it, for multisample anti-aliasing. Blitting from it into a
 * framebuffer of one sample at the same size averages them; nothing can be
 * blitted into it.
 */
GlFramebuffer Gl_CreateMultisampledFramebuffer(GLsizei width, GLsizei height, GLsizei samples);

/*
 * Gives a framebuffer, of that size and with that many samples of each
 * pixel (1 if it isn't multisampled), a 24-bit depth and an 8-bit stencil
 * value for each sample.
 */
void Gl_AddDepthStencil(GlFramebuffer *framebuffer, GLsizei width, GLsizei height, GLsizei samples);

void Gl_DeleteFramebuffer(const GlFramebuffer *framebuffer);

/*
 * Stops the port if OpenGL has reported an error since this was last
 * called: every one is the port's mistake. It waits for the driver to catch
 * up with everything it has been given, which, with vsync, can be until the
 * monitor's next refresh, so it is called once OpenGL is set up, not as
 * the game runs.
 */
void Gl_CheckForErrors(void);

#endif /* GL_H */
