// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once

// Canvas16 always supplies the storage. The game owns its Buffer implementation.
class Buffer {
public:
    Buffer(void *pixels, int) : pixels_(pixels) {}
    void *Get_Buffer() const { return pixels_; }

private:
    void *pixels_;
};
