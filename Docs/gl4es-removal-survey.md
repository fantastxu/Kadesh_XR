# Survey before removing gl4es: inventory of GL calls and design of our own state layer

> 2026-12-10, preparation for phase 3B D-9 / stage E. Survey only, no engine code changed. The plan and task list are in [`phase3b-plan.md`](phase3b-plan.md), section 7 item 9 and section 8.

## 1. Conclusions first

- After D-8 (`759d0bb0`), in every reachable state gl4es **draws** 0 times a frame; but the game and our new paths still have **115 GL entry points** linked to gl4es (plus 10 patch hooks + `initialize_gl4es`), about **2120 call sites** in the source (an upper bound, see section 2), spread over **37 object files**.
- Of these calls, the only ones that really need "translating" are: the matrix stack, enables and state GLES doesn't have (alpha test, lighting, fog, clip planes, point size, smooth lines, etc., which only need remembering), answers to `glGet*`, texture formats (`GL_RGB` internal format with RGBA data), and the old draw paths still in the code (taken only with a switch off or when the queue refuses). The rest (blending, depth, culling, viewport, scissor, clear, texture objects, framebuffers) GLES 3 has, and can be passed straight through.
- The new paths (`rlpart.c`/`rlmesh.c`/`rlbg.c`/`rlayer.c`) read GL state entirely through gl4es's answers to `glGet*`/`glIsEnabled` (about 120 sites in the new paths themselves); texture binding relies on gl4es's deferred realization (`gl4es_xrNativeTextures`); the queue's submit timing relies on the gl4es patch's `gl4es_xrBeforeDraw`; the right-eye projection table for drawing both eyes in one pass is in the gl4es patch (`gl4es_xrStereoMap/Lookup`); the eye canvases are created through gl4es.
- Recommendation: create `src/SDL/rlstate.c/.h` (our own state layer), and have `glinc.h` route the game's GL calls to it with macros; first run it **in parallel with gl4es** (record + forward + compare `glGet` answers), after verification switch to a "straight to the driver" backend, and finally delete gl4es.
- Moving the Mac to ANGLE works: tested on this machine, sdl2-compat + prebuilt ANGLE dynamic libraries (the one bundled with the Android emulator, the one in CEF) can create a GLES 3.0 context, with both the Metal backend and the GL backend (section 8).
- Effort: about 3-3.5 weeks (the original plan's "about 1 week" was low), not including AppSW.

## 2. Method

- **Entry point list**: not guessed with grep, but taken from linking: NDK's `llvm-nm` lists the undefined symbols of every game object file in `engine/build-android/` (219 in `libmain.so.p`, 32 in `libhw_sdl.a.p`, etc.), intersected with the symbols exported by `deps/sysroot/lib/libgl4es.a`. The result is every entry point that gl4es really provides on Android (gl4es build): **115 GL functions + 10 `gl4es_xr*` patch symbols + `initialize_gl4es`**. This includes calls through `#define` aliases (`rlayer.c`'s `p_glCreateShader` etc.) and `glinc.h`'s wrapper macros.
- **Call site counts**: for each entry point, count occurrences of `name(` in `engine/src` (comments removed first). This is an upper bound: it includes Mac-only or compiled-out branches (`utility_mac.c`, `avi.c`, the animation part of `Animatic.c`, `#ifndef HW_ENABLE_GLES`, etc.) and `glinc.h` itself (calls in the GLES 1 shim). Calls through `p_` macros or function pointers are not counted (the table says "through a macro or function pointer").
- **Runtime frequency**: the headset was not connected this time (`adb devices` empty), so nothing was measured; estimated from code paths × the per-frame entry counts recorded during stage D (section 5). The first item of stage E (E-1) gets per-frame measured counts as a side effect of its wrapper macros.
- The native parts (not through gl4es) are listed separately: `rlayer.c`'s `rlN` table (dlopen of `libGLESv2.so`), `xr.c`'s `raw_` table, and the EGL that `xr.c` links directly.

## 3. Entry points through gl4es, by category

Total: 115 GL entry points at 2124 sites + 11 gl4es-specific symbols at 27 sites (counts are upper bounds, see section 2). "Object files" is the number of `.o` files referencing it (i.e. the files actually compiled in on Android).

#### Matrix stack: 11 entry points, 272 sites, 14 object files

| Entry point | Sites | Files (sites) |
|---|---|---|
| `glMatrixMode` | 70 | render.c:31, Animatic.c:15, Sensors.c:6, PiePlate.c:4, KAS.c:4, prim2d.c:4, Particle.c:2, mainrgn.c:2 |
| `glLoadIdentity` | 29 | render.c:11, Animatic.c:6, Sensors.c:4, PiePlate.c:2, prim2d.c:2, mainrgn.c:2, ShipView.c:1, KAS.c:1 |
| `glLoadMatrixf` | 20 | render.c:11, Animatic.c:3, Particle.c:2, Sensors.c:2, HS.c:1, KAS.c:1 |
| `glMultMatrixf` | 34 | render.c:7, mainrgn.c:7, Particle.c:5, Sensors.c:4, ETG.c:3, HS.c:3, Mesh.c:3, Trails.c:1 |
| `glPushMatrix` | 43 | render.c:9, mainrgn.c:7, Particle.c:5, Sensors.c:5, HS.c:3, Animatic.c:3, ETG.c:2, PiePlate.c:2 |
| `glPopMatrix` | 42 | render.c:9, mainrgn.c:7, Sensors.c:5, Particle.c:4, HS.c:3, Animatic.c:3, ETG.c:2, PiePlate.c:2 |
| `glRotatef` | 4 | Particle.c:3, ShipView.c:1 |
| `glScalef` | 17 | render.c:10, Particle.c:2, Trails.c:2, ShipView.c:1, HS.c:1, Sensors.c:1 |
| `glTranslatef` | 10 | Trails.c:4, Particle.c:2, render.c:2, Sensors.c:1, rglu.c:1 |
| `glFrustum` | 2 | render.c:1, rglu.c:1 |
| `glOrtho` | 1 | rglu.c:1 |

#### Enables: 3 entry points, 425 sites, 29 object files

| Entry point | Sites | Files (sites) |
|---|---|---|
| `glEnable` | 155 | render.c:24, FEReg.c:14, prim2d.c:13, Particle.c:12, Trails.c:12, prim3d.c:10, rlpart.c:9, BTG.c:8 |
| `glDisable` | 184 | render.c:23, prim2d.c:20, prim3d.c:18, FEReg.c:15, Trails.c:15, Particle.c:13, mainrgn.c:10, rlpart.c:9 |
| `glIsEnabled` | 86 | rlpart.c:32, rlmesh.c:12, prim3d.c:6, prim2d.c:6, Mesh.c:5, render.c:4, BTG.c:3, Nebulae.c:3 |

#### Blending, depth, raster state: 11 entry points, 161 sites, 19 object files

| Entry point | Sites | Files (sites) |
|---|---|---|
| `glBlendFunc` | 8 | render.c:5, rlpart.c:3 |
| `glDepthFunc` | 5 | render.c:3, rlpart.c:2 |
| `glDepthMask` | 31 | Trails.c:10, Particle.c:5, HS.c:4, Clouds.c:4, Nebulae.c:2, rlpart.c:2, NavLights.c:2, render.c:2 |
| `glAlphaFunc` | 11 | FEReg.c:10, texreg.c:1 |
| `glColorMask` | 9 | mainrgn.c:4, Sensors.c:3, rlpart.c:2 |
| `glCullFace` | 1 | render.c:1 |
| `glShadeModel` | 36 | Mesh.c:14, prim2d.c:6, Clouds.c:3, rlmesh.c:3, BTG.c:2, Trails.c:2, prim3d.c:2, Particle.c:1 |
| `glLineWidth` | 30 | prim2d.c:16, HS.c:6, Particle.c:2, rlpart.c:2, Trails.c:2, render.c:2 |
| `glPointSize` | 26 | Sensors.c:8, prim3d.c:7, render.c:7, Particle.c:2, Mesh.c:2 |
| `glPolygonMode` | 2 | Mesh.c:2 |
| `glClipPlane` | 2 | HS.c:2 |

#### Lighting, materials, fog: 7 entry points, 50 sites, 7 object files

| Entry point | Sites | Files (sites) |
|---|---|---|
| `glLightfv` | 18 | Light.c:14, render.c:3, ShipView.c:1 |
| `glLightModelf` | 12 | Mesh.c:9, Nebulae.c:1, Clouds.c:1, render.c:1 |
| `glLightModelfv` | 4 | Particle.c:2, Light.c:2 |
| `glMaterialfv` | 9 | Mesh.c:6, Particle.c:3 |
| `glFogf` | 3 | Nebulae.c:1, Clouds.c:1, glinc.h:1 |
| `glFogfv` | 2 | Nebulae.c:1, Clouds.c:1 |
| `glFogi` | 2 | Clouds.c:1, glinc.h:1 |

#### Textures: 10 entry points, 203 sites, 10 object files

| Entry point | Sites | Files (sites) |
|---|---|---|
| `glGenTextures` | 17 | texreg.c:6, HorseRace.c:2, font.c:2, render.c:2, BTG.c:1, FEReg.c:1, Particle.c:1, mouse.c:1 |
| `glDeleteTextures` | 35 | mouse.c:19, HorseRace.c:4, texreg.c:4, BTG.c:2, FEReg.c:2, glinc.h:2, Particle.c:1, font.c:1 |
| `glBindTexture` | 44 | texreg.c:19, font.c:5, render.c:4, HorseRace.c:3, BTG.c:2, FEReg.c:2, Particle.c:2, rlpart.c:2 |
| `glTexImage2D` | 17 | texreg.c:4, HorseRace.c:2, font.c:2, render.c:2, glinc.h:2, BTG.c:1, FEReg.c:1, Particle.c:1 |
| `glTexParameteri` | 78 | texreg.c:34, HorseRace.c:8, Particle.c:8, font.c:8, render.c:6, BTG.c:4, FEReg.c:4, mouse.c:4 |
| `glTexParameterf` | 3 | texreg.c:3 |
| `glTexEnvi` | 2 | render.c:1, avi.c:1 |
| `glGenerateMipmap` | 5 | texreg.c:4, glinc.h:1 |
| `glGetTexImage` | 1 | Particle.c:1 |
| `glGetTexLevelParameteriv` | 1 | rlpart.c:1 |

#### Current attributes, immediate mode, client arrays, old draws: 22 entry points, 759 sites, 22 object files

| Entry point | Sites | Files (sites) |
|---|---|---|
| `glBegin` | 75 | prim2d.c:23, prim3d.c:17, Mesh.c:10, Particle.c:6, Clouds.c:6, Trails.c:4, glinc.h:3, Nebulae.c:1 |
| `glEnd` | 73 | prim2d.c:23, prim3d.c:17, Mesh.c:10, Particle.c:6, Clouds.c:6, Trails.c:4, Nebulae.c:1, ColPick.c:1 |
| `glVertex2f` | 108 | prim2d.c:95, mouse.c:4, avi.c:4, glinc.h:2, ColPick.c:1, rlpart.h:1, font.c:1 |
| `glVertex3f` | 43 | prim3d.c:23, Particle.c:13, Clouds.c:3, glinc.h:3, rlpart.h:1 |
| `glVertex3fv` | 105 | Mesh.c:39, Clouds.c:28, prim3d.c:18, Particle.c:11, Trails.c:6, Nebulae.c:1, rlpart.h:1, glinc.h:1 |
| `glColor3f` | 21 | Particle.c:9, Clouds.c:5, prim3d.c:4, render.c:2, glinc.h:1 |
| `glColor3ub` | 43 | prim3d.c:30, Mesh.c:4, ColPick.c:2, render.c:2, Particle.c:1, rlpart.h:1, mouse.c:1, prim2d.h:1 |
| `glColor4f` | 33 | Particle.c:17, prim3d.c:4, Clouds.c:3, glinc.h:3, Shader.c:2, HorseRace.c:1, rlpart.c:1, rlpart.h:1 |
| `glColor4ub` | 37 | Trails.c:7, HS.c:5, prim3d.c:5, Particle.c:3, Clouds.c:3, prim2d.c:3, BTG.c:2, Nebulae.c:2 |
| `glNormal3f` | 30 | Mesh.c:24, glinc.h:3, Nebulae.c:2, rlmesh.c:1 |
| `glNormal3fv` | 13 | Particle.c:8, Clouds.c:4, glinc.h:1 |
| `glTexCoord2f` | 68 | Mesh.c:24, prim3d.c:20, Particle.c:8, mouse.c:5, avi.c:4, prim2d.c:2, rlpart.c:1, rlpart.h:1 |
| `glArrayElement` | 13 | Mesh.c:12, glinc.h:1 |
| `glVertexPointer` | 16 | BTG.c:4, HS.c:3, glinc.h:3, HorseRace.c:2, render.c:2, FEReg.c:1, Mesh.c:1 |
| `glColorPointer` | 5 | BTG.c:2, render.c:2, glinc.h:1 |
| `glTexCoordPointer` | 6 | HorseRace.c:2, BTG.c:2, FEReg.c:1, glinc.h:1 |
| `glEnableClientState` | 18 | HorseRace.c:4, glinc.h:4, BTG.c:3, FEReg.c:2, HS.c:2, render.c:2, Mesh.c:1 |
| `glDisableClientState` | 23 | Mesh.c:6, HorseRace.c:4, glinc.h:4, BTG.c:3, FEReg.c:2, HS.c:2, render.c:2 |
| `glDrawArrays` | 14 | HS.c:3, glinc.h:3, HorseRace.c:2, render.c:2, rlayer.c:2, BTG.c:1, FEReg.c:1 |
| `glDrawElements` | 6 | glinc.h:4, BTG.c:2 |
| `glDrawPixels` | 6 | Animatic.c:2, glinc.h:2, mouse.c:1, font.c:1 |
| `glRasterPos2f` | 3 | Animatic.c:1, mouse.c:1, font.c:1 |

#### Buffer objects (old paths): 4 entry points, 34 sites, 2 object files

| Entry point | Sites | Files (sites) |
|---|---|---|
| `glGenBuffers` | 5 | BTG.c:3, rlmesh.c:1, render.c:1 |
| `glBindBuffer` | 19 | BTG.c:10, rlmesh.c:5, render.c:4 |
| `glBufferData` | 5 | BTG.c:3, rlmesh.c:1, render.c:1 |
| `glDeleteBuffers` | 5 | BTG.c:3, rlmesh.c:1, render.c:1 |

#### Framebuffers, viewport, scissor, clear, read-back: 15 entry points, 66 sites, 9 object files

| Entry point | Sites | Files (sites) |
|---|---|---|
| `glGenFramebuffers` | 2 | Particle.c:1, render.c:1 |
| `glBindFramebuffer` | 8 | render.c:4, Particle.c:2, glinc.h:2 |
| `glFramebufferTexture2D` | 2 | Particle.c:1, render.c:1 |
| `glFramebufferRenderbuffer` | 1 | render.c:1 |
| `glCheckFramebufferStatus` | 1 | render.c:1 |
| `glGenRenderbuffers` | 1 | render.c:1 |
| `glBindRenderbuffer` | 2 | render.c:2 |
| `glRenderbufferStorage` | 1 | render.c:1 |
| `glViewport` | 10 | render.c:3, rlpart.c:2, rlayer.c:2, ShipView.c:1, utility.c:1, utility_mac.c:1 |
| `glScissor` | 10 | ConsMgr.c:3, rlpart.c:2, mainrgn.c:2, ShipView.c:1, TradeMgr.c:1, render.c:1 |
| `glClear` | 13 | render.c:7, ConsMgr.c:3, HorseRace.c:1, PlugScreen.c:1, TradeMgr.c:1 |
| `glClearColor` | 8 | render.c:7, PlugScreen.c:1 |
| `glClearDepth` | 1 | render.c:1 |
| `glReadPixels` | 2 | Particle.c:1, screenshot.c:1 |
| `glFlush` | 4 | render.c:2, glinc.h:2 |

#### Queries: 8 entry points, 154 sites, 19 object files

| Entry point | Sites | Files (sites) |
|---|---|---|
| `glGetFloatv` | 79 | rlpart.c:22, render.c:11, prim2d.c:8, PiePlate.c:6, Clipper.c:4, Sensors.c:4, Particle.c:3, Animatic.c:3 |
| `glGetIntegerv` | 30 | rlpart.c:19, Animatic.c:3, Clipper.c:2, mainrgn.c:2, Sensors.c:1, rlmesh.c:1, render.c:1, rlayer.c:1 |
| `glGetBooleanv` | 13 | rlpart.c:7, Clouds.c:2, HS.c:1, Mesh.c:1, prim3d.c:1, render.c:1 |
| `glGetLightfv` | 12 | rlpart.c:6, rlmesh.c:6 |
| `glGetMaterialfv` | 12 | rlpart.c:7, rlmesh.c:5 |
| `glGetClipPlane` | 2 | rlpart.c:1, rlmesh.c:1 |
| `glGetError` | 1 | prim2d.c:1 |
| `glGetString` | 5 | render.c:5 |

#### Shaders (stage B path, rlayer.c through p_ macros): 23 entry points, 0 sites, 1 object file

| Entry point | Sites | Files (sites) |
|---|---|---|
| `glCreateShader` | 0 | (through a macro or function pointer, see notes) |
| `glShaderSource` | 0 | (through a macro or function pointer, see notes) |
| `glCompileShader` | 0 | (through a macro or function pointer, see notes) |
| `glGetShaderiv` | 0 | (through a macro or function pointer, see notes) |
| `glGetShaderInfoLog` | 0 | (through a macro or function pointer, see notes) |
| `glDeleteShader` | 0 | (through a macro or function pointer, see notes) |
| `glCreateProgram` | 0 | (through a macro or function pointer, see notes) |
| `glAttachShader` | 0 | (through a macro or function pointer, see notes) |
| `glBindAttribLocation` | 0 | (through a macro or function pointer, see notes) |
| `glLinkProgram` | 0 | (through a macro or function pointer, see notes) |
| `glGetProgramiv` | 0 | (through a macro or function pointer, see notes) |
| `glGetProgramInfoLog` | 0 | (through a macro or function pointer, see notes) |
| `glDeleteProgram` | 0 | (through a macro or function pointer, see notes) |
| `glUseProgram` | 0 | (through a macro or function pointer, see notes) |
| `glGetUniformLocation` | 0 | (through a macro or function pointer, see notes) |
| `glUniform1i` | 0 | (through a macro or function pointer, see notes) |
| `glUniform1f` | 0 | (through a macro or function pointer, see notes) |
| `glUniform3fv` | 0 | (through a macro or function pointer, see notes) |
| `glUniform4fv` | 0 | (through a macro or function pointer, see notes) |
| `glUniformMatrix4fv` | 0 | (through a macro or function pointer, see notes) |
| `glVertexAttribPointer` | 0 | (through a macro or function pointer, see notes) |
| `glEnableVertexAttribArray` | 0 | (through a macro or function pointer, see notes) |
| `glDisableVertexAttribArray` | 0 | (through a macro or function pointer, see notes) |

#### gl4es patch hooks, initialization: 11 entry points, 27 sites, 5 object files

| Entry point | Sites | Files (sites) |
|---|---|---|
| `gl4es_xrBeforeDraw` | 2 | rlayer.c:2 |
| `gl4es_xrDrawCount` | 0 | (through a macro or function pointer, see notes) |
| `gl4es_xrFlushPending` | 3 | rlayer.c:3 |
| `gl4es_xrNativeEnd` | 2 | rlayer.c:2 |
| `gl4es_xrNativeTextures` | 2 | rlayer.c:2 |
| `gl4es_xrStereoBegin` | 2 | render.c:2 |
| `gl4es_xrStereoEnd` | 2 | render.c:2 |
| `gl4es_xrStereoLookup` | 6 | render.c:4, Clipper.c:2 |
| `gl4es_xrStereoMap` | 5 | render.c:5 |
| `gl4es_xrStereoSuspend` | 2 | render.c:2 |
| `initialize_gl4es` | 1 | render.c:1 |

### Notes per category (does GLES 3 have it, is it still used at runtime, what gl4es does for us)

| Category | In GLES 3? | Runtime (after D-8) | What gl4es does / what the state layer must do |
|---|---|---|---|
| Matrix stack | No | Many per frame (push/mult/pop for every render list object, see section 5) | Two stacks (the game only uses `GL_MODELVIEW`/`GL_PROJECTION`, no texture matrix); formulas of `glFrustum`/`glOrtho`/`glRotatef` as in gl4es (`matrix.c`, single precision), otherwise the last bits differ and pixel comparisons get noise |
| Enables | Partly | Many per frame | `GL_BLEND`/`GL_CULL_FACE`/`GL_DEPTH_TEST`/`GL_SCISSOR_TEST` passed through; `GL_TEXTURE_2D`/`GL_ALPHA_TEST`/`GL_LIGHTING`/`GL_LIGHT0..7`/`GL_FOG`/`GL_NORMALIZE`/`GL_RESCALE_NORMAL`/`GL_COLOR_MATERIAL`/`GL_CLIP_PLANE0`/`GL_LINE_SMOOTH`/`GL_POINT_SMOOTH`/`GL_LINE_STIPPLE` only remembered (the new paths read them to decide whether they can accept a draw); `glIsEnabled` must also answer for client arrays (`rlmesh.c` asks for `GL_VERTEX_ARRAY`) |
| Blending, depth, raster | Mostly | Every frame | `glBlendFunc`/`glDepthFunc`/`glDepthMask`/`glColorMask`/`glCullFace`/`glLineWidth` passed through and remembered; `glAlphaFunc`/`glShadeModel`/`glPointSize`/`glClipPlane` only remembered; `glClipPlane` must be stored in eye space, transformed by the inverse of the modelview at that moment (GL rule; `rlmesh.c`/`rlpart.c` read back an eye-space plane); `glPolygonMode` is only called under `g_WireframeHack` (a debug switch the code never sets true) |
| Lighting, materials, fog | No | A few per frame (`Light.c` sets the lights, `Mesh.c` sets the material per material run) | Only remembered; `glLightfv(GL_POSITION)` stored transformed to eye space by the modelview at that moment (the planet shader and the loading bar's CPU lighting read back eye space); materials have front and back; fog mode/density/colour |
| Textures | Yes (except formats) | Many at load time; many `glBindTexture` per frame | gl4es uses the driver's texture names directly (`gltexture_t.glname == texture`), so no name mapping is needed; uploads are only `GL_UNSIGNED_BYTE` `GL_RGBA` (14 sites) and `GL_RGB` (2 sites), but `texreg.c:1328` is **internal format `GL_RGB` + RGBA data** (not allowed in GLES; gl4es converts the pixels); wrapping uses only `GL_REPEAT`/`GL_CLAMP_TO_EDGE` (no `GL_CLAMP`); anisotropy `GL_TEXTURE_MAX_ANISOTROPY_EXT`; `glGenerateMipmap` passed through; non-power-of-two is native in GLES 3; texture environment (`glTexEnvi`, only `GL_TEXTURE_ENV_MODE`) only remembered; `glGetTexLevelParameteriv(GL_TEXTURE_INTERNAL_FORMAT)` (`rlpart.c` checks whether there is alpha) needs the internal format remembered per texture; `glGetTexImage` (not in GLES) is only in the particles' old-path whitened copy (`partBindAlternate`), which can use a framebuffer `glReadPixels` like `Particle.c`'s existing Emscripten branch; the game uses only texture unit 0 (no `glActiveTexture`) |
| Current attributes, immediate mode, client arrays, old draws | No (`glDrawArrays/Elements` exist, but need VBOs or client arrays + attributes) | Draws: 0 (in reachable states); `glColor*`/`glNormal*`/`glTexCoord*` setting current values outside `glBegin`: yes (`rlpart.c` reads `GL_CURRENT_COLOR`/`GL_CURRENT_TEXTURE_COORDS`/`GL_CURRENT_NORMAL`) | Current colour/normal/texcoord must be remembered (after `glEnd` the current colour is the last vertex's, as in GL); the draw entry points are left only for fallback paths (section 7), to go through a "generic emitter" into the queue or be removed |
| Buffer objects | Yes | Only in old paths (`BTG.c`'s `useVBO` branch, `render.c`'s old stars) | `useVBO` is decided by `glCheckExtension("GL_ARB_vertex_buffer_object")` (gl4es says yes); set it true directly when native |
| Framebuffers, viewport, clear, read-back | Yes | Every frame (viewport, scissor, clear, eye canvas binding) | The eye canvases (`render.c`'s `rndEyeFramebufferEnsure`) are created through gl4es; make them native; before `glClear`/`glReadPixels`/`glBindFramebuffer`/`glFlush`/`glFinish` the queue must flush (today done by the gl4es patch and `glinc.h` macros); `glClearDepth` → `glClearDepthf`; `screenshot.c` reads back `GL_RGB`, GLES only guarantees `GL_RGBA`, so read RGBA and convert; initial viewport/scissor must be the window size (`render.c` already does this) |
| Queries | Partly | Many per frame (the new paths read 10-25 values per queued item, section 5) | All answered from our own structure. Parameters used are below |
| Shaders (stage B) | Yes | Only with `debug.hw.rlnative=0` (the stage B path) | Stage B's programs are compiled through gl4es (GLSL 1.20 rewritten by gl4es); without gl4es the stage B path is meaningless, delete it |
| gl4es patch hooks | — | Every frame | See section 6 |

**Parameters used with `glGet*`** (all must be answerable; site counts in parentheses):
- `glGetFloatv`: `GL_MODELVIEW_MATRIX`(25), `GL_PROJECTION_MATRIX`(18), `GL_LINE_WIDTH`(15), `GL_CURRENT_TEXTURE_COORDS`(4), `GL_POINT_SIZE`(3), `GL_LIGHT_MODEL_AMBIENT`(3), `GL_CURRENT_COLOR`(3), `GL_COLOR_CLEAR_VALUE`(3), `GL_ALPHA_TEST_REF`(2), `GL_CURRENT_NORMAL`(1)
- `glGetIntegerv`: `GL_VIEWPORT`(9), `GL_TEXTURE_BINDING_2D`(3), `GL_SCISSOR_BOX`(3), `GL_MATRIX_MODE`(3), `GL_BLEND_SRC`(3), `GL_BLEND_DST`(3), `GL_LIGHT_MODEL_TWO_SIDE`(2), `GL_DEPTH_FUNC`(2), `GL_ALPHA_TEST_FUNC`(2), `GL_FRONT_FACE`(1)
- `glGetBooleanv`: `GL_DEPTH_WRITEMASK`(9), `GL_COLOR_WRITEMASK`(2), `GL_LIGHT_MODEL_TWO_SIDE`(1)
- `glIsEnabled`: `GL_BLEND`(15), `GL_CULL_FACE`(13), `GL_TEXTURE_2D`(9), `GL_LIGHTING`(8), `GL_FOG`(8), `GL_ALPHA_TEST`(8), `GL_LIGHT0 + i`(5), `GL_DEPTH_TEST`(5), `GL_SCISSOR_TEST`(3), `GL_CLIP_PLANE0`(3), `GL_RESCALE_NORMAL`(2), `GL_NORMALIZE`(2), `GL_COLOR_MATERIAL`(2), `GL_VERTEX_ARRAY`(1), `GL_LINE_SMOOTH`(1)
- `glGetLightfv`: `GL_POSITION`, `GL_AMBIENT`, `GL_DIFFUSE`, `GL_SPECULAR`, `GL_SPOT_CUTOFF`; `glGetMaterialfv`: front and back `GL_AMBIENT`/`GL_DIFFUSE`/`GL_SPECULAR`/`GL_EMISSION`/`GL_SHININESS`; `glGetClipPlane(GL_CLIP_PLANE0)`; `glGetTexLevelParameteriv(GL_TEXTURE_INTERNAL_FORMAT)`
- `rndStateSaveTable` (`render.c`'s `RND_GL_STATE_DEBUG`) exists only in debug-assert builds, which currently don't compile under GLES (already noted in CLAUDE.md); not counted.

**Parameters used when setting**: `glLightfv` only `GL_POSITION/AMBIENT/DIFFUSE/SPECULAR` of `GL_LIGHT0/1`; `glLightModelf(v)` only `GL_LIGHT_MODEL_TWO_SIDE`, `GL_LIGHT_MODEL_AMBIENT`; `glMaterialfv` only `GL_AMBIENT/DIFFUSE/SPECULAR` (`face` variable); fog only `GL_FOG_MODE`(`GL_LINEAR`), `GL_FOG_DENSITY`, `GL_FOG_COLOR` (plus a `glFogi(P, V)` macro); `glBlendFunc` only `SRC_ALPHA/ONE_MINUS_SRC_ALPHA`, `SRC_ALPHA/ONE`, `ONE/ONE_MINUS_SRC_ALPHA`; `glDepthFunc` only `GL_LEQUAL`, `GL_GREATER` (default `GL_LESS`); `glAlphaFunc` only `GL_GREATER`; `glShadeModel` `GL_SMOOTH`/`GL_FLAT`; `glTexParameteri` only MIN/MAG filters and S/T wrapping.

## 4. GL that already bypasses gl4es

| Where | What |
|---|---|
| `rlayer.c`'s `rlN` (dlopen of `libGLESv2.so`) | 26: programs, buffers, VAOs, attributes, uniforms, `DrawArrays(Instanced)`, `Viewport`, `Enable/Disable`, `GetIntegerv` |
| `xr.c`'s `raw_` (dlsym) | 16: framebuffers (create, bind, attach, check, `BlitFramebuffer`), `GetIntegerv/IsEnabled/Enable/Disable/GetString/GetFloatv/GetBooleanv`, `ClearColor/Clear/Scissor/ColorMask`; blits the window framebuffer and the eye canvases into the OpenXR swapchains, with sRGB writes turned off and then restored |
| EGL linked directly by `xr.c` | `eglGetCurrentDisplay/Context`, `eglQueryContext`, `eglChooseConfig` (for OpenXR's graphics binding) |

These need no change; the state layer's "driver backend" can reuse `rlN` directly (adding the missing entry points). `xr.c`'s blit restores the driver state it changes by itself, without the state layer, so the state layer's cache is unaffected (it restores the original values).

## 5. Runtime frequency (estimated, not measured)

The headset was not connected this time. Estimated from code paths ("read" means one `glGet*`/`glIsEnabled`):

| Source | Calls each time | Items per frame (recorded in stage D) | Estimate per frame |
|---|---|---|---|
| 2D queueing (`rlp2DBegin` + `rlpBegin`) | about 14 + 10 reads | Mission 16 select-all + tactical overlay: 1137 primitives + 545 glyphs (glyphs in batches of ≤128); HUD without screens: 1 + 55 | select-all about 28,000 reads; normally about 1-2 thousand |
| 3D queueing (`rlpBegin` + `rlpStateNow` + modelview read-back) | about 15-20 reads | Big battle per frame: about 100 particle system items, about 1100 lines, about 100-160 primitives like nav lights/bullets | thousands |
| Queue flush (`rlPartFlush`) | 13 reads + 10-20 sets (through gl4es) + one `realize_textures` per texture change | 45-62 per frame | about 1.5-2 thousand |
| Ship batches (`rlmesh.c`) | per group per material run: the game sets the material through gl4es (enables, texture, blending) + matrix read-back | big battle about 65 groups | hundreds |
| The game's own matrices and enables | about 3-10 matrix calls + several enables per render list object | about 400 objects per eye pass | thousands |
| Planets (`rlMeshWorldRender`) | about 40 reads per material run (lights, materials) | 2 × 7 runs | about 500 |

Magnitude: normally a few thousand to 10,000 state calls per frame, 30-40 thousand with select-all + tactical overlay. gl4es's `glGet*` itself isn't expensive (a table lookup), but each call goes through its entry point (`FLUSH_BEGINEND` checks, etc.); reading a structure directly makes this cost basically disappear. E-1 will give measured numbers (per category, per frame).

## 6. gl4es behaviour the new paths depend on

| Dependency | Where | After removing gl4es |
|---|---|---|
| State read-back (matrices, enables, blending, depth, lights, materials, clip plane, current colour/texcoord, viewport, scissor, texture format) | `rlayer.c`'s `rlCurrentMatrices`, `rlpart.c` (about 90 sites), `rlmesh.c` (about 30 sites), `rlbg.c`; the game itself: `PiePlate.c`, `Clipper.c`, `Sensors.c`, `prim2d.c`, `render.c`, etc. | Answered directly from the state layer's structure (`rls` functions, or keep the `glGet*` names routed there by macros) |
| Deferred texture binding | `gl4es_xrNativeTextures` (gl4es's `realize_textures`) → `rlNativeTextures` | The state layer's `glBindTexture` passes through directly (with a cache); `rlNativeTextures` just returns 0 |
| Program restore | `gl4es_xrNativeEnd` (puts back the program gl4es believes is bound), `gl4es_xrFlushPending` (draws out pending batches) | Not needed (there are no other programs); `rlNativeBegin/End` only handle the VAO |
| Queue submit timing | The patch's `gl4es_xrBeforeDraw` (gl4es's 18 draw entry points + `glClear`, `glReadPixels`, `glBlitFramebuffer`); `glinc.h` macros (flush before deleting/uploading textures, binding framebuffers, `glFlush/glFinish`) | The state layer calls `rlPartFlush` in those entry points (no function pointer hook needed any more) |
| Both eyes in one pass: right-eye projection map | The patch's `gl4es_xrStereoMap/Lookup` (`render.c` 5 + 4 sites, `Clipper.c` 2 sites) | Table moves into `render.c` (`rndXrStereoRight` already wraps it) |
| Both eyes in one pass: gl4es's repeated draw | The patch's `gl4es_xrStereoBegin/End/Suspend` | Not needed without gl4es draws; fallback paths go through the queue, which draws both eyes itself |
| Draw count | `gl4es_xrDrawCount` | Becomes the state layer's "fallback draw" count (same `perf` line) |
| Attribute slot restrictions | `rlmesh.c` uses 1/6/7 and clears them (gl4es's fixed-function arrays use 0/2/3/4/5/8+) | Gone, can be ignored (keeping it does no harm) |
| Eye canvases | `render.c`'s `rndEyeFramebufferEnsure` creates them through gl4es ("so its state tracking stays right") | Created straight through the driver; binding goes through the state layer (it remembers the current framebuffer) |
| Context | `initialize_gl4es()` must run before SDL creates the context (after its hardware probe no context is current) | Deleted; SDL creates the ES 3.0 context as before |
| Extension string | `render.c` decides `useVBO` from `GL_ARB_vertex_buffer_object` | Simply true when native |
| Headers | `glinc.h` includes gl4es's `GL/gl.h`/`glext.h` (desktop constants, `GLdouble`) | Our own compatibility header: the NDK's `GLES3/gl3.h` + the desktop constants used (about 120: `GL_QUADS`, `GL_LIGHTING`, `GL_MODELVIEW`, etc.) + `typedef double GLdouble` |
| `rlN` is already native | `rlayer.c` | Unchanged; add the entry points the state layer needs (`BlendFunc`, `DepthFunc`, `DepthMask`, `ColorMask`, `CullFace`, `LineWidth`, `Scissor`, `Clear*`, textures, framebuffers, `ReadPixels`, etc., about 30) |
| sRGB/blit | `xr.c` is already native | Unchanged |

## 7. Old paths still in the code that would draw through gl4es when reached

D-8's acceptance listed them. Without gl4es nothing executes them; handle them in three groups:

| Group | Examples | Recommendation |
|---|---|---|
| Old paths when a migration switch is off | `debug.hw.rlpart/rlbg/rlprim/rl2d/rlui/rlnis/rlneb/rlplanet/rlsm/rlbatch/rlnative=0`: `Particle.c`, `Trails.c`, `Mesh.c`, `prim2d.c`, `prim3d.c`, `font.c`, `mouse.c`, `BTG.c`, `render.c`'s old stars, `HorseRace.c`, `FEReg.c`, `HS.c`, `Nebulae.c`, `Clouds.c` | The state layer's **generic emitter**: `glBegin/glVertex/glEnd` and client-array `glDrawArrays/glDrawElements/glArrayElement` collect vertices and hand them to the queue (D-8's immediate-mode recorder `rlPartImm*` already has this shape). That way the switches still work for comparison with the native backend (old path = the game's original immediate-mode code + generic emitter). Decide at the end of stage E whether to delete the switches |
| Fallbacks when the queue refuses (rare) | Lit billboards (`glow32`, under 1 a frame); 2D lines with `GL_LINE_SMOOTH`; planets with colour material/fog/point lights; lightning with fog on (missions with fog); `GL_DECAL`/`GL_BLEND` texture environments; blend functions other than the game's two | Add to the generic emitter: per-vertex CPU lighting (generalizing `rlPart2DLitBegin`'s formula), linear fog (one uniform in the shader, or on the CPU), smooth lines drawn as plain lines (gl4es doesn't smooth either); the rest logged and counted (`perf` line); skip whatever measures as 0 |
| Unreachable or compiled out | `Mesh.c`'s debug points, `g_WireframeHack` (`glPolygonMode`, never set true), `ColPick.c`'s `CP_VISUALIZE_CURVES`, `font.c`/`mouse.c`'s `glDrawPixels`/`glRasterPos2f` branches (non-textured font/cursor), `Animatic.c`/`avi.c` (Android `-Dmovies=false`), the stage B shader path (`rlnative=0`) | Compiled out or empty implementations + a log under the native backend; delete the stage B path |
| States never reached so far | Game over/victory screens (go through `prim2d.c`/fonts, already in the queue), NIS static in the headset (already changed), the cinema debug path | Go through the native backend's fallback count (per source line, like `debug.hw.glsites`) once in E-6; cinema is either tested once or deleted (since 2026-12-08 the maintainer no longer treats it as a way to play) |

## 8. Mac: ANGLE feasibility (tested on this machine 2026-12-10)

- Homebrew has no ANGLE package (`brew search angle` finds only unrelated things). But this machine already has prebuilt ANGLE dynamic libraries (BSD licence, may be redistributed with an app): the Android emulator's `~/Library/Android/sdk/emulator/lib64/gles_angle/` (arm64, ANGLE 2.1.1 `fbf66f49`), Steam/Epic's CEF (universal, ANGLE 2.1.23105 `5d4df51d`).
- Test program (in a scratch directory, not committed): Homebrew's sdl2-compat (SDL3 underneath) + `SDL_OPENGL_ES_DRIVER=1`, `SDL_EGL_LIBRARY`/`SDL_OPENGL_LIBRARY` pointing at ANGLE's `libEGL.dylib`/`libGLESv2.dylib`, creating an ES 3.0 context on a hidden window: **success**. The default is ANGLE's GL backend (`OpenGL 4.1 Metal`, i.e. Apple's GL); with `ANGLE_DEFAULT_PLATFORM=metal` it is `ANGLE Metal Renderer: Apple M3 Pro`. Both versions report `OpenGL ES 3.0.0`, `GLSL ES 3.00`.
- Extensions: `GL_EXT_texture_filter_anisotropic`, `GL_ANGLE_multi_draw`, `GL_EXT_sRGB_write_control` are present; `GL_EXT_clip_cull_distance` is **missing** in both versions; the newer CEF one has `GL_ANGLE_clip_cull_distance` (same feature, different extension name). Our shaders use `GL_EXT_clip_cull_distance`: the Mac doesn't need both eyes in one pass, but the hyperspace cut (`gl_ClipDistance[2]`) needs it, so the header must pick by extension name; without it (older version) take the unclipped fallback (same as stage B).
- What the Mac build needs: a meson option (e.g. `-Dmac_renderer=angle|desktopgl`); `render.c` creating an ES 3.0 context on the Mac (same as the Android branch); a fixed source for the ANGLE dynamic libraries (suggest a script taking them from a fixed-version CEF minimal distribution, or building once with depot_tools, kept in `deps/`); `build-mac.sh --run` setting the library path (or putting them next to the executable + rpath); `rlN` loaded with `SDL_GL_GetProcAddress` (no more dlopen of `libGLESv2.so`); GLSL dialect header for ES 3.00.
- Pros: the Mac can run the same new paths as the headset (`rlpart.c`, `rlmesh.c`, `rlbg.c` currently only run on Android), and `/debugScreenshots` can compare directly; cons: one more binary dependency, and the Mac's desktop GL 2.1 reference baseline is either kept as a second build or dropped.
- The alternative is keeping desktop GL on the Mac: the state layer's driver backend on the Mac talks to Apple's GL 4.1 core profile (GLSL 410, needs VAOs, has `gl_ClipDistance` natively). Similar effort (one more dialect header and loader), but the Mac doesn't run the same driver interface as the headset, losing "what the Mac shows is what the headset does". **Recommend ANGLE (Metal backend)**; keep the desktop GL build as a reference during stage E, and decide at the end of stage E whether to delete it.

## 9. State layer design (recommendation)

**Files**: `src/SDL/rlstate.c/.h` (shared by Mac and Android); `src/SDL/rlgl.h` (compatibility header: the driver's GLES 3 header + the desktop constants the game uses and `GLdouble`).

**Hook-up**: in `glinc.h`, `#define glXxx rlsXxx` for the roughly 90 non-shader entry points the game uses (`rlstate.c` itself doesn't include these macros). Don't export `glXxx` symbols (gl4es does that today, which works, but macros are clearer and don't clash with the Mac's ANGLE/desktop GL symbols). The draw entry points like `glBegin/glDrawArrays`, `glClear`, `glReadPixels`, `glBindFramebuffer`, `glFlush` go through it too, replacing the gl4es patch's `gl4es_xrBeforeDraw` and `glinc.h`'s existing flush macros.

**Backends** (chosen at startup; both in the same APK during the transition):
1. `gl4es`: remember the state, then forward it unchanged to gl4es (current behaviour). In verify mode every `glGet*` asks both sides, compares, and uses gl4es's answer (`debug.hw.rlsverify`).
2. `driver`: state GLES has is passed straight to the driver (through `rlN`, not re-sent when unchanged); state GLES doesn't have is only remembered; draw entry points go to the generic emitter. System property `debug.hw.gl4es=1` selects the gl4es backend again (read at startup, not switched while running: the two backends' driver state caches must not mix).

**State contents** (struct `rlsState`; readers read the fields directly):
- Matrices: modelview stack (depth 32), projection stack (depth 4), current mode; every change marks it "dirty"; a new path fetching a matrix is a copy (later, a version number could skip repeated uploads). `glFrustum/glOrtho/glRotatef/glScalef/glTranslatef/glMultMatrixf` formulas as in gl4es (single precision), to stay pixel-identical with today.
- Enables: a bit set covering every capability listed in section 3 (including the ones GLES lacks and the client arrays).
- Raster state: blending (enable + source/destination), depth (test, function, writes), colour write mask, culling (enable, `glCullFace`, front face), alpha test (function, reference), line width, point size, shade model, viewport, scissor (enable, box), clear colour/depth.
- Current attributes: colour, normal, texcoord (set outside `glBegin`, and those left after `glEnd`).
- Lighting: lights 0-7 (eye-space position, ambient/diffuse/specular, spot cutoff, GL defaults), light model (ambient, two-sided), front and back materials (ambient, diffuse, specular, emission, shininess).
- Fog: mode, density, start/end, colour. Clip plane 0 (eye space).
- Textures: current binding (unit 0), texture environment mode; one record per texture (a small hash table keyed by the driver texture name): internal format (to answer `GL_TEXTURE_INTERNAL_FORMAT`), width and height. On upload: `GL_RGB` internal format + RGBA data has its alpha stripped on the CPU into RGB (as gl4es does), everything else unchanged; `GL_TEXTURE_MAX_ANISOTROPY_EXT` only sent when the extension exists; `glGetTexImage` via a temporary framebuffer + `glReadPixels`.
- Framebuffer: current binding (eye canvas / 0). The eye canvases are created by `render.c` straight through the driver; binding goes through the state layer.

**How the new paths read it**: `glGet*`/`glIsEnabled` in `rlpart.c`, `rlmesh.c`, `rlbg.c`, `rlayer.c` become reads of `rlsState` fields (`rlsGet()->blendSrc` and the like); the game's own read-backs (`PiePlate.c`, `Clipper.c`, `Sensors.c`, `prim2d.c`, etc.) keep the `glGet*` form and are answered by the state layer through macros. `rlPartFlush` sets state through the state layer's "send and remember" functions and no longer reads back and restores on exit: the state layer knows the game's values, and at the end of a flush only what was changed is restored. `rlNativeTextures` returns 0; `rlNativeBegin/End` only handle the VAO.

**Generic emitter**: `glBegin..glEnd` and client-array draws collect vertices (position, colour, texcoord, normal) and hand them to the queue with the state of that moment (the 2D/3D entry points exist; `rlPartImm*`'s strip/fan/loop splitting logic is reused). What the queue doesn't accept (lighting, fog, other texture environments) is added or counted as in section 7. Under the gl4es backend it still goes to gl4es.

**Size estimate**: `rlstate.c` about 1500-2000 lines (state and queries about 800, textures about 300, matrices about 200, generic emitter about 400, verification about 200).
