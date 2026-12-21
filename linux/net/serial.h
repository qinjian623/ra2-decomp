// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>

namespace ra2::serial
{
// Only the overlapped, exclusive device opens used by WinModemClass.
bool is_port(const char *name);
HANDLE open(const char *name);
BOOL read(HANDLE key, void *buffer, DWORD size, DWORD *count, OVERLAPPED *overlap);
BOOL write(HANDLE key, const void *buffer, DWORD size, DWORD *count, OVERLAPPED *overlap);
} // namespace ra2::serial
