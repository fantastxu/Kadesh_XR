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
void rlStereoDrawArrays(rlStereo *st, GLint uMVP, GLenum mode, GLint first, GLsizei count) {}
void rlStereoEnd(rlStereo *st) {}

#else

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

int rlStartup(void)
{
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
#endif

void rlUseProgram(GLuint program)
{
#if defined(HW_USE_GL4ES)
    // gl4es batches glBegin/glEnd runs and draws them at the next call that flushes; its
    // glUseProgram doesn't, so a pending batch would be drawn with our program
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

#endif
