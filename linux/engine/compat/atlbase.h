// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <comdef.h>

namespace ATL {
// The game creates the module with no registered factories.
class CComModule {
    HINSTANCE instance = nullptr;
public:
    HRESULT Init(void* factories, HINSTANCE module) {
        if (factories) return E_NOTIMPL;
        instance = module;
        return S_OK;
    }
    void Term() { instance=nullptr; }
    HINSTANCE GetModuleInstance() const { return instance; }
};
}
using ATL::CComModule;
