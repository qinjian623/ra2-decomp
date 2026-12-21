// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <atlbase.h>
#include <new>

namespace ATL {
class CComObjectRoot {
protected:
    ULONG references = 0;
};

// Each event sink used by the game implements exactly one connection interface.
template <class Sink>
class CComObject final : public Sink {
public:
    static HRESULT CreateInstance(CComObject** dest) {
        if (!dest) return E_POINTER;
        *dest=new (std::nothrow) CComObject;
        return *dest ? S_OK : E_OUTOFMEMORY;
    }
    IUnknown* GetUnknown() { return static_cast<typename Sink::Interface*>(this); }
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** dest) override {
        if (!dest) return E_POINTER;
        *dest=nullptr;
        if (id != IID_IUnknown && id != Sink::InterfaceID()) return E_NOINTERFACE;
        *dest=static_cast<typename Sink::Interface*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++this->references; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG refs=--this->references;
        if (!refs) delete this;
        return refs;
    }
};
}

inline HRESULT ra2_connection_point(IUnknown* source, REFIID id, IConnectionPoint** out) {
    if (!source || !out) return E_POINTER;
    IConnectionPointContainer* container=nullptr;
    HRESULT hr=source->QueryInterface(IID_IConnectionPointContainer, reinterpret_cast<void**>(&container));
    if (FAILED(hr)) return hr;
    hr=container->FindConnectionPoint(id,out);
    container->Release();
    return hr;
}
inline HRESULT AtlAdvise(IUnknown* source, IUnknown* sink, REFIID id, DWORD* cookie) {
    IConnectionPoint* point=nullptr;
    HRESULT hr=ra2_connection_point(source,id,&point);
    if (FAILED(hr)) return hr;
    hr=point->Advise(sink,cookie);
    point->Release();
    return hr;
}
inline HRESULT AtlUnadvise(IUnknown* source, REFIID id, DWORD cookie) {
    IConnectionPoint* point=nullptr;
    HRESULT hr=ra2_connection_point(source,id,&point);
    if (FAILED(hr)) return hr;
    hr=point->Unadvise(cookie);
    point->Release();
    return hr;
}
