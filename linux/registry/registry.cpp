// SPDX-License-Identifier: GPL-3.0-or-later
#include "handles.h"
#include "store.h"
#include <algorithm>
#include <cstring>
#include <ctime>
#include <winreg.h>

namespace
{
using namespace ra2::registry;
struct Key : ra2::platform::Handle {
    std::string directory;
    std::string path;
    REGSAM access = KEY_ALL_ACCESS;
};

const char *predefined(HKEY key)
{
    if (key == HKEY_CURRENT_USER)
        return "HKCU";
    if (key == HKEY_LOCAL_MACHINE)
        return "HKLM";
    if (key == HKEY_CLASSES_ROOT)
        return "HKCR";
    if (key == HKEY_USERS)
        return "HKU";
    if (key == HKEY_CURRENT_CONFIG)
        return "HKCC";
    return nullptr;
}

FILETIME now()
{
    timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    auto ticks = (ts.tv_sec + 11644473600LL) * 10000000 + ts.tv_nsec / 100;
    return {static_cast<DWORD>(ticks), static_cast<DWORD>(ticks >> 32)};
}

template <class F> LSTATUS transaction(HKEY handle, REGSAM required, bool writing, F operation)
{
    try {
        auto root = predefined(handle);
        std::shared_ptr<Key> key;
        if (root) {
            key = std::make_shared<Key>();
            key->directory = config_directory();
            key->path = root;
        } else {
            key = ra2::platform::lookup<Key>(handle);
            if (!key)
                return ERROR_INVALID_HANDLE;
        }
        if ((key->access & required) != required)
            return ERROR_ACCESS_DENIED;
        Store store;
        if (auto error = store.load(key->directory, writing))
            return error;
        // Predefined keys always exist. They contain no synthetic values.
        if (key->path.find('\\') == std::string::npos)
            store.keys.try_emplace(key->path);
        auto record = store.keys.find(key->path);
        if (record == store.keys.end())
            return ERROR_KEY_DELETED;
        return operation(*key, store, record->second);
    } catch (const std::bad_alloc &) {
        return ERROR_NOT_ENOUGH_MEMORY;
    }
}

bool child_of(const std::string &parent, const std::string &path)
{
    return path.find_last_of('\\') == parent.size() &&
           strncasecmp(parent.c_str(), path.c_str(), parent.size()) == 0;
}

LSTATUS copy_string(const std::string &str, LPSTR buffer, LPDWORD length)
{
    if (!length)
        return buffer ? ERROR_INVALID_PARAMETER : ERROR_SUCCESS;
    DWORD capacity = buffer ? *length : 0;
    *length = str.size();
    if (buffer) {
        if (capacity <= str.size())
            return ERROR_MORE_DATA;
        std::memcpy(buffer, str.c_str(), str.size() + 1);
    }
    return ERROR_SUCCESS;
}

LSTATUS open_key(HKEY parent, LPCSTR name, REGSAM access, PHKEY result, bool create,
                 LPCSTR class_name, LPDWORD disposition)
{
    if (!result)
        return ERROR_INVALID_PARAMETER;
    *result = nullptr;
    return transaction(parent, create ? KEY_CREATE_SUB_KEY : 0, create,
                       [&](const Key &base, Store &store, Record &start) -> LSTATUS {
                           std::string subkey = name ? name : "";
                           std::string path = base.path;
                           Record *record = &start;
                           bool created = false;
                           for (size_t pos = 0; pos < subkey.size();) {
                               auto end = subkey.find('\\', pos);
                               if (end == std::string::npos)
                                   end = subkey.size();
                               size_t len = end - pos;
                               if (!len || len > 255 || path.size() + len > 16383)
                                   return ERROR_INVALID_NAME;
                               path += '\\';
                               path.append(subkey, pos, len);
                               pos = end + 1;
                               auto it = store.keys.find(path);
                               if (it == store.keys.end()) {
                                   if (!create)
                                       return ERROR_FILE_NOT_FOUND;
                                   created = true;
                                   record->changed = now();
                                   it = store.keys.try_emplace(path).first;
                                   it->second.changed = record->changed;
                               }
                               record = &it->second;
                           }
                           auto key = std::make_shared<Key>();
                           key->directory = base.directory;
                           key->path = std::move(path);
                           key->access = access;
                           if (created) {
                               if (class_name)
                                   record->class_name = class_name;
                               if (auto error = store.save())
                                   return error;
                           }
                           *result = reinterpret_cast<HKEY>(ra2::platform::publish(key));
                           if (!*result)
                               return ERROR_NOT_ENOUGH_MEMORY;
                           if (disposition)
                               *disposition =
                                   created ? REG_CREATED_NEW_KEY : REG_OPENED_EXISTING_KEY;
                           return ERROR_SUCCESS;
                       });
}
} // namespace

extern "C" LSTATUS WINAPI RegCloseKey(HKEY key)
{
    if (predefined(key))
        return ERROR_SUCCESS;
    if (!ra2::platform::lookup<Key>(key))
        return ERROR_INVALID_HANDLE;
    return CloseHandle(key) ? ERROR_SUCCESS : ERROR_INVALID_HANDLE;
}

extern "C" LSTATUS WINAPI RegOpenKeyExA(HKEY parent, LPCSTR path, DWORD options, REGSAM access,
                                        PHKEY result)
{
    if (options)
        return ERROR_INVALID_PARAMETER;
    return open_key(parent, path, access, result, false, nullptr, nullptr);
}

extern "C" LSTATUS WINAPI RegCreateKeyExA(HKEY parent, LPCSTR path, DWORD reserved,
                                          LPSTR class_name, DWORD options, REGSAM access,
                                          LPSECURITY_ATTRIBUTES, PHKEY result, LPDWORD disposition)
{
    if (reserved)
        return ERROR_INVALID_PARAMETER;
    if (options != REG_OPTION_NON_VOLATILE)
        return ERROR_NOT_SUPPORTED;
    return open_key(parent, path, access, result, true, class_name, disposition);
}

extern "C" LSTATUS WINAPI RegSetValueExA(HKEY key, LPCSTR name, DWORD reserved, DWORD type,
                                         const BYTE *data, DWORD count)
{
    if (reserved || (count && !data))
        return ERROR_INVALID_PARAMETER;
    if (count > max_bytes)
        return ERROR_REGISTRY_QUOTA_LIMIT;
    return transaction(key, KEY_SET_VALUE, true, [&](const Key &, Store &store, Record &record) {
        auto &value = record.values[name ? name : ""];
        value.type = type;
        value.bytes.assign(data ? reinterpret_cast<const char *>(data) : "", count);
        record.changed = now();
        return store.save();
    });
}

extern "C" LSTATUS WINAPI RegQueryValueExA(HKEY key, LPCSTR name, LPDWORD reserved, LPDWORD type,
                                           LPBYTE data, LPDWORD count)
{
    if (reserved || (data && !count))
        return ERROR_INVALID_PARAMETER;
    return transaction(key, KEY_QUERY_VALUE, false,
                       [&](const Key &, Store &, Record &record) -> LSTATUS {
                           auto it = record.values.find(name ? name : "");
                           if (it == record.values.end())
                               return ERROR_FILE_NOT_FOUND;
                           const auto &value = it->second;
                           if (type)
                               *type = value.type;
                           if (count) {
                               DWORD capacity = data ? *count : 0;
                               *count = value.bytes.size();
                               if (data) {
                                   if (capacity < *count)
                                       return ERROR_MORE_DATA;
                                   std::memcpy(data, value.bytes.data(), *count);
                               }
                           }
                           return ERROR_SUCCESS;
                       });
}

extern "C" LSTATUS WINAPI RegDeleteValueA(HKEY key, LPCSTR name)
{
    return transaction(key, KEY_SET_VALUE, true,
                       [&](const Key &, Store &store, Record &record) -> LSTATUS {
                           if (!record.values.erase(name ? name : ""))
                               return ERROR_FILE_NOT_FOUND;
                           record.changed = now();
                           return store.save();
                       });
}

extern "C" LSTATUS WINAPI RegDeleteKeyA(HKEY key, LPCSTR subkey)
{
    if (!subkey || !*subkey)
        return ERROR_INVALID_PARAMETER;
    return transaction(key, KEY_CREATE_SUB_KEY, true,
                       [&](const Key &base, Store &store, Record &) -> LSTATUS {
                           std::string path = base.path + "\\" + subkey;
                           auto target = store.keys.find(path);
                           if (target == store.keys.end())
                               return ERROR_FILE_NOT_FOUND;
                           for (auto &[name, entry] : store.keys)
                               if (child_of(path, name))
                                   return ERROR_ACCESS_DENIED;
                           auto parent = store.keys.find(path.substr(0, path.find_last_of('\\')));
                           if (parent == store.keys.end())
                               return ERROR_BADDB;
                           parent->second.changed = now();
                           store.keys.erase(target);
                           return store.save();
                       });
}

extern "C" LSTATUS WINAPI RegEnumKeyExA(HKEY key, DWORD index, LPSTR name, LPDWORD length,
                                        LPDWORD reserved, LPSTR cls, LPDWORD cls_len,
                                        LPFILETIME time)
{
    if (!name || !length || reserved || (cls && !cls_len))
        return ERROR_INVALID_PARAMETER;
    return transaction(key, KEY_ENUMERATE_SUB_KEYS, false,
                       [&](const Key &base, Store &store, Record &) -> LSTATUS {
                           for (auto &[path, entry] : store.keys) {
                               if (!child_of(base.path, path) || index-- != 0)
                                   continue;
                               if (time)
                                   *time = entry.changed;
                               auto status =
                                   copy_string(path.substr(base.path.size() + 1), name, length);
                               if (status)
                                   return status;
                               return copy_string(entry.class_name, cls, cls_len);
                           }
                           return ERROR_NO_MORE_ITEMS;
                       });
}

extern "C" LSTATUS WINAPI RegQueryInfoKeyA(HKEY key, LPSTR cls, LPDWORD cls_len, LPDWORD reserved,
                                           LPDWORD subkeys, LPDWORD max_subkey, LPDWORD max_class,
                                           LPDWORD values, LPDWORD max_name, LPDWORD max_data,
                                           LPDWORD security, LPFILETIME time)
{
    if (reserved || (cls && !cls_len))
        return ERROR_INVALID_PARAMETER;
    return transaction(
        key, KEY_QUERY_VALUE, false, [&](const Key &base, Store &store, Record &record) {
            DWORD children = 0, longest_key = 0, longest_class = 0, longest_name = 0,
                  longest_data = 0;
            for (auto &[path, entry] : store.keys) {
                if (!child_of(base.path, path))
                    continue;
                ++children;
                longest_key = std::max<DWORD>(longest_key, path.size() - base.path.size() - 1);
                longest_class = std::max<DWORD>(longest_class, entry.class_name.size());
            }
            for (auto &[name, value] : record.values) {
                longest_name = std::max<DWORD>(longest_name, name.size());
                longest_data = std::max<DWORD>(longest_data, value.bytes.size());
            }
            if (subkeys)
                *subkeys = children;
            if (max_subkey)
                *max_subkey = longest_key;
            if (max_class)
                *max_class = longest_class;
            if (values)
                *values = record.values.size();
            if (max_name)
                *max_name = longest_name;
            if (max_data)
                *max_data = longest_data;
            if (security)
                *security = 0;
            if (time)
                *time = record.changed;
            return copy_string(record.class_name, cls, cls_len);
        });
}
