// SPDX-License-Identifier: GPL-3.0-or-later
#include <windows.h>
#include <ole2.h>
#include <oleauto.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <map>

#define RA2_WIDE_IMPLEMENTATION
#include "ra2_wide.h"

namespace {
thread_local unsigned ole_depth;

struct Entry {
    CLSID id;
    IUnknown* ptr;
    bool factory;
    bool weak;

    Entry(REFCLSID id, IUnknown* ptr, bool factory, bool weak)
        : id(id), ptr(ptr), factory(factory), weak(weak) {
        if (!weak) ptr->AddRef();
    }
    ~Entry() { if (!weak) ptr->Release(); }
};

struct Classes {
    std::mutex mutex;
    DWORD next = 0;
    std::map<DWORD, std::shared_ptr<Entry>> entries;
};

Classes& classes()
{
    static Classes table;
    return table;
}

HRESULT record(REFCLSID id, IUnknown* ptr, bool factory, bool weak, DWORD* cookie)
{
    if (!ptr || !cookie) return E_POINTER;
    *cookie = 0;
    try {
        auto entry = std::make_shared<Entry>(id, ptr, factory, weak);
        auto& table = classes();
        const std::lock_guard lock(table.mutex);
        if (table.next == UINT32_MAX) return E_OUTOFMEMORY;
        table.entries.emplace(++table.next, entry);
        *cookie = table.next;
        return S_OK;
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }
}

HRESULT erase(DWORD cookie, bool factory)
{
    std::shared_ptr<Entry> ref;
    auto& table = classes();
    const std::lock_guard lock(table.mutex);
    auto it = table.entries.find(cookie);
    if (it == table.entries.end() || it->second->factory != factory) return E_INVALIDARG;
    ref = std::move(it->second);
    table.entries.erase(it);
    return S_OK;
}

std::shared_ptr<Entry> lookup(REFCLSID id, bool factory)
{
    auto& table = classes();
    const std::lock_guard lock(table.mutex);
    for (auto it = table.entries.rbegin(); it != table.entries.rend(); ++it)
        if (it->second->factory == factory && it->second->id == id)
            return it->second;
    return {};
}
} // namespace

HRESULT WINAPI OleInitialize(void* reserved)
{
    if (reserved) return E_INVALIDARG;
    return ole_depth++ == 0 ? S_OK : S_FALSE;
}

void WINAPI OleUninitialize() { if (ole_depth) --ole_depth; }

HRESULT WINAPI CoRegisterClassObject(REFCLSID id, IUnknown* ptr, DWORD context, DWORD flags, DWORD* cookie)
{
    if (!(context & CLSCTX_INPROC_SERVER) || flags != REGCLS_MULTIPLEUSE) return E_NOTIMPL;
    return record(id, ptr, true, false, cookie);
}

HRESULT WINAPI CoRevokeClassObject(DWORD cookie) { return erase(cookie, true); }

HRESULT WINAPI RegisterActiveObject(IUnknown* object, REFCLSID id, DWORD flags, DWORD* cookie)
{
    return record(id, object, false, flags == ACTIVEOBJECT_WEAK, cookie);
}

HRESULT WINAPI RevokeActiveObject(DWORD cookie, void*) { return erase(cookie, false); }

HRESULT WINAPI GetActiveObject(REFCLSID id, void*, IUnknown** result)
{
    if (!result) return E_POINTER;
    auto ref = lookup(id, false);
    *result = ref ? ref->ptr : nullptr;
    if (!ref) return MK_E_UNAVAILABLE;
    (*result)->AddRef();
    return S_OK;
}

HRESULT WINAPI CoCreateInstance(REFCLSID id, IUnknown* outer, DWORD context, REFIID iid, void** result)
{
    if (!result) return E_POINTER;
    *result = nullptr;
    if (!(context & CLSCTX_INPROC_SERVER)) return REGDB_E_CLASSNOTREG;
    auto entry = lookup(id, true);
    if (!entry) return REGDB_E_CLASSNOTREG;
    IClassFactory* factory = nullptr;
    HRESULT hr = entry->ptr->QueryInterface(IID_IClassFactory, reinterpret_cast<void**>(&factory));
    if (FAILED(hr)) return hr;
    if (!factory) return E_NOINTERFACE;
    hr = factory->CreateInstance(outer, iid, result);
    factory->Release();
    return hr;
}

HRESULT WINAPI CoDisconnectObject(IUnknown* obj, DWORD)
{
    // No COM remoting or external references in a native process.
    return obj ? S_OK : E_POINTER;
}

HRESULT WINAPI OleSaveToStream(IPersistStream* object, IStream* stream)
{
    if (!object || !stream) return E_POINTER;
    CLSID id;
    HRESULT hr = object->GetClassID(&id);
    if (FAILED(hr)) return hr;
    ULONG n = 0;
    hr = stream->Write(&id, sizeof(id), &n);
    if (FAILED(hr)) return hr;
    if (n != sizeof(id)) return STG_E_WRITEFAULT;
    return object->Save(stream, TRUE);
}

HRESULT WINAPI OleLoadFromStream(IStream* stream, REFIID iid, void** object)
{
    if (!stream || !object) return E_POINTER;
    *object = nullptr;
    CLSID id;
    ULONG n = 0;
    HRESULT hr = stream->Read(&id, sizeof(id), &n);
    if (FAILED(hr)) return hr;
    if (n != sizeof(id)) return STG_E_READFAULT;
    IPersistStream* ptr = nullptr;
    hr = CoCreateInstance(id, nullptr, CLSCTX_INPROC_SERVER, IID_IPersistStream,
                          reinterpret_cast<void**>(&ptr));
    if (FAILED(hr)) return hr;
    if (!ptr) return E_NOINTERFACE;
    hr = ptr->Load(stream);
    if (SUCCEEDED(hr)) hr = ptr->QueryInterface(iid, object);
    ptr->Release();
    return hr;
}

int WINAPI StringFromGUID2(REFGUID id, LPOLESTR text, int capacity)
{
    if (!text || capacity < 39) return 0;
    char buf[39];
    std::snprintf(buf, sizeof(buf), "{%08X-%04X-%04X-%02X%02X-%02X%02X%02X%02X%02X%02X}",
                  unsigned(id.Data1), id.Data2, id.Data3, id.Data4[0], id.Data4[1],
                  id.Data4[2], id.Data4[3], id.Data4[4], id.Data4[5], id.Data4[6], id.Data4[7]);
    for (size_t i = 0; i < sizeof(buf); ++i) text[i] = buf[i];
    return 39;
}

HRESULT WINAPI CLSIDFromString(LPCOLESTR text, CLSID* id)
{
    if (!id) return E_POINTER;
    *id = {};
    if (!text) return S_OK;
    if (ra2_wcslen(text) != 38 || text[0] != '{' || text[37] != '}') return CO_E_CLASSSTRING;
    BYTE raw[16]{};
    unsigned n = 0;
    for (unsigned i = 1; i < 37; ++i) {
        const unsigned c = text[i];
        if (i == 9 || i == 14 || i == 19 || i == 24) {
            if (c != '-') return CO_E_CLASSSTRING;
            continue;
        }
        const unsigned h = c >= '0' && c <= '9' ? c - '0' : c >= 'A' && c <= 'F' ? c - 'A' + 10 :
                           c >= 'a' && c <= 'f' ? c - 'a' + 10 : 16;
        if (h == 16) return CO_E_CLASSSTRING;
        raw[n/2] = BYTE(16 * raw[n/2] + h);
        ++n;
    }
    for (unsigned i = 0; i < 4; ++i) id->Data1 = (id->Data1 << 8) | raw[i];
    id->Data2 = (raw[4] << 8) | raw[5];
    id->Data3 = (raw[6] << 8) | raw[7];
    std::memcpy(id->Data4, raw + 8, 8);
    return S_OK;
}

BSTR WINAPI SysAllocString(const OLECHAR* text)
{
    if (!text) return nullptr;
    const size_t n = ra2_wcslen(text);
    if (n > (SIZE_MAX - 6) / 2) return nullptr;
    auto p = static_cast<uint32_t*>(std::malloc(4 + 2 * (n+1)));
    if (!p) return nullptr;
    *p = n * 2;
    std::memcpy(p + 1, text, 2 * (n+1));
    return reinterpret_cast<BSTR>(p + 1);
}

void WINAPI SysFreeString(BSTR s)
{
    if (s) std::free(reinterpret_cast<uint32_t*>(s) - 1);
}

HRESULT WINAPI LoadTypeLib(const OLECHAR*, ITypeLib** ptr)
{
    if (!ptr) return E_POINTER;
    *ptr = nullptr;
    return TYPE_E_CANTLOADLIBRARY;
}

HRESULT WINAPI StringFromCLSID(REFCLSID id, LPOLESTR* text)
{
    if (!text) return E_POINTER;
    OLECHAR buf[39];
    StringFromGUID2(id, buf, 39);
    // INIClass::Put_CLSID frees its result with SysFreeString.
    *text = SysAllocString(buf);
    return *text ? S_OK : E_OUTOFMEMORY;
}
