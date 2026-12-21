// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <windows.h>
#include <ole2.h>
#include <ocidl.h>
#include <olectl.h>

// Keep ownership local to the native executable. The game defines its interface
// identifiers in loco.cpp and ra2_i.cpp, so no MS type library is needed.
class _com_error {
    HRESULT result;
public:
    explicit _com_error(HRESULT value) : result(value) {}
    HRESULT Error() const { return result; }
};

[[noreturn]] inline void _com_issue_error(HRESULT result) { throw _com_error(result); }

namespace ra2 {
template <class T, const IID* Id>
class ComPtr {
    T* ptr = nullptr;

    template <class U>
    void query(U* source) {
        if (!source) return;
        HRESULT hr = source->QueryInterface(*Id, reinterpret_cast<void**>(&ptr));
        if (FAILED(hr) && hr != E_NOINTERFACE) _com_issue_error(hr);
    }

public:
    ComPtr() = default;
    ComPtr(T* value, bool add_ref = true) : ptr(value) {
        if (ptr && add_ref) ptr->AddRef();
    }
    ComPtr(const ComPtr& other) : ComPtr(other.ptr) {}
    template <class U> ComPtr(U* value) { query(value); }
    template <class U, const IID* OtherId>
    ComPtr(const ComPtr<U,OtherId>& other) { query(other.GetInterfacePtr()); }
    explicit ComPtr(REFCLSID clsid, IUnknown* outer = nullptr, DWORD context = CLSCTX_ALL) {
        HRESULT hr = CreateInstance(clsid, outer, context);
        if (FAILED(hr)) _com_issue_error(hr);
    }
    ~ComPtr() { Release(); }
    ComPtr& operator=(ComPtr other) {
        T* old = ptr;
        ptr = other.ptr;
        other.ptr = old;
        return *this;
    }
    T* GetInterfacePtr() const { return ptr; }
    T* operator->() const {
        if (!ptr) _com_issue_error(E_POINTER);
        return ptr;
    }
    T** operator&() { Release(); return &ptr; }
    operator T*() const { return ptr; }
    T* Detach() {
        T* old = ptr;
        ptr = nullptr;
        return old;
    }
    void Release() {
        if (auto* old = Detach()) old->Release();
    }
    void Attach(T* value, bool add_ref = false) { *this = ComPtr(value, add_ref); }
    HRESULT CreateInstance(REFCLSID clsid, IUnknown* outer = nullptr, DWORD context = CLSCTX_ALL) {
        Release();
        return CoCreateInstance(clsid, outer, context, *Id, reinterpret_cast<void**>(&ptr));
    }
};
}

#define _COM_SMARTPTR_TYPEDEF(T, id) using T##Ptr = ra2::ComPtr<T, &IID_##T>
_COM_SMARTPTR_TYPEDEF(IUnknown, IID_IUnknown);
_COM_SMARTPTR_TYPEDEF(IStream, IID_IStream);
_COM_SMARTPTR_TYPEDEF(IStorage, IID_IStorage);
_COM_SMARTPTR_TYPEDEF(IPersist, IID_IPersist);
_COM_SMARTPTR_TYPEDEF(IPersistStream, IID_IPersistStream);
_COM_SMARTPTR_TYPEDEF(IPropertyStorage, IID_IPropertyStorage);
_COM_SMARTPTR_TYPEDEF(IPropertySetStorage, IID_IPropertySetStorage);
