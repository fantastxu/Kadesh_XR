#ifndef ___XR_H
#define ___XR_H

#ifdef HW_ENABLE_XR

// Start OpenXR on the current (SDL-created, GLES 3) context. Returns 0 on failure; the game
// then keeps presenting to its window as before.
int xrStartup(void);

// Frame protocol, driven by rndRenderTask (render.c):
//   n = xrFrameBegin()            wait for / begin the XR frame, update input; n = passes to draw
//   for each pass < n-1:          draw, then xrPassEnd(pass) copies the window framebuffer
//   rndFlush -> xrPresentFrame(1) copies the last pass and submits the frame
//   xrFrameFinish()               submits the frame if the flush was skipped
// xrPresentFrame(0) is a flush outside the task (rndClear etc.) and presents a frame of its own.
// Both return non-zero when XR owns presentation (the caller must not swap the window).
int xrFrameBegin(void);
void xrPassEnd(int pass);
int xrPresentFrame(int taskFrame);
void xrFrameFinish(void);

#endif

#endif
