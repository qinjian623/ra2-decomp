// SPDX-License-Identifier: GPL-3.0-or-later
#include "always.h"
#include "geometry.h"
#include "object.h"
#include "layer.h"
#include "swizzle.h"
#include "memory_stream.h"
#include <comdef.h>
#include <cstdio>

// LayerClass's vtable references the comparison even on an unsorted load.
// Keep the comparison local to avoid bringing in game startup via object.cpp.
bool ObjectClass::operator>(ObjectClass const &other) const
{
    return Sort_Y() > other.Sort_Y();
}

static bool check_layer(LONG_PTR first, LONG_PTR second)
{
    // LayerClass stores the simulation list and each display layer. Verify
    // both the aliases and the first field *after* a variable-length list.
    constexpr int entries = 48;
    constexpr unsigned trailer = 0x12345678;
    auto old_a = reinterpret_cast<ObjectClass *>(first);
    auto old_b = reinterpret_cast<ObjectClass *>(second);
    auto new_a = reinterpret_cast<ObjectClass *>(first + 0x100);
    auto new_b = reinterpret_cast<ObjectClass *>(second + 0x100);
    LayerClass source, loaded;
    for (int i = 0; i < entries; ++i)
        if (!source.Add(i % 2 ? old_a : old_b)) return false;
    IStreamPtr stream;
    unsigned marker = 0;
    if (ra2::storage::memory_stream(&stream) != S_OK || source.Save(stream) != S_OK ||
        stream->Write(&trailer, sizeof(trailer), nullptr) != S_OK ||
        stream->Seek({}, STREAM_SEEK_SET, nullptr) != S_OK ||
        loaded.Load(stream) != S_OK || loaded.Count() != entries ||
        stream->Read(&marker, sizeof(marker), nullptr) != S_OK || marker != trailer ||
        Swizzler.Here_I_Am(first, new_a) != S_OK || Swizzler.Here_I_Am(second, new_b) != S_OK ||
        Swizzler.Reset() != S_OK)
        return false;
    for (int i = 0; i < entries; ++i)
        if (loaded[i] != (i % 2 ? new_a : new_b)) return false;
    return true;
}

int main()
{
    // A save can contain two different objects with the same low 32 bits.
    // These values are saved identifiers only, never dereferenced.
    constexpr LONG_PTR first = 0x12345678a0LL, second = 0x22345678a0LL;
    int a, b, bytes = 0;
    LONG_PTR id = 0;
    void *one = reinterpret_cast<void *>(first);
    void *two = reinterpret_cast<void *>(second);
    void *alias = two;
    void *empty = nullptr;
    if (Swizzler.Get_Save_Size(&bytes) != S_OK || bytes != sizeof(void *) ||
        Swizzler.Fetch_Swizzle_ID(one, &id) != S_OK || id != first ||
        Swizzler.Swizzle(&two) != S_OK || Swizzler.Swizzle(&one) != S_OK ||
        Swizzler.Swizzle(&alias) != S_OK || Swizzler.Swizzle(&empty) != S_OK ||
        one || two || alias || empty ||
        Swizzler.Here_I_Am(first, &a) != S_OK || Swizzler.Here_I_Am(second, &b) != S_OK ||
        Swizzler.Reset() != S_OK || one != &a || two != &b || alias != &b || empty) {
        std::fputs("Failed to restore 64-bit saved object references\n", stderr);
        return 1;
    }
    if (!check_layer(first, second)) {
        std::fputs("Failed to restore saved layer or following field\n", stderr);
        return 1;
    }
    std::puts("64-bit saved object references and display layer stream passed");
}
