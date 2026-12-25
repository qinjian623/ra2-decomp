// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "metal_batch.h"
#include <memory>

namespace ra2::gpu {
inline std::shared_ptr<void> own_pixels(void* external, int width, int height, int pixel_size)
{
    if (!external && width > 0 && height > 0 && pixel_size > 0) {
        if (auto* pixels = allocate(std::size_t(width) * height * pixel_size))
            return {pixels, release};
    }
    return {};
}

template<class T> struct PixelAllocator {
    using value_type = T;
    using is_always_equal = std::true_type;
    PixelAllocator() = default;
    template<typename U> PixelAllocator(const PixelAllocator<U>&) {}
    T* allocate(std::size_t n) {
        if (n <= SIZE_MAX / sizeof(T))
            if (void* ptr = ra2::gpu::allocate(n * sizeof(T))) return static_cast<T*>(ptr);
        return std::allocator<T>{}.allocate(n);
    }
    void deallocate(T* p, std::size_t n) noexcept {
        if (managed(p)) release(p);
        else std::allocator<T>{}.deallocate(p, n);
    }
    template<typename U> bool operator==(const PixelAllocator<U>&) const { return true; }
    template<typename U> bool operator!=(const PixelAllocator<U>&) const { return false; }
};
}
