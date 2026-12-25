# SPDX-License-Identifier: GPL-3.0-or-later
"""Route the staged Apple port's drawing surfaces to shared Metal storage."""
from pathlib import Path


def change(tree, file, pairs):
    path = tree / file
    text = path.read_bytes().decode("latin1")
    for before, after in pairs:
        if text.count(before) != 1:
            raise RuntimeError(f"{path}: expected one occurrence of {before!r}")
        text = text.replace(before, after)
    path.write_bytes(text.encode("latin1"))


def apply(tree: Path):
    change(tree, "include/bsurface.h", [
        ('#include "buff.h"', '#include "metal_pixels.h"\n#include "buff.h"'),
        ('Buff(buffer, width * height * bbp)', '''Pixels(ra2::gpu::own_pixels(buffer, width, height, bbp)),
            Buff(buffer ? buffer : Pixels.get(), width * height * bbp)'''),
        ('Buffer Buff;', 'std::shared_ptr<void> Pixels;\n        Buffer Buff;'),
        ('BASECLASS::Lock();', 'BASECLASS::Lock();\n            ra2::gpu::touch(Buff.Get_Buffer());'),
    ])
    change(tree, "src/dsurface.cpp", [
        ('#include "dsurface.h"', '#include "dsurface.h"\n#include "metal_batch.h"'),
        ('BASECLASS::Lock();', 'ra2::gpu::touch(LockPtr);\n    BASECLASS::Lock();'),
    ])
    change(tree, "src/xsurface.cpp", [
        ('#include "xsurface.h"', '#include "xsurface.h"\n#include "surface_ops.h"'),
        ('void * buffer = Lock(crect.Top_Left());\n\tif (buffer != NULL) {',
         '''ra2::gpu::Verify compare;
    void * buffer = ra2::gpu::lock_for_draw(*this, crect.Top_Left());
    if (buffer != NULL) {
        if (ra2::gpu::active()) {
            if (ra2::gpu::fill(buffer, pitch, Bytes_Per_Pixel(), width, height, color)) {
                if (!ra2::gpu::verifying()) { Unlock(); return true; }
            } else ra2::gpu::fallback(ra2::gpu::Family::surface);
        }'''),
        ('void * buffer = Lock(start);\n\tif (buffer != NULL) {',
         '''ra2::gpu::Verify compare;
    void * buffer = ra2::gpu::lock_for_draw(*this, start);
    if (buffer != NULL) {
        if (ra2::gpu::active()) {
            int dy = end.Y - start.Y;
            char *top = (char *)buffer + (dy < 0 ? dy * Stride() : 0);
            if (ra2::gpu::line(top, Stride(), bpp, end.X - start.X, dy, color)) {
                if (!ra2::gpu::verifying()) { Unlock(); return true; }
            } else ra2::gpu::fallback(ra2::gpu::Family::surface);
        }'''),
        ('void *ptr = Lock(start);\n\n\tif (ptr != NULL) {',
         '''ra2::gpu::Verify compare;
    void *ptr = ra2::gpu::lock_for_draw(*this, start);
    if (ptr != NULL) {
        if (ra2::gpu::active()) {
            int dx = end.X - start.X, dy = end.Y - start.Y;
            char *top = (char *)ptr + (dy < 0 ? dy * Stride() : 0);
            if (ra2::gpu::line(top, Stride(), bpp, dx, dy, color, pattern, offset, initial_offset)) {
                if (!ra2::gpu::verifying()) {
                    int steps = (dx > abs(dy) ? dx : abs(dy)) + (!dx || !dy);
                    Unlock();
                    return ((offset + (steps - 1) * initial_offset) & 15) + initial_offset;
                }
            } else ra2::gpu::fallback(ra2::gpu::Family::surface);
        }'''),
        ('int color)\n{\n\tvoid * pointer = Lock(point);\n\tif (pointer != NULL) {',
         '''int color)
{
    ra2::gpu::Verify compare;
    void * pointer = ra2::gpu::lock_for_draw(*this, point);
    if (pointer != NULL) {
        if (ra2::gpu::active()) {
            if (ra2::gpu::fill(pointer, Stride(), Bytes_Per_Pixel(), 1, 1, color)) {
                if (!ra2::gpu::verifying()) { Unlock(); return true; }
            } else ra2::gpu::fallback(ra2::gpu::Family::surface);
        }'''),
        ('if (rect.Is_Point_Within(point)) {\n\t\tvoid *buffptr = Lock(point);\n\n\t\tif (buffptr != NULL) {\n\t\t\tif (Bytes_Per_Pixel() == 2) {\n\t\t\t\t*static_cast<unsigned short *>(buffptr) = color;',
         '''if (rect.Is_Point_Within(point)) {
        if (ra2::gpu::active()) return XSurface::Put_Pixel(point, color);
        void *buffptr = Lock(point);
        if (buffptr != NULL) {
            if (Bytes_Per_Pixel() == 2) {
                *static_cast<unsigned short *>(buffptr) = color;'''),
    ])
    change(tree, "src/dsurface.cpp", [
        ('#include "metal_batch.h"', '#include "surface_ops.h"'),
        ('unsigned short *ptr = (unsigned short *)Lock(cliprect.Top_Left());',
         '''ra2::gpu::Verify compare;
    unsigned short *ptr = (unsigned short *)ra2::gpu::lock_for_draw(*this, cliprect.Top_Left());'''),
        ('unsigned short c1 = Build_Hicolor_Pixel(color.Get_Red(), color.Get_Green(), color.Get_Blue());',
         '''unsigned short c1 = Build_Hicolor_Pixel(color.Get_Red(), color.Get_Green(), color.Get_Blue());
    if (ra2::gpu::active()) {
        if (ra2::gpu::fill(ptr, Stride(), 2, cliprect.Width, cliprect.Height, c1, opacity)) {
            if (!ra2::gpu::verifying()) { Unlock(); return true; }
        } else ra2::gpu::fallback(ra2::gpu::Family::surface);
    }'''),
    ])
