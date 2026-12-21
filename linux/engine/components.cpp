// SPDX-License-Identifier: GPL-3.0-or-later
// The engine loads this component through COM on Windows. Use the same
// IBlockCipher interface with the SDK's independent, non-DLL implementation.
// The game-facing BlowfishEngine in src/blowfish.cpp keeps its original layout.
#define NO_BLOWFISH_DLL
#define BlowfishEngine TibSunCipher
#include "tibsun_block.inc"
#undef BlowfishEngine
#undef NO_BLOWFISH_DLL
#include "components.h"
#include "iblockci.h"
#include "classfactory.h"

namespace {
class BlockCipher final : public IBlockCipher {
    LONG refs = 0;
    TibSunCipher engine;
public:
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) override
    {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id != IID_IUnknown && id != IID_IBlockCipher) return E_NOINTERFACE;
        *out = static_cast<IBlockCipher*>(this);
        AddRef();
        return S_OK;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refs); }
    ULONG STDMETHODCALLTYPE Release() override
    {
        auto remaining = InterlockedDecrement(&refs);
        if (!remaining) delete this;
        return remaining;
    }
    HRESULT STDMETHODCALLTYPE get_Max_Key_Length(LONG* n) override
    {
        if (!n) return E_POINTER;
        *n = TibSunCipher::MAX_KEY_LENGTH;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE get_Block_Size(LONG* n) override
    {
        if (!n) return E_POINTER;
        *n = 8;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Set_Key(LONG n, const void* bytes) override
    {
        if (n < 0 || n > TibSunCipher::MAX_KEY_LENGTH || (n && !bytes)) return E_INVALIDARG;
        engine.Submit_Key(bytes, n);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Encrypt(LONG n, const void* in, void* out) override
    {
        if (n < 0 || (n && !in)) return E_INVALIDARG;
        engine.Encrypt(in, n, out);
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Decrypt(LONG n, const void* in, void* out) override
    {
        if (n < 0 || (n && !in)) return E_INVALIDARG;
        engine.Decrypt(in, n, out);
        return S_OK;
    }
};
} // namespace

ra2::EngineComponents::EngineComponents()
{
    auto* factory = new TClassFactory<BlockCipher>;
    factory->AddRef();
    CoRegisterClassObject(CLSID_BlowfishObject, factory, CLSCTX_INPROC_SERVER,
                          REGCLS_MULTIPLEUSE, &cookie);
    factory->Release();
}

ra2::EngineComponents::~EngineComponents()
{
    if (cookie) CoRevokeClassObject(cookie);
}
