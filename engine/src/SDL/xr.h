#ifndef ___XR_H
#define ___XR_H

#ifdef HW_ENABLE_XR

// Start OpenXR on the current (SDL-created, GLES 3) context. Returns 0 on failure; the game
// then keeps presenting to its window as before.
int xrStartup(void);

// Call at the end of each rendered frame, after glFlush. Copies the window framebuffer onto the
// virtual screen and submits it, and turns controller input into mouse events.
// Returns non-zero when XR owns presentation (the caller must not swap the window).
int xrPresentFrame(void);

#endif

#endif
