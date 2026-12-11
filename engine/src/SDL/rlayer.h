/*=============================================================================
    Name    : rlayer.h
    Purpose : Render layer (phase 3B): our own shaders and vertex buffers for the hot
              paths, replacing gl4es's fixed-function emulation step by step
              (Docs/phase3b-plan.md).

    Stage B: the GL calls still go through gl4es on Android (desktop GL 2.1 on the Mac).
    Shaders use only their own attributes and uniforms (no gl_ModelViewProjectionMatrix
    and the like), so the same source later goes straight to the driver (stage C).
    In a one-pass stereo eye pass gl4es would repeat every draw for the right eye with its
    own matrix; the render layer suspends that and draws the right eye itself.
=============================================================================*/

#ifndef ___RLAYER_H
#define ___RLAYER_H

#include "glinc.h"

// Homeworld.cfg [graphics options] newRenderer: the switch in builds without the XR menu
extern unsigned int rlNewRendererCfg;

int  rlStartup(void);           // after the GL context exists; returns 0 if not available
void rlShutdown(void);
int  rlAvailable(void);         // started, shaders built
int  rlEnabled(void);           // available and switched on (XR menu NEW RENDERER / newRenderer)
int  rlGeneration(void);        // changes with each GL context: objects made in an older one are gone

/*-----------------------------------------------------------------------------
    Shaders. Sources are written in the common subset of GLSL 1.20 and GLSL ES 1.00
    (attribute/varying, texture2D, gl_FragColor, no precision qualifiers); rlProgramBuild
    puts the dialect's header in front:
      RL_GLSL_120    desktop GL 2.1 (Mac); also what gl4es takes (it rewrites the header to
                     #version 100 with default precisions)
      RL_GLSL_ES100  a GLES 2/3 driver directly
      RL_GLSL_ES300  a GLES 3 driver directly (stage C): attribute/varying/texture2D/
                     gl_FragColor mapped by macros
-----------------------------------------------------------------------------*/
typedef enum { RL_GLSL_120, RL_GLSL_ES100, RL_GLSL_ES300 } rlGlslDialect;

rlGlslDialect rlDialect(void);
// attribs[i] is bound to location i (NULL or "" skips it); returns 0 on failure (logged)
GLuint rlProgramBuild(const char *name, const char *vertexSource, const char *fragmentSource,
                      const char *const *attribs, int attribCount);
void rlProgramDelete(GLuint program);
GLint rlUniform(GLuint program, const char *name);

/*-----------------------------------------------------------------------------
    GL entry points the rest of the game doesn't use (desktop: loaded at startup; gl4es:
    linked directly).
-----------------------------------------------------------------------------*/
void rlUseProgram(GLuint program);
void rlUniform1i(GLint location, GLint v);
void rlUniform1f(GLint location, GLfloat v);
void rlUniform3fv(GLint location, GLsizei count, const GLfloat *v);
void rlUniform4fv(GLint location, GLsizei count, const GLfloat *v);
void rlUniformMatrix4fv(GLint location, const GLfloat *m);
void rlVertexAttribPointer(GLuint index, GLint size, GLenum type, GLboolean normalized,
                           GLsizei stride, const void *offset);
void rlEnableVertexAttribArray(GLuint index);
void rlDisableVertexAttribArray(GLuint index);

/*-----------------------------------------------------------------------------
    Matrices (column-major, as GL). Stage B reads the game's current matrices back from
    GL; a mirrored matrix stack can replace that later without changing callers.
-----------------------------------------------------------------------------*/
void rlCurrentMatrices(GLfloat modelview[16], GLfloat projection[16]);
void rlMatMul(const GLfloat *a, const GLfloat *b, GLfloat *out);    // out = a * b

/*-----------------------------------------------------------------------------
    Drawing with both eyes. rlStereoBegin computes the model-view-projection matrix for
    each eye and stops gl4es repeating draws; rlStereoDrawArrays draws once, or in a
    one-pass eye pass once per eye (the right eye in the right half of the eye
    framebuffer, with the right eye's projection); rlStereoEnd lets gl4es resume.
-----------------------------------------------------------------------------*/
typedef struct
{
    int     twoEyes;            // one-pass eye pass: draw for both eyes
    GLint   viewport[4];
    GLint   offsetX;            // right eye's offset in the eye framebuffer
    GLfloat mvp[2][16];         // per eye
}
rlStereo;

void rlStereoBegin(rlStereo *st, const GLfloat modelview[16], const GLfloat projection[16]);
// The right eye's projection for the next rlStereoBegin calls instead of looking it up
// (NULL: look it up): for draws queued while another mapping was current (rlpart.c).
void rlStereoRightOverride(const GLfloat *right);
void rlStereoDrawArrays(rlStereo *st, GLint uMVP, GLenum mode, GLint first, GLsizei count);
void rlStereoEnd(rlStereo *st);

/*-----------------------------------------------------------------------------
    Stage C: native drawing (gl4es builds). The driver's GLES 3 entry points, called
    directly, for our own programs, buffers and vertex array objects; gl4es keeps the rest
    of the GL state, and the game keeps setting it through gl4es (blending, culling,
    depth, texture binds):
      rlNativeBegin       draws what gl4es has batched (the driver state is then what
                          gl4es believes it is)
      rlNativeTextures    binds in the driver the textures the game bound through gl4es
                          (gl4es defers that to its next draw); returns the active unit
      rlNativeEnd         vertex array object 0 and gl4es's program back
    In between, only our program and vertex array object may differ from gl4es's view of
    the driver; anything else we change (viewport, clip distances) we put back.

    Both eyes in one draw: in a one-pass eye pass the two eyes are side by side in one
    framebuffer. With GL_EXT_clip_cull_distance an instanced draw does both: each object
    instance becomes two, the vertex shader picks the eye by gl_InstanceID % uEyeCount
    (RL_NATIVE_STEREO_GLSL), maps it into its half of a viewport over both eyes and clips at
    the eye's edges; per-instance attributes then advance every rlNativeStereoEyes()
    instances (their divisor). Without the extension each eye is drawn on its own (uEyeBase
    selects the eye).
-----------------------------------------------------------------------------*/
typedef struct
{
    void (*UseProgram)(GLuint);
    void (*GenBuffers)(GLsizei, GLuint *);
    void (*DeleteBuffers)(GLsizei, const GLuint *);
    void (*BindBuffer)(GLenum, GLuint);
    void (*BufferData)(GLenum, GLsizeiptr, const void *, GLenum);
    void (*BufferSubData)(GLenum, GLintptr, GLsizeiptr, const void *);
    void (*GenVertexArrays)(GLsizei, GLuint *);
    void (*DeleteVertexArrays)(GLsizei, const GLuint *);
    void (*BindVertexArray)(GLuint);
    void (*VertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
    void (*EnableVertexAttribArray)(GLuint);
    void (*VertexAttribDivisor)(GLuint, GLuint);
    void (*Uniform1i)(GLint, GLint);
    void (*Uniform1f)(GLint, GLfloat);
    void (*Uniform1fv)(GLint, GLsizei, const GLfloat *);
    void (*Uniform2fv)(GLint, GLsizei, const GLfloat *);
    void (*Uniform3fv)(GLint, GLsizei, const GLfloat *);
    void (*Uniform4fv)(GLint, GLsizei, const GLfloat *);
    void (*UniformMatrix3fv)(GLint, GLsizei, GLboolean, const GLfloat *);
    void (*UniformMatrix4fv)(GLint, GLsizei, GLboolean, const GLfloat *);
    void (*DrawArrays)(GLenum, GLint, GLsizei);
    void (*DrawArraysInstanced)(GLenum, GLint, GLsizei, GLsizei);
    void (*Viewport)(GLint, GLint, GLsizei, GLsizei);
    void (*Enable)(GLenum);
    void (*Disable)(GLenum);
    void (*GetIntegerv)(GLenum, GLint *);
}
rlNativeGL;

extern rlNativeGL rlN;              // valid when rlNativeAvailable()

int  rlNativeAvailable(void);       // driver entry points loaded
int  rlNativeStereoOneDraw(void);   // GL_EXT_clip_cull_distance: both eyes in one draw
// a GLSL ES 3.00 program built in the driver (vertex shaders get RL_CLIP defined, and the
// extension enabled, when both eyes are drawn in one draw); attribs as rlProgramBuild
GLuint rlNativeProgramBuild(const char *name, const char *vertexSource, const char *fragmentSource,
                            const char *const *attribs, int attribCount);
GLint rlNativeUniform(GLuint program, const char *name);
void rlNativeBegin(void);
int  rlNativeTextures(void);
void rlNativeEnd(void);

// vertex shader part for native stereo: declares uMVP[2], uEye[2], uEyeBase, uEyeCount and
// rlStereoPosition(vec4 position), which sets gl_Position (and the clip distances);
// position is what uMVP takes (object space, or eye space when uMVP holds projections).
// A shader may define RL_EYE_OFFSET(eye) before it: an NDC shift for that eye.
#define RL_NATIVE_STEREO_GLSL \
    "uniform mat4 uMVP[2];\n" \
    "uniform vec2 uEye[2];\n"          /* x' = x * scale + w * bias: the eye's half */ \
    "uniform int uEyeBase;\n" \
    "uniform int uEyeCount;\n"         /* eyes per draw: instances per object */ \
    "void rlStereoPosition(vec4 position)\n" \
    "{\n" \
    "    int eye = uEyeBase + gl_InstanceID % uEyeCount;\n" \
    "    vec4 p = uMVP[eye] * position;\n" \
    "#ifdef RL_EYE_OFFSET\n"           /* a shift of the right eye's NDC (rlpart.c's 2D) */ \
    "    p.xy += RL_EYE_OFFSET(eye) * p.w;\n" \
    "#endif\n" \
    "#ifdef RL_CLIP\n" \
    "    gl_ClipDistance[0] = p.w + p.x;\n" \
    "    gl_ClipDistance[1] = p.w - p.x;\n" \
    "#endif\n" \
    "    gl_Position = vec4(p.x * uEye[eye].x + p.w * uEye[eye].y, p.yzw);\n" \
    "}\n"

typedef struct
{
    GLint mvp, eye, eyeBase, eyeCount;  // locations of uMVP, uEye, uEyeBase, uEyeCount
}
rlNativeStereoUniforms;

typedef struct
{
    rlStereo st;
    int oneDraw;                    // both eyes in one instanced draw
    GLfloat eye[2][2];              // uEye
    GLint uEyeBase;
}
rlNativeStereo;

// after rlNativeBegin and binding the program: matrices, eyes' mapping, viewport
void rlNativeStereoBegin(rlNativeStereo *ns, const GLfloat modelview[16], const GLfloat projection[16],
                         const rlNativeStereoUniforms *u);
// instances per object in a draw (the divisor for per-object attributes): 2 or 1
int  rlNativeStereoEyes(const rlNativeStereo *ns);
void rlNativeStereoDrawArrays(rlNativeStereo *ns, GLenum mode, GLint first, GLsizei count);
// objects: per-object attributes (divisor rlNativeStereoEyes) hold this many
void rlNativeStereoDrawArraysInstanced(rlNativeStereo *ns, GLenum mode, GLint first, GLsizei count,
                                       GLsizei objects);
void rlNativeStereoEnd(rlNativeStereo *ns);   // viewport and clip distances back

#endif
