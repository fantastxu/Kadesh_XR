/*=============================================================================
    GLES_SHIM.C: the single shared copy of the immediate-mode emulation state
    declared in glinc.h (HW_ENABLE_GLES builds only).
=============================================================================*/

#include "glinc.h"

#ifdef HW_ENABLE_GLES

unsigned int gles_immediate = 0;
GLenum gles_mode;
GLfloat gles_vertex[(GLES_MAX_VERTICES + 2) * 3];
GLfloat gles_texcoord[(GLES_MAX_VERTICES + 2) * 2];
GLfloat gles_colors[(GLES_MAX_VERTICES + 2) * 4] = { 1.0f, 1.0f, 1.0f, 1.0f };  // GL's initial colour is white
GLfloat gles_normals[(GLES_MAX_VERTICES + 2) * 3] = { 0.0f, 0.0f, 1.0f };      // and normal is +Z
unsigned int gles_vertex_count = 0;
unsigned int gles_texcoord_count = 0;
unsigned int gles_color_count = 0;
unsigned int gles_normal_count = 0;
unsigned char gles_vertex_dimensions = 2;

const GLvoid *gles_array_pointer = NULL;
GLint gles_array_size = 3;
GLsizei gles_array_stride = 0;

#endif
