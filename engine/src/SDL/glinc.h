#ifndef ___GLINC_H
#define ___GLINC_H

#ifdef HW_ENABLE_GLES

#include <GLES/egl.h>
#include <GLES/glext.h>

#define GL_QUADS                0x0007
#define GL_POLYGON              0x0009

// Immediate-mode emulation state. It must be one shared copy (defined in gles_shim.c), like
// real GL state: the game calls glBegin in one file and glColor in another (Mesh.c draws,
// Shader.c sets the CPU-lit vertex colour), and per-file copies made lit ships render black.
#define GLES_MAX_VERTICES 4096
// +2 vertices of headroom: GL_POLYGON appends a closing vertex and a centre vertex.
extern unsigned int gles_immediate;
extern GLenum gles_mode;
extern GLfloat gles_vertex[(GLES_MAX_VERTICES + 2) * 3];
extern GLfloat gles_texcoord[(GLES_MAX_VERTICES + 2) * 2];
extern GLfloat gles_colors[(GLES_MAX_VERTICES + 2) * 4];
extern GLfloat gles_normals[(GLES_MAX_VERTICES + 2) * 3];
extern unsigned int gles_vertex_count;
extern unsigned int gles_texcoord_count;
extern unsigned int gles_color_count;
extern unsigned int gles_normal_count;
extern unsigned char gles_vertex_dimensions;
static const GLushort gles_quad_indices[4] = { 1, 2, 0, 3 };

static inline void gles_vertex_data(void) {
    if (!gles_normal_count) gles_normal_count = 3;
    while (gles_normal_count / 3 < gles_vertex_count / gles_vertex_dimensions) {
        gles_normals[gles_normal_count] = gles_normals[gles_normal_count - 3];
        gles_normal_count++;
        gles_normals[gles_normal_count] = gles_normals[gles_normal_count - 3];
        gles_normal_count++;
        gles_normals[gles_normal_count] = gles_normals[gles_normal_count - 3];
        gles_normal_count++;
    }
    if (!gles_color_count) gles_color_count = 4;
    while (gles_color_count / 4 < gles_vertex_count / gles_vertex_dimensions) {
        gles_colors[gles_color_count] = gles_colors[gles_color_count - 4];
        gles_color_count++;
        gles_colors[gles_color_count] = gles_colors[gles_color_count - 4];
        gles_color_count++;
        gles_colors[gles_color_count] = gles_colors[gles_color_count - 4];
        gles_color_count++;
        gles_colors[gles_color_count] = gles_colors[gles_color_count - 4];
        gles_color_count++;
    }
}

static inline void gles_render_current(void) {
    glEnableClientState(GL_VERTEX_ARRAY);
    glVertexPointer(gles_vertex_dimensions, GL_FLOAT, 0, gles_vertex);
    if (gles_texcoord_count && gles_mode >= GL_TRIANGLES) {
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glTexCoordPointer(2, GL_FLOAT, 0, gles_texcoord);
    }
    if (gles_color_count) {
        glEnableClientState(GL_COLOR_ARRAY);
        glColorPointer(4, GL_FLOAT, 0, gles_colors);
    }
    if (gles_normal_count && gles_mode >= GL_TRIANGLES) {
        glEnableClientState(GL_NORMAL_ARRAY);
        glNormalPointer(GL_FLOAT, 0, gles_normals);
    }
    switch (gles_mode) {
        case GL_POINTS:
        case GL_LINES:
        case GL_LINE_LOOP:
        case GL_LINE_STRIP:
        case GL_TRIANGLES:
        case GL_TRIANGLE_STRIP:
        case GL_TRIANGLE_FAN:
            glDrawArrays(gles_mode, 0, gles_vertex_count / gles_vertex_dimensions);
            break;
        case GL_QUADS:
            glDrawElements(GL_TRIANGLE_STRIP, gles_vertex_count / gles_vertex_dimensions, GL_UNSIGNED_SHORT, gles_quad_indices);
            break;
        case GL_POLYGON: {
            unsigned int i;
            GLfloat center_x = 0.0f, center_y = 0.0f;
            gles_vertex[gles_vertex_count++] = gles_vertex[0];
            gles_vertex[gles_vertex_count++] = gles_vertex[1];
            GLushort poly_indices[(gles_vertex_count / gles_vertex_dimensions) + 1];
            poly_indices[0] = gles_vertex_count / gles_vertex_dimensions;
            for (i = 0; i < gles_vertex_count / gles_vertex_dimensions; i++) {
                poly_indices[i + 1] = i;
                center_x += gles_vertex[i * 2] / (gles_vertex_count / gles_vertex_dimensions);
                center_y += gles_vertex[(i * 2) + 1] / (gles_vertex_count / gles_vertex_dimensions);
            }
            gles_vertex[gles_vertex_count++] = center_x;
            gles_vertex[gles_vertex_count++] = center_y;
            gles_vertex_data();
            glDrawElements(GL_TRIANGLE_FAN, gles_vertex_count / gles_vertex_dimensions, GL_UNSIGNED_SHORT, poly_indices);
            break;
        }
        default:
            printf("gles_render_current: unsupported mode: 0x%x\n", gles_mode);
            break;
    }
    glDisableClientState(GL_VERTEX_ARRAY);
    glDisableClientState(GL_TEXTURE_COORD_ARRAY);
    glDisableClientState(GL_COLOR_ARRAY);
    glDisableClientState(GL_NORMAL_ARRAY);
    gles_vertex_count = 0;
    gles_texcoord_count = 0;
    if (gles_color_count) {
        gles_colors[0] = gles_colors[gles_color_count - 4];
        gles_colors[1] = gles_colors[gles_color_count - 3];
        gles_colors[2] = gles_colors[gles_color_count - 2];
        gles_colors[3] = gles_colors[gles_color_count - 1];
    }
    gles_color_count = 0;
    if (gles_normal_count) {
        gles_normals[0] = gles_normals[gles_normal_count - 3];
        gles_normals[1] = gles_normals[gles_normal_count - 2];
        gles_normals[2] = gles_normals[gles_normal_count - 1];
    }
    gles_normal_count = 0;
    // GL leaves the current colour/normal undefined after drawing with those arrays enabled;
    // restore them so later non-immediate draws see what immediate mode left behind, as in desktop GL.
    glColor4f(gles_colors[0], gles_colors[1], gles_colors[2], gles_colors[3]);
    glNormal3f(gles_normals[0], gles_normals[1], gles_normals[2]);
}

// Vertices per independent primitive, or 0 when the batch can't be split (strips, fans, quads, polygons).
static inline unsigned int gles_split_size(GLenum mode) {
    switch (mode) {
        case GL_POINTS: return 1;
        case GL_LINES: return 2;
        case GL_TRIANGLES: return 3;
        default: return 0;
    }
}

// Called after each vertex: flush full batches of independent primitives so long
// glBegin runs (whole ship meshes) don't overrun the fixed buffers.
static inline void gles_vertex_added(void) {
    unsigned int n = gles_vertex_count / gles_vertex_dimensions;
    unsigned int split = gles_split_size(gles_mode);
    if (split && n % split == 0 && n + split > GLES_MAX_VERTICES) {
        gles_render_current();
    } else if (n >= GLES_MAX_VERTICES) {
        printf("gles: immediate-mode batch over %d vertices (mode 0x%x), dropped\n", GLES_MAX_VERTICES, gles_mode);
        gles_vertex_count = gles_texcoord_count = gles_color_count = gles_normal_count = 0;
    }
}

static inline void glBegin(GLenum mode) {
    gles_immediate = 1;
    gles_mode = mode;
}

static inline void glEnd(void) {
    if (gles_vertex_count) gles_render_current();
    gles_immediate = 0;
}

static inline void glesColor4f(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha) {
    if (gles_immediate) {
        if (gles_color_count / 4 <= gles_vertex_count / gles_vertex_dimensions) {
            gles_colors[gles_color_count++] = red;
            gles_colors[gles_color_count++] = green;
            gles_colors[gles_color_count++] = blue;
            gles_colors[gles_color_count++] = alpha;
        } else {
            gles_colors[gles_color_count - 4] = red;
            gles_colors[gles_color_count - 3] = green;
            gles_colors[gles_color_count - 2] = blue;
            gles_colors[gles_color_count - 1] = alpha;
        }
    } else {
        gles_colors[0] = red;
        gles_colors[1] = green;
        gles_colors[2] = blue;
        gles_colors[3] = alpha;
        glColor4f(red, green, blue, alpha);
    }
}

static inline void glColor3f(GLfloat red, GLfloat green, GLfloat blue) {
    glesColor4f(red, green, blue, 1.0f);
}

static inline void glesColor4ub(GLubyte red, GLubyte green, GLubyte blue, GLubyte alpha) {
    glesColor4f((GLfloat)red / 255.0f, (GLfloat)green / 255.0f, (GLfloat)blue / 255.0f, (GLfloat)alpha / 255.0f);
}

static inline void glColor3ub(GLubyte red, GLubyte green, GLubyte blue) {
    glesColor4ub(red, green, blue, 255);
}

static inline void glesNormal3f(GLfloat nx, GLfloat ny, GLfloat nz) {
    if (gles_immediate) {
        if (gles_normal_count / 3 <= gles_vertex_count / gles_vertex_dimensions) {
            gles_normals[gles_normal_count++] = nx;
            gles_normals[gles_normal_count++] = ny;
            gles_normals[gles_normal_count++] = nz;
        } else {
            gles_normals[gles_normal_count - 3] = nx;
            gles_normals[gles_normal_count - 2] = ny;
            gles_normals[gles_normal_count - 1] = nz;
        }
    } else {
        gles_normals[0] = nx;
        gles_normals[1] = ny;
        gles_normals[2] = nz;
        glNormal3f(nx, ny, nz);
    }
}

static inline void glNormal3fv(const GLfloat *v) {
    glesNormal3f(v[0], v[1], v[2]);
}

static inline void glTexCoord2f(GLfloat s, GLfloat t) {
    gles_texcoord[gles_texcoord_count++] = s;
    gles_texcoord[gles_texcoord_count++] = t;
}

static inline void glVertex2f(GLfloat x, GLfloat y) {
    if (gles_mode == GL_QUADS && gles_vertex_dimensions && gles_vertex_count / gles_vertex_dimensions == 4) gles_render_current();
    gles_vertex_dimensions = 2;
    gles_vertex[gles_vertex_count++] = x;
    gles_vertex[gles_vertex_count++] = y;
    gles_vertex_data();
    gles_vertex_added();
}

static inline void glVertex3f(GLfloat x, GLfloat y, GLfloat z) {
    if (gles_mode == GL_QUADS && gles_vertex_dimensions && gles_vertex_count / gles_vertex_dimensions == 4) gles_render_current();
    gles_vertex_dimensions = 3;
    gles_vertex[gles_vertex_count++] = x;
    gles_vertex[gles_vertex_count++] = y;
    gles_vertex[gles_vertex_count++] = z;
    gles_vertex_data();
    gles_vertex_added();
}

static inline void glVertex3fv(const GLfloat *v) {
    glVertex3f(v[0], v[1], v[2]);
}

extern const GLvoid *gles_array_pointer;
extern GLint gles_array_size;
extern GLsizei gles_array_stride;

static inline void glesVertexPointer(GLint size, GLenum type, GLsizei stride, const GLvoid *pointer) {
    gles_array_pointer = pointer;
    gles_array_size = size;
    gles_array_stride = stride ? stride : size * (GLsizei)sizeof(GLfloat);
    glVertexPointer(size, type, stride, pointer);
}

// Assumes GL_FLOAT vertex arrays, which is all the game uses.
static inline void glArrayElement(GLint i) {
    const GLfloat *v = (const GLfloat *)((const char *)gles_array_pointer + i * gles_array_stride);
    if (gles_array_size == 2) glVertex2f(v[0], v[1]);
    else glVertex3f(v[0], v[1], v[2]);
}

static inline void glGenerateMipmap(GLenum target) {
    static void (*generate)(GLenum) = NULL;
    static int looked_up = 0;
    if (!looked_up) {
        generate = (void (*)(GLenum))eglGetProcAddress("glGenerateMipmapOES");
        looked_up = 1;
    }
    if (generate) generate(target);
}

#define glColor4ub(R, G, B, A) glesColor4ub(R, G, B, A)
#define glColor4f(R, G, B, A) glesColor4f(R, G, B, A)
#define glNormal3f(X, Y, Z) glesNormal3f(X, Y, Z)
#define glVertexPointer(S, T, ST, P) glesVertexPointer(S, T, ST, P)
#define glFogi(P, V) glFogf(P, (GLfloat)(V))

#else

#if defined(HW_USE_GL4ES)

// Android: the desktop GL path, implemented by gl4es (linked statically) on a GLES 2/3 context.
// gl4es exports the buffer/mipmap entry points directly, so no function pointers are loaded.
#define GL_GLEXT_PROTOTYPES 1
#include <GL/gl.h>
#include <GL/glext.h>

// The render layer's queue (Game/rlpart.c) holds draws until the game next draws through
// gl4es (whose draw entry points flush it). Calls that change what a queued draw would use,
// or end the drawing into this framebuffer, flush it first too.
void rlPartFlush(void);
#define glDeleteTextures(n, t) (rlPartFlush(), glDeleteTextures(n, t))
#define glTexImage2D(a, b, c, d, e, f, g, h, i) (rlPartFlush(), glTexImage2D(a, b, c, d, e, f, g, h, i))
#define glTexSubImage2D(a, b, c, d, e, f, g, h, i) (rlPartFlush(), glTexSubImage2D(a, b, c, d, e, f, g, h, i))
#define glCopyTexImage2D(a, b, c, d, e, f, g, h) (rlPartFlush(), glCopyTexImage2D(a, b, c, d, e, f, g, h))
#define glBindFramebuffer(a, b) (rlPartFlush(), glBindFramebuffer(a, b))
#define glFlush() (rlPartFlush(), glFlush())
#define glFinish() (rlPartFlush(), glFinish())

// What still draws through gl4es (phase 3B stage D: the aim is none). gl4es_xrDrawCount (our
// gl4es patch) counts every draw it is given, for the perf log; with debug.hw.glsites=1,
// rlGl4esSite (rlayer.c) also counts the game's draws by source line, logged with it.
extern unsigned int gl4es_xrDrawCount;
extern int rlGl4esSitesOn;
void rlGl4esSite(const char *file, int line);
#define RL_GL4ES_SITE() (rlGl4esSitesOn ? rlGl4esSite(__FILE__, __LINE__) : (void)0)
#define glBegin(m) (RL_GL4ES_SITE(), glBegin(m))
#define glDrawArrays(m, f, c) (RL_GL4ES_SITE(), glDrawArrays(m, f, c))
#define glDrawElements(m, c, t, i) (RL_GL4ES_SITE(), glDrawElements(m, c, t, i))
#define glDrawPixels(w, h, f, t, d) (RL_GL4ES_SITE(), glDrawPixels(w, h, f, t, d))
#define glBitmap(w, h, x, y, a, b, d) (RL_GL4ES_SITE(), glBitmap(w, h, x, y, a, b, d))
#define glCallList(l) (RL_GL4ES_SITE(), glCallList(l))

#elif defined(__EMSCRIPTEN__)

#include <GL/glew.h>
#include <SDL2/SDL_opengl.h>

#else

#include <SDL2/SDL_opengl.h>

extern PFNGLBINDBUFFERPROC glBindBuffer;
extern PFNGLDELETEBUFFERSPROC glDeleteBuffers;
extern PFNGLGENBUFFERSPROC glGenBuffers;
extern PFNGLBUFFERDATAPROC glBufferData;
extern PFNGLBUFFERSUBDATAPROC glBufferSubData;
extern PFNGLTEXSTORAGE2DPROC glTexStorage2D;
extern PFNGLGENERATEMIPMAPPROC glGenerateMipmap;

#endif

#endif

int glCheckExtension(const char *ext);

#endif
