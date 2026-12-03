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
void rlStereoDrawArrays(rlStereo *st, GLint uMVP, GLenum mode, GLint first, GLsizei count);
void rlStereoEnd(rlStereo *st);

#endif
