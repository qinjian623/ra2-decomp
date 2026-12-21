// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <ole2.h>

namespace ra2::storage
{
// Seekable, writable IStream backed by the same bounded buffer as a document
// stream. The last Release discards its contents without touching the disk.
HRESULT memory_stream(IStream** out) noexcept;
}
