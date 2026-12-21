// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// The pixels belong to DirectDraw and are valid only during this call.
// pitch is measured in bytes. The callback must return 1 on success.
// Null regions request a full upload. A non-null list can be empty if
// only the window's overlays need presenting.
typedef struct Ra2Region { int x, y, w, h; } Ra2Region;
typedef int (*Ra2Present)(void* userdata, const void* rgb565, int width, int height, int pitch,
                          const Ra2Region* regions, int count);

// Switch the SDL window to borderless fullscreen without changing the
// desktop's video mode. A null callback leaves this as a virtual display.
typedef int (*Ra2Fullscreen)(void* userdata, int enable);

// Group the engine's sidebar and map writes into one visible frame. Writes
// still modify the primary immediately. Menus and movies present as usual.
void ra2_ddraw_begin_frame(void);
int ra2_ddraw_end_frame(void);

// Set the software raster clock from the SDL display on the main thread.
// Unknown or invalid rates restore the 60 Hz off-screen default.
void ra2_ddraw_set_refresh(float hz);

// Call before creating the primary surface. The dimensions are the initial
// windowed resolution. Passing (0,0,nullptr,nullptr,nullptr) detaches the output.
// Returns 1 on success. With no output installed, surfaces work off-screen.
int ra2_ddraw_set_output(int width, int height, Ra2Present present, Ra2Fullscreen fullscreen, void* userdata);

// Before starting the game, exercise DSurface on the registered window.
// Returns 0 after presenting a test card, nonzero on error.
int ra2_test_dsurface(void);

#ifdef __cplusplus
}

namespace ra2::ddraw {
// A cursor change during input, sidebar and map can all update the primary.
// The outermost frame presents their combined result.
struct DisplayFrame {
    DisplayFrame() { ra2_ddraw_begin_frame(); }
    ~DisplayFrame() { ra2_ddraw_end_frame(); }
    DisplayFrame(const DisplayFrame&) = delete;
    DisplayFrame& operator=(const DisplayFrame&) = delete;
};

// DSurface locks the entire primary, even to save or draw a few cursor pixels.
// An empty rectangle marks a read-only copy of the cursor background.
class CursorPixels {
    Ra2Region bounds;
    const Ra2Region* previous;
public:
    explicit CursorPixels(Ra2Region region = {});
    ~CursorPixels();
    CursorPixels(const CursorPixels&) = delete;
    CursorPixels& operator=(const CursorPixels&) = delete;
};

// Radar transmissions can start a full-screen movie inside a battle draw.
struct ImmediateFrames {
    ImmediateFrames();
    ~ImmediateFrames();
    ImmediateFrames(const ImmediateFrames&) = delete;
    ImmediateFrames& operator=(const ImmediateFrames&) = delete;
};
}
#endif
