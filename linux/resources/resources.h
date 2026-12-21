// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stddef.h>

// The address must be the start of a resource returned by LockResource.
extern "C" size_t ra2_resource_size(const void *data);

namespace ra2::resources {
// Coordinates and sizes are in dialog units. Strings are UTF-8 and valid
// for the lifetime of the executable. A control ID of -1 becomes ~0u.
struct Control {
    unsigned style, exstyle, id;
    int x, y, width, height;
    const char *title, *class_name;
    unsigned title_id;
};

struct Dialog {
    unsigned style, exstyle, id;
    int x, y, width, height;
    const char *title, *class_name;
    unsigned count;
    const Control *controls;
    const char *font;
    unsigned font_size;
    bool extended;
};

// Returns nullptr for non-dialog resources and unrecognized pointers.
const Dialog *dialog(const void *template_ptr);
} // namespace ra2::resources
