/*=============================================================================
    Name    : rlmesh.h
    Purpose : Render layer (3B) mesh path: polygon objects drawn from vertex buffers with
              a shader that does Shader.c's per-vertex lighting on the GPU.
=============================================================================*/

#ifndef ___RLMESH_H
#define ___RLMESH_H

#include "Mesh.h"

// Draw a polygon object the way meshObjectRenderLit does. Returns FALSE if the render layer
// can't (not enabled, no program): the caller then takes the old path.
bool32 rlMeshObjectRender(polygonobject *object, materialentry *materials, sdword iColorScheme);
// a mesh is being freed: drop its objects' buffers
void rlMeshForget(meshdata *mesh);

int rlMeshBufferCount(void);
const char *rlMeshMode(void);       // for the perf log: which stage draws
long long rlMeshBufferBytes(void);

#endif
