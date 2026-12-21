// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <ole2.h>

namespace ra2::storage
{
// Only for inspecting a user-selected save. A preview document exposes
// SaveVersionInfo streams only and cannot be used by the game loader.
HRESULT open_save_for_inspection(LPCOLESTR name, bool verify_contents, IStorage** out) noexcept;
} // namespace ra2::storage
