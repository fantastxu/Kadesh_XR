/*=============================================================================
    Name    : rlayer.c
    Purpose : Render layer (phase 3B): shaders, matrices and stereo drawing for our own
              hot-path renderers. See rlayer.h.
=============================================================================*/

#include "rlayer.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <SDL2/SDL.h>
#if defined(HW_USE_GL4ES)
#include <dlfcn.h>
#endif

#include "render.h"
#ifdef HW_ENABLE_XR
#include "xr.h"
#endif

unsigned int rlNewRendererCfg = 1;

#if defined(HW_ENABLE_GLES)

// GLES 1.1 route: no shaders
int rlStartup(void) { return 0; }
void rlShutdown(void) {}
int rlAvailable(void) { return 0; }
int rlEnabled(void) { return 0; }
int rlGeneration(void) { return 0; }
rlGlslDialect rlDialect(void) { return RL_GLSL_ES100; }
GLuint rlProgramBuild(const char *name, const char *vs, const char *fs, const char *const *a, int n) { return 0; }
void rlProgramDelete(GLuint program) {}
GLint rlUniform(GLuint program, const char *name) { return -1; }
void rlUseProgram(GLuint program) {}
void rlUniform1i(GLint location, GLint v) {}
void rlUniform1f(GLint location, GLfloat v) {}
void rlUniform3fv(GLint location, GLsizei count, const GLfloat *v) {}
void rlUniform4fv(GLint location, GLsizei count, const GLfloat *v) {}
void rlUniformMatrix4fv(GLint location, const GLfloat *m) {}
void rlVertexAttribPointer(GLuint i, GLint s, GLenum t, GLboolean n, GLsizei st, const void *o) {}
void rlEnableVertexAttribArray(GLuint index) {}
void rlDisableVertexAttribArray(GLuint index) {}
void rlCurrentMatrices(GLfloat modelview[16], GLfloat projection[16]) {}
void rlMatMul(const GLfloat *a, const GLfloat *b, GLfloat *out) {}
void rlStereoBegin(rlStereo *st, const GLfloat mv[16], const GLfloat p[16]) {}
void rlStereoRightOverride(const GLfloat *right) {}
void rlStereoDrawArrays(rlStereo *st, GLint uMVP, GLenum mode, GLint first, GLsizei count) {}
void rlStereoEnd(rlStereo *st) {}

#endif

/*-----------------------------------------------------------------------------
    Stage C: native drawing (gl4es builds; elsewhere not available)
-----------------------------------------------------------------------------*/
#if !defined(HW_USE_GL4ES)

rlNativeGL rlN;
int rlNativeAvailable(void) { return 0; }
int rlNativeStereoOneDraw(void) { return 0; }
GLuint rlNativeProgramBuild(const char *name, const char *vs, const char *fs, const char *const *a, int n) { return 0; }
GLint rlNativeUniform(GLuint program, const char *name) { return -1; }
void rlNativeBegin(void) {}
int rlNativeTextures(void) { return 0; }
void rlNativeEnd(void) {}
void rlNativeStereoBegin(rlNativeStereo *ns, const GLfloat mv[16], const GLfloat p[16], const rlNativeStereoUniforms *u) {}
int rlNativeStereoEyes(const rlNativeStereo *ns) { return 1; }
void rlNativeStereoDrawArrays(rlNativeStereo *ns, GLenum mode, GLint first, GLsizei count) {}
void rlNativeStereoDrawArraysInstanced(rlNativeStereo *ns, GLenum mode, GLint first, GLsizei count, GLsizei objects) {}
void rlNativeStereoEnd(rlNativeStereo *ns) {}

#endif

#if !defined(HW_ENABLE_GLES)

/*-----------------------------------------------------------------------------
    GL 2.0 entry points. gl4es exports them (GL_GLEXT_PROTOTYPES in glinc.h); on the
    desktop they are loaded through SDL, like render.c does for the buffer functions.
-----------------------------------------------------------------------------*/
#if defined(HW_USE_GL4ES)

#define RL_LOAD_ALL() 1
#define p_glCreateShader            glCreateShader
#define p_glShaderSource            glShaderSource
#define p_glCompileShader           glCompileShader
#define p_glGetShaderiv             glGetShaderiv
#define p_glGetShaderInfoLog        glGetShaderInfoLog
#define p_glDeleteShader            glDeleteShader
#define p_glCreateProgram           glCreateProgram
#define p_glAttachShader            glAttachShader
#define p_glBindAttribLocation      glBindAttribLocation
#define p_glLinkProgram             glLinkProgram
#define p_glGetProgramiv            glGetProgramiv
#define p_glGetProgramInfoLog       glGetProgramInfoLog
#define p_glDeleteProgram           glDeleteProgram
#define p_glUseProgram              glUseProgram
#define p_glGetUniformLocation      glGetUniformLocation
#define p_glUniform1i               glUniform1i
#define p_glUniform1f               glUniform1f
#define p_glUniform3fv              glUniform3fv
#define p_glUniform4fv              glUniform4fv
#define p_glUniformMatrix4fv        glUniformMatrix4fv
#define p_glVertexAttribPointer     glVertexAttribPointer
#define p_glEnableVertexAttribArray glEnableVertexAttribArray
#define p_glDisableVertexAttribArray glDisableVertexAttribArray

#else

#define RL_GL_FUNCTIONS(X) \
    X(PFNGLCREATESHADERPROC, glCreateShader) \
    X(PFNGLSHADERSOURCEPROC, glShaderSource) \
    X(PFNGLCOMPILESHADERPROC, glCompileShader) \
    X(PFNGLGETSHADERIVPROC, glGetShaderiv) \
    X(PFNGLGETSHADERINFOLOGPROC, glGetShaderInfoLog) \
    X(PFNGLDELETESHADERPROC, glDeleteShader) \
    X(PFNGLCREATEPROGRAMPROC, glCreateProgram) \
    X(PFNGLATTACHSHADERPROC, glAttachShader) \
    X(PFNGLBINDATTRIBLOCATIONPROC, glBindAttribLocation) \
    X(PFNGLLINKPROGRAMPROC, glLinkProgram) \
    X(PFNGLGETPROGRAMIVPROC, glGetProgramiv) \
    X(PFNGLGETPROGRAMINFOLOGPROC, glGetProgramInfoLog) \
    X(PFNGLDELETEPROGRAMPROC, glDeleteProgram) \
    X(PFNGLUSEPROGRAMPROC, glUseProgram) \
    X(PFNGLGETUNIFORMLOCATIONPROC, glGetUniformLocation) \
    X(PFNGLUNIFORM1IPROC, glUniform1i) \
    X(PFNGLUNIFORM1FPROC, glUniform1f) \
    X(PFNGLUNIFORM3FVPROC, glUniform3fv) \
    X(PFNGLUNIFORM4FVPROC, glUniform4fv) \
    X(PFNGLUNIFORMMATRIX4FVPROC, glUniformMatrix4fv) \
    X(PFNGLVERTEXATTRIBPOINTERPROC, glVertexAttribPointer) \
    X(PFNGLENABLEVERTEXATTRIBARRAYPROC, glEnableVertexAttribArray) \
    X(PFNGLDISABLEVERTEXATTRIBARRAYPROC, glDisableVertexAttribArray)

#define RL_DECLARE(type, name) static type p_##name;
RL_GL_FUNCTIONS(RL_DECLARE)

static int RL_LOAD_ALL(void)
{
    int ok = 1;
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wpedantic"
#endif
#define RL_LOAD(type, name) \
    p_##name = (type)SDL_GL_GetProcAddress(#name); \
    if (p_##name == NULL) { printf("rl: missing GL function %s\n", #name); ok = 0; }
    RL_GL_FUNCTIONS(RL_LOAD)
#if defined(__GNUC__) || defined(__clang__)
#pragma GCC diagnostic pop
#endif
    return ok;
}

#endif

static int rlReady = 0;
static int rlGen = 0;

int rlGeneration(void)
{
    return rlGen;
}

int rlAvailable(void)
{
    return rlReady;
}

int rlEnabled(void)
{
#ifdef HW_ENABLE_XR
    return rlReady && xrNewRenderer();
#else
    return rlReady && rlNewRendererCfg;
#endif
}

#if defined(HW_USE_GL4ES)
void rlGl4esSitesLog(double frames);
#endif

int rlStartup(void)
{
#if defined(HW_USE_GL4ES)
    rlGl4esSitesLog(0.0);       // (reads debug.hw.glsites)
#endif
    if (rlReady)
    {
        return 1;
    }
    if (!RL_LOAD_ALL())
    {
        printf("rl: render layer not available\n");
        return 0;
    }
    rlReady = 1;
    rlGen++;
    printf("rl: render layer ready (GLSL dialect %d)\n", (int)rlDialect());
    return 1;
}

void rlShutdown(void)
{
    rlReady = 0;
}

/*-----------------------------------------------------------------------------
    Shaders
-----------------------------------------------------------------------------*/
rlGlslDialect rlDialect(void)
{
    return RL_GLSL_120;     // stage B: desktop GL 2.1, or gl4es (which rewrites the header)
}

static const char *rlHeader(rlGlslDialect dialect, int vertex)
{
    switch (dialect)
    {
        case RL_GLSL_ES100:
            return vertex ? "#version 100\n"
                          : "#version 100\nprecision mediump float;\n";
        case RL_GLSL_ES300:
            return vertex ? "#version 300 es\n#define attribute in\n#define varying out\n"
                          : "#version 300 es\nprecision mediump float;\n#define varying in\n"
                            "#define texture2D texture\n#define gl_FragColor rlFragColor\n"
                            "out vec4 rlFragColor;\n";
        case RL_GLSL_120:
        default:
            return "#version 120\n";
    }
}

static GLuint rlCompile(const char *name, GLenum type, const char *source)
{
    const char *parts[2];
    GLint ok = 0;
    GLuint shader = p_glCreateShader(type);
    if (shader == 0)
    {
        printf("rl: %s: glCreateShader failed\n", name);
        return 0;
    }
    parts[0] = rlHeader(rlDialect(), type == GL_VERTEX_SHADER);
    parts[1] = source;
    p_glShaderSource(shader, 2, parts, NULL);
    p_glCompileShader(shader);
    p_glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[2048];
        log[0] = 0;
        p_glGetShaderInfoLog(shader, sizeof(log), NULL, log);
        printf("rl: %s: %s shader failed to compile:\n%s\n", name,
               type == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
        p_glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint rlProgramBuild(const char *name, const char *vertexSource, const char *fragmentSource,
                      const char *const *attribs, int attribCount)
{
    GLuint vs, fs, program;
    GLint ok = 0;
    int i;

    if (!rlReady)
    {
        return 0;
    }
    vs = rlCompile(name, GL_VERTEX_SHADER, vertexSource);
    fs = vs ? rlCompile(name, GL_FRAGMENT_SHADER, fragmentSource) : 0;
    if (!vs || !fs)
    {
        if (vs) p_glDeleteShader(vs);
        return 0;
    }
    program = p_glCreateProgram();
    p_glAttachShader(program, vs);
    p_glAttachShader(program, fs);
    for (i = 0; i < attribCount; i++)
    {
        if (attribs[i] != NULL && attribs[i][0] != 0)
        {
            p_glBindAttribLocation(program, (GLuint)i, attribs[i]);
        }
    }
    p_glLinkProgram(program);
    p_glDeleteShader(vs);       // (kept alive by the program)
    p_glDeleteShader(fs);
    p_glGetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        char log[2048];
        log[0] = 0;
        p_glGetProgramInfoLog(program, sizeof(log), NULL, log);
        printf("rl: %s: program failed to link:\n%s\n", name, log);
        p_glDeleteProgram(program);
        return 0;
    }
    printf("rl: built program %s\n", name);
    return program;
}

void rlProgramDelete(GLuint program)
{
    if (program) p_glDeleteProgram(program);
}

GLint rlUniform(GLuint program, const char *name)
{
    GLint location = p_glGetUniformLocation(program, name);
    if (location < 0)
    {
        printf("rl: uniform %s not found\n", name);
    }
    return location;
}

#if defined(HW_USE_GL4ES)
void gl4es_xrFlushPending(void);    // gl4es patch (scripts/patches/gl4es-xr-stereo.patch)
extern void (*gl4es_xrBeforeDraw)(void);    // gl4es patch: set while the render layer has draws queued
#endif

void rlUseProgram(GLuint program)
{
#if defined(HW_USE_GL4ES)
    // gl4es batches glBegin/glEnd runs and draws them at the next call that flushes; its
    // glUseProgram doesn't, so a pending batch would be drawn with our program
    if (gl4es_xrBeforeDraw) gl4es_xrBeforeDraw();
    gl4es_xrFlushPending();
#endif
    p_glUseProgram(program);
}
void rlUniform1i(GLint location, GLint v) { p_glUniform1i(location, v); }
void rlUniform1f(GLint location, GLfloat v) { p_glUniform1f(location, v); }
void rlUniform3fv(GLint location, GLsizei count, const GLfloat *v) { p_glUniform3fv(location, count, v); }
void rlUniform4fv(GLint location, GLsizei count, const GLfloat *v) { p_glUniform4fv(location, count, v); }
void rlUniformMatrix4fv(GLint location, const GLfloat *m) { p_glUniformMatrix4fv(location, 1, GL_FALSE, m); }
void rlVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized,
                           GLsizei stride, const void *offset)
{
    p_glVertexAttribPointer(index, size, type, normalized, stride, offset);
}
void rlEnableVertexAttribArray(GLuint index) { p_glEnableVertexAttribArray(index); }
void rlDisableVertexAttribArray(GLuint index) { p_glDisableVertexAttribArray(index); }

/*-----------------------------------------------------------------------------
    Matrices
-----------------------------------------------------------------------------*/
void rlCurrentMatrices(GLfloat modelview[16], GLfloat projection[16])
{
    glGetFloatv(GL_MODELVIEW_MATRIX, modelview);
    glGetFloatv(GL_PROJECTION_MATRIX, projection);
}

void rlMatMul(const GLfloat *a, const GLfloat *b, GLfloat *out)
{
    GLfloat r[16];
    int i, j, k;
    for (j = 0; j < 4; j++)
    {
        for (i = 0; i < 4; i++)
        {
            GLfloat sum = 0.0f;
            for (k = 0; k < 4; k++)
            {
                sum += a[k * 4 + i] * b[j * 4 + k];
            }
            r[j * 4 + i] = sum;
        }
    }
    memcpy(out, r, sizeof(r));
}

/*-----------------------------------------------------------------------------
    Stereo
-----------------------------------------------------------------------------*/
static const GLfloat *rlStereoRight;

void rlStereoRightOverride(const GLfloat *right)
{
    rlStereoRight = right;
}

void rlStereoBegin(rlStereo *st, const GLfloat modelview[16], const GLfloat projection[16])
{
    st->twoEyes = 0;
    rlMatMul(projection, modelview, st->mvp[0]);
#ifdef HW_ENABLE_XR
    {
        GLfloat right[16];
        sdword offset;
        if (rndXrStereoRight(projection, right, &offset))
        {
            if (rlStereoRight != NULL)
            {
                memcpy(right, rlStereoRight, sizeof(right));
            }
            st->twoEyes = 1;
            st->offsetX = offset;
            rlMatMul(right, modelview, st->mvp[1]);
            glGetIntegerv(GL_VIEWPORT, st->viewport);
            rndXrStereoSuspend(TRUE);
        }
    }
#endif
}

void rlStereoDrawArrays(rlStereo *st, GLint uMVP, GLenum mode, GLint first, GLsizei count)
{
    rlUniformMatrix4fv(uMVP, st->mvp[0]);
    glDrawArrays(mode, first, count);
    if (st->twoEyes)
    {
        glViewport(st->viewport[0] + st->offsetX, st->viewport[1], st->viewport[2], st->viewport[3]);
        rlUniformMatrix4fv(uMVP, st->mvp[1]);
        glDrawArrays(mode, first, count);
        glViewport(st->viewport[0], st->viewport[1], st->viewport[2], st->viewport[3]);
    }
}

void rlStereoEnd(rlStereo *st)
{
#ifdef HW_ENABLE_XR
    if (st->twoEyes)
    {
        rndXrStereoSuspend(FALSE);
    }
#endif
    st->twoEyes = 0;
}

/*-----------------------------------------------------------------------------
    Stage C: native drawing
-----------------------------------------------------------------------------*/
#if defined(HW_USE_GL4ES)

#ifndef GL_CLIP_DISTANCE0_EXT
#define GL_CLIP_DISTANCE0_EXT 0x3000
#define GL_CLIP_DISTANCE1_EXT 0x3001
#endif

// gl4es patch (scripts/patches/gl4es-xr-stereo.patch)
int gl4es_xrNativeTextures(void);
void gl4es_xrNativeEnd(void);

rlNativeGL rlN;
static int rlNativeLoaded = -1;     // -1 not tried
static int rlNativeClip;

// shader building, only here
static struct
{
    GLuint (*CreateShader)(GLenum);
    void (*ShaderSource)(GLuint, GLsizei, const GLchar *const *, const GLint *);
    void (*CompileShader)(GLuint);
    void (*GetShaderiv)(GLuint, GLenum, GLint *);
    void (*GetShaderInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
    void (*DeleteShader)(GLuint);
    GLuint (*CreateProgram)(void);
    void (*AttachShader)(GLuint, GLuint);
    void (*BindAttribLocation)(GLuint, GLuint, const GLchar *);
    void (*LinkProgram)(GLuint);
    void (*GetProgramiv)(GLuint, GLenum, GLint *);
    void (*GetProgramInfoLog)(GLuint, GLsizei, GLsizei *, GLchar *);
    void (*DeleteProgram)(GLuint);
    GLint (*GetUniformLocation)(GLuint, const GLchar *);
    const GLubyte *(*GetString)(GLenum);
}
rlNS;

int rlNativeAvailable(void)
{
    void *lib;
    int ok = 1;
    if (rlNativeLoaded >= 0)
    {
        return rlNativeLoaded;
    }
    rlNativeLoaded = 0;
    lib = dlopen("libGLESv2.so", RTLD_NOW | RTLD_LOCAL);
    if (lib == NULL)
    {
        printf("rl: native: dlopen libGLESv2.so failed: %s\n", dlerror());
        return 0;
    }
#define RL_NLOAD(table, field) \
    *(void **)&table.field = dlsym(lib, "gl" #field); \
    if (table.field == NULL) { printf("rl: native: missing gl%s\n", #field); ok = 0; }
    RL_NLOAD(rlN, UseProgram) RL_NLOAD(rlN, GenBuffers) RL_NLOAD(rlN, DeleteBuffers)
    RL_NLOAD(rlN, BindBuffer) RL_NLOAD(rlN, BufferData) RL_NLOAD(rlN, BufferSubData) RL_NLOAD(rlN, GenVertexArrays)
    RL_NLOAD(rlN, DeleteVertexArrays) RL_NLOAD(rlN, BindVertexArray)
    RL_NLOAD(rlN, VertexAttribPointer) RL_NLOAD(rlN, EnableVertexAttribArray)
    RL_NLOAD(rlN, VertexAttribDivisor)
    RL_NLOAD(rlN, Uniform1i) RL_NLOAD(rlN, Uniform1f) RL_NLOAD(rlN, Uniform1fv) RL_NLOAD(rlN, Uniform2fv)
    RL_NLOAD(rlN, Uniform3fv) RL_NLOAD(rlN, Uniform4fv) RL_NLOAD(rlN, UniformMatrix3fv) RL_NLOAD(rlN, UniformMatrix4fv)
    RL_NLOAD(rlN, DrawArrays) RL_NLOAD(rlN, DrawArraysInstanced) RL_NLOAD(rlN, Viewport)
    RL_NLOAD(rlN, Enable) RL_NLOAD(rlN, Disable) RL_NLOAD(rlN, GetIntegerv)
    RL_NLOAD(rlNS, CreateShader) RL_NLOAD(rlNS, ShaderSource) RL_NLOAD(rlNS, CompileShader)
    RL_NLOAD(rlNS, GetShaderiv) RL_NLOAD(rlNS, GetShaderInfoLog) RL_NLOAD(rlNS, DeleteShader)
    RL_NLOAD(rlNS, CreateProgram) RL_NLOAD(rlNS, AttachShader) RL_NLOAD(rlNS, BindAttribLocation)
    RL_NLOAD(rlNS, LinkProgram) RL_NLOAD(rlNS, GetProgramiv) RL_NLOAD(rlNS, GetProgramInfoLog)
    RL_NLOAD(rlNS, DeleteProgram) RL_NLOAD(rlNS, GetUniformLocation) RL_NLOAD(rlNS, GetString)
#undef RL_NLOAD
    if (!ok)
    {
        return 0;
    }
    {
        const char *ext = (const char *)rlNS.GetString(GL_EXTENSIONS);
        rlNativeClip = ext != NULL && strstr(ext, "GL_EXT_clip_cull_distance") != NULL;
    }
    rlNativeLoaded = 1;
    printf("rl: native drawing available (both eyes in one draw: %s)\n", rlNativeClip ? "yes" : "no");
    return 1;
}

int rlNativeStereoOneDraw(void)
{
    return rlNativeAvailable() && rlNativeClip;
}

static GLuint rlNativeCompile(const char *name, GLenum type, const char *source)
{
    static const char vertexHeader[] =
        "#version 300 es\n#define attribute in\n#define varying out\n";
    static const char vertexHeaderClip[] =
        "#version 300 es\n#extension GL_EXT_clip_cull_distance : require\n#define RL_CLIP 1\n"
        "#define attribute in\n#define varying out\n";
    static const char fragmentHeader[] =
        "#version 300 es\nprecision mediump float;\n#define varying in\n"
        "#define texture2D texture\n#define gl_FragColor rlFragColor\nout vec4 rlFragColor;\n";
    const char *parts[2];
    GLint ok = 0;
    GLuint shader = rlNS.CreateShader(type);
    if (shader == 0)
    {
        printf("rl: %s: native glCreateShader failed\n", name);
        return 0;
    }
    parts[0] = type == GL_VERTEX_SHADER ? (rlNativeClip ? vertexHeaderClip : vertexHeader) : fragmentHeader;
    parts[1] = source;
    rlNS.ShaderSource(shader, 2, parts, NULL);
    rlNS.CompileShader(shader);
    rlNS.GetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok)
    {
        char log[2048];
        log[0] = 0;
        rlNS.GetShaderInfoLog(shader, sizeof(log), NULL, log);
        printf("rl: %s: native %s shader failed to compile:\n%s\n", name,
               type == GL_VERTEX_SHADER ? "vertex" : "fragment", log);
        rlNS.DeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint rlNativeProgramBuild(const char *name, const char *vertexSource, const char *fragmentSource,
                            const char *const *attribs, int attribCount)
{
    GLuint vs, fs, program;
    GLint ok = 0;
    int i;

    if (!rlNativeAvailable())
    {
        return 0;
    }
    vs = rlNativeCompile(name, GL_VERTEX_SHADER, vertexSource);
    fs = vs ? rlNativeCompile(name, GL_FRAGMENT_SHADER, fragmentSource) : 0;
    if (!vs || !fs)
    {
        if (vs) rlNS.DeleteShader(vs);
        return 0;
    }
    program = rlNS.CreateProgram();
    rlNS.AttachShader(program, vs);
    rlNS.AttachShader(program, fs);
    for (i = 0; i < attribCount; i++)
    {
        if (attribs[i] != NULL && attribs[i][0] != 0)
        {
            rlNS.BindAttribLocation(program, (GLuint)i, attribs[i]);
        }
    }
    rlNS.LinkProgram(program);
    rlNS.DeleteShader(vs);
    rlNS.DeleteShader(fs);
    rlNS.GetProgramiv(program, GL_LINK_STATUS, &ok);
    if (!ok)
    {
        char log[2048];
        log[0] = 0;
        rlNS.GetProgramInfoLog(program, sizeof(log), NULL, log);
        printf("rl: %s: native program failed to link:\n%s\n", name, log);
        rlNS.DeleteProgram(program);
        return 0;
    }
    printf("rl: built native program %s\n", name);
    return program;
}

GLint rlNativeUniform(GLuint program, const char *name)
{
    GLint location = rlNS.GetUniformLocation(program, name);
    if (location < 0)
    {
        printf("rl: native uniform %s not found\n", name);
    }
    return location;
}

void rlNativeBegin(void)
{
    if (gl4es_xrBeforeDraw)
    {   // queued render layer draws (particles) come first
        gl4es_xrBeforeDraw();
    }
    gl4es_xrFlushPending();
}

int rlNativeTextures(void)
{
    return gl4es_xrNativeTextures();
}

void rlNativeEnd(void)
{
    rlN.BindVertexArray(0);
    gl4es_xrNativeEnd();
}

void rlNativeStereoBegin(rlNativeStereo *ns, const GLfloat modelview[16], const GLfloat projection[16],
                         const rlNativeStereoUniforms *u)
{
    rlStereo *st = &ns->st;
    rlStereoBegin(st, modelview, projection);
    ns->uEyeBase = u->eyeBase;
    ns->oneDraw = st->twoEyes && rlNativeClip;
    ns->eye[0][0] = 1.0f; ns->eye[0][1] = 0.0f;
    ns->eye[1][0] = 1.0f; ns->eye[1][1] = 0.0f;
    if (!st->twoEyes)
    {
        memcpy(st->mvp[1], st->mvp[0], sizeof(st->mvp[0]));
    }
    else if (ns->oneDraw)
    {   // a viewport over both eyes; eye e's NDC x maps into its own part:
        // x' = x * w / W + ((w + 2 e offset) / W - 1)
        GLfloat w = (GLfloat)st->viewport[2], W = (GLfloat)(st->offsetX + st->viewport[2]);
        ns->eye[0][0] = ns->eye[1][0] = w / W;
        ns->eye[0][1] = w / W - 1.0f;
        ns->eye[1][1] = (w + 2.0f * (GLfloat)st->offsetX) / W - 1.0f;
        rlN.Viewport(st->viewport[0], st->viewport[1], st->offsetX + st->viewport[2], st->viewport[3]);
        rlN.Enable(GL_CLIP_DISTANCE0_EXT);
        rlN.Enable(GL_CLIP_DISTANCE1_EXT);
    }
    rlN.UniformMatrix4fv(u->mvp, 2, GL_FALSE, st->mvp[0]);
    rlN.Uniform2fv(u->eye, 2, ns->eye[0]);
    rlN.Uniform1i(u->eyeBase, 0);
    rlN.Uniform1i(u->eyeCount, ns->oneDraw ? 2 : 1);
}

int rlNativeStereoEyes(const rlNativeStereo *ns)
{
    return ns->oneDraw ? 2 : 1;
}

void rlNativeStereoDrawArraysInstanced(rlNativeStereo *ns, GLenum mode, GLint first, GLsizei count,
                                       GLsizei objects)
{
    rlStereo *st = &ns->st;
    if (ns->oneDraw)
    {
        rlN.DrawArraysInstanced(mode, first, count, objects * 2);
    }
    else if (st->twoEyes)
    {
        rlN.DrawArraysInstanced(mode, first, count, objects);
        rlN.Viewport(st->viewport[0] + st->offsetX, st->viewport[1], st->viewport[2], st->viewport[3]);
        rlN.Uniform1i(ns->uEyeBase, 1);
        rlN.DrawArraysInstanced(mode, first, count, objects);
        rlN.Uniform1i(ns->uEyeBase, 0);
        rlN.Viewport(st->viewport[0], st->viewport[1], st->viewport[2], st->viewport[3]);
    }
    else
    {
        rlN.DrawArraysInstanced(mode, first, count, objects);
    }
}

void rlNativeStereoDrawArrays(rlNativeStereo *ns, GLenum mode, GLint first, GLsizei count)
{
    rlNativeStereoDrawArraysInstanced(ns, mode, first, count, 1);
}

void rlNativeStereoEnd(rlNativeStereo *ns)
{
    rlStereo *st = &ns->st;
    if (ns->oneDraw)
    {
        rlN.Disable(GL_CLIP_DISTANCE0_EXT);
        rlN.Disable(GL_CLIP_DISTANCE1_EXT);
        rlN.Viewport(st->viewport[0], st->viewport[1], st->viewport[2], st->viewport[3]);
    }
    ns->oneDraw = 0;
    rlStereoEnd(st);
}

#endif

#endif

#if defined(HW_USE_GL4ES)
/*-----------------------------------------------------------------------------
    The game's draws still going through gl4es, by source line (glinc.h's macros), while
    debug.hw.glsites=1 (read with each perf log, xr.c). Logged and cleared by rlGl4esSitesLog.
-----------------------------------------------------------------------------*/
#include <sys/system_properties.h>

int rlGl4esSitesOn;

#define RL_SITES 512
typedef struct
{
    const char *file;
    int line;
    unsigned int count;
}
rlSite;
static rlSite rlSites[RL_SITES];
static int rlNSites;

void rlGl4esSite(const char *file, int line)
{
    unsigned int h = ((unsigned int)(size_t)file * 31u + (unsigned int)line) % RL_SITES;
    for (int i = 0; i < RL_SITES; i++, h = (h + 1) % RL_SITES)
    {
        if (rlSites[h].file == file && rlSites[h].line == line)
        {
            rlSites[h].count++;
            return;
        }
        if (rlSites[h].file == NULL)
        {
            rlSites[h].file = file;
            rlSites[h].line = line;
            rlSites[h].count = 1;
            rlNSites++;
            return;
        }
    }
}

static int rlSiteCompare(const void *a, const void *b)
{
    const rlSite *x = a, *y = b;
    return x->count < y->count ? 1 : x->count > y->count ? -1 : 0;
}

void rlGl4esSitesLog(double frames)
{
    char value[PROP_VALUE_MAX];
    if (rlNSites != 0 && frames > 0.0)
    {
        rlSite sorted[RL_SITES];
        int n = 0;
        for (int i = 0; i < RL_SITES; i++)
        {
            if (rlSites[i].file != NULL) sorted[n++] = rlSites[i];
        }
        qsort(sorted, (size_t)n, sizeof(rlSite), rlSiteCompare);
        for (int i = 0; i < n && i < 40; i++)
        {
            const char *name = strrchr(sorted[i].file, '/');
            printf("perf gl4es site %s:%d %.1f per frame\n", name ? name + 1 : sorted[i].file, sorted[i].line,
                   sorted[i].count / frames);
        }
    }
    memset(rlSites, 0, sizeof(rlSites));
    rlNSites = 0;
    rlGl4esSitesOn = __system_property_get("debug.hw.glsites", value) > 0 && atoi(value) != 0;
}
#endif
