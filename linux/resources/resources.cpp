// SPDX-License-Identifier: GPL-3.0-or-later
#include "resources.h"
#include <cstdint>
#include <cstring>
#include <strings.h>
#include <windows.h>
#include <winver.h>

namespace {
using ra2::resources::Control;
using ra2::resources::Dialog;

struct Entry {
    unsigned type, id, offset, size;
    int dialog_index;
};

struct VersionField {
    const char* path;
    unsigned offset, size;
};

#include "gamemd.inc"

bool valid_module(HMODULE module)
{
    if (!module || module == GetModuleHandleA(nullptr))
        return true;
    SetLastError(ERROR_MOD_NOT_FOUND);
    return false;
}

// gamemd.rc uses numeric resource IDs. Win32 accepts MAKEINTRESOURCE and
// the equivalent decimal spelling such as "#226".
int ordinal(const char *value)
{
    auto id = reinterpret_cast<std::uintptr_t>(value);
    if (id <= 0xffff)
        return static_cast<int>(id);
    if (*value++ != '#' || !*value)
        return -1;
    int result = 0;
    while (*value) {
        if (*value < '0' || *value > '9')
            return -1;
        result = result * 10 + *value++ - '0';
        if (result > 0xffff)
            return -1;
    }
    return result;
}

const Entry *from_data(const void *data)
{
    for (const auto &item : resources)
        if (data == blob + item.offset)
            return &item;
    return nullptr;
}

const Entry *from_handle(HRSRC resource)
{
    for (const auto &item : resources)
        if (static_cast<const void *>(resource) == &item)
            return &item;
    SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
    return nullptr;
}
} // namespace

const ra2::resources::Dialog *ra2::resources::dialog(const void *data)
{
    const auto *item = from_data(data);
    return item && item->dialog_index >= 0 ? &dialogs[item->dialog_index] : nullptr;
}

extern "C" {
size_t ra2_resource_size(const void *data)
{
    const auto *item = from_data(data);
    return item ? item->size : 0;
}

HRSRC WINAPI FindResourceA(HMODULE module, LPCSTR name, LPCSTR type)
{
    if (!valid_module(module))
        return nullptr;
    unsigned key = ordinal(type), id = ordinal(name);
    bool found_type = false;
    for (const auto &item : resources) {
        if (item.type != key)
            continue;
        found_type = true;
        if (item.id == id)
            return reinterpret_cast<HRSRC>(const_cast<Entry *>(&item));
    }
    SetLastError(found_type ? ERROR_RESOURCE_NAME_NOT_FOUND : ERROR_RESOURCE_TYPE_NOT_FOUND);
    return nullptr;
}

DWORD WINAPI SizeofResource(HMODULE module, HRSRC resource)
{
    const auto *item = valid_module(module) ? from_handle(resource) : nullptr;
    return item ? item->size : 0;
}

HGLOBAL WINAPI LoadResource(HMODULE module, HRSRC resource)
{
    const auto *item = valid_module(module) ? from_handle(resource) : nullptr;
    return item ? reinterpret_cast<HGLOBAL>(const_cast<unsigned char *>(blob + item->offset)) : nullptr;
}

void *WINAPI LockResource(HGLOBAL loaded)
{
    if (from_data(loaded))
        return loaded;
    SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
    return nullptr;
}

DWORD WINAPI GetFileVersionInfoSizeA(LPCSTR name, DWORD* handle)
{
    if (handle) *handle = 0;
    char path[MAX_PATH];
    if (name && GetModuleFileNameA(nullptr, path, sizeof(path)) && !strcasecmp(path, name))
        return sizeof(version_data);
    SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
    return 0;
}

BOOL WINAPI GetFileVersionInfoA(LPCSTR name, DWORD, DWORD size, void* block)
{
    if (!GetFileVersionInfoSizeA(name, nullptr)) return FALSE;
    if (!block || size < sizeof(version_data)) {
        SetLastError(block ? ERROR_INSUFFICIENT_BUFFER : ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    std::memcpy(block, version_data, sizeof(version_data));
    return TRUE;
}

BOOL WINAPI VerQueryValueA(const void* block, LPCSTR query, void** value, UINT* length)
{
    if (value) *value = nullptr;
    if (length) *length = 0;
    if (!block || !query || !value || !length) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    // This module only implements queries on its own GetFileVersionInfoA result.
    if (!std::memcmp(block, version_data, sizeof(WORD))) {
        for (const auto& field : version_fields) {
            if (strcasecmp(query, field.path)) continue;
            *value = static_cast<unsigned char*>(const_cast<void*>(block)) + field.offset;
            *length = field.size;
            return TRUE;
        }
    }
    SetLastError(ERROR_RESOURCE_DATA_NOT_FOUND);
    return FALSE;
}
} // extern "C"
