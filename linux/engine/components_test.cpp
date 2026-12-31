// SPDX-License-Identifier: GPL-3.0-or-later
// Test the same in-process class registration used by WinMain, with no game data.
#include <array>
#include <cstdio>
#include <cstdlib>
#include "always.h"
#include "iblowfish.h"
#include "blowfish.h"
#include "components.h"
#include "ilocos.h"
#include "isun.h"
#include "vector.h"
#include "winstub.h"

bool RegisterClasses();
extern DynamicVectorClass<DWORD> RegisteredClasses;
extern DWORD dwRegisterTiberianSun;

#define CHECK(expr) do { if (!(expr)) { \
    std::fprintf(stderr, "component check %d: %s\n", __LINE__, #expr); \
    return 1; } } while (false)

int main()
{
    CHECK(!setenv("RA2_CONFIG_READONLY", "1", 1));
    ProgramInstance = GetModuleHandleA(nullptr);
    CHECK(SUCCEEDED(OleInitialize(nullptr)));
    IUnknownPtr object;
    CHECK(object.CreateInstance(CLSID_BlowfishObject) == REGDB_E_CLASSNOTREG);
    for (int pass = 0; pass < 2; ++pass) {
        ra2::EngineComponents components;
        CHECK(components && !RegisteredClasses.Count());
        CHECK(!RegisterClasses());
        CHECK(RegisteredClasses.Count() == 78);
        CHECK(object.CreateInstance(CLSID_WalkLocomotion) == S_OK);
        object.Release();
        CHECK(object.CreateInstance(CLSID_CompressStream) == S_OK);
        object.Release();
        CHECK(GetActiveObject(CLSID_TiberianSun, nullptr, &object) == S_OK);
        object.Release();

        // Known input also checked with OpenSSL's legacy BF-ECB provider.
        const std::array<unsigned char, 16> input{};
        const std::array<unsigned char, 8> expected{0x4e,0xf9,0x97,0x45,0x61,0x98,0xdd,0x78};
        std::array<unsigned char, 8> block{}, result{};
        BlowfishEngine engine;
        engine.Submit_Key(input.data(), input.size());
        CHECK(engine.Encrypt(input.data(), block.size(), block.data()) == 8 && block == expected);
        CHECK(engine.Decrypt(block.data(), block.size(), result.data()) == 8);
        for (auto byte : result) CHECK(!byte);
        std::printf("RegisterClasses: %d in-process factories\n", RegisteredClasses.Count());
        for (int i = 0; i < RegisteredClasses.Count(); ++i)
            CHECK(CoRevokeClassObject(RegisteredClasses[i]) == S_OK);
        RegisteredClasses.Clear();
        CHECK(RevokeActiveObject(dwRegisterTiberianSun, nullptr) == S_OK);
        CHECK(object.CreateInstance(CLSID_WalkLocomotion) == REGDB_E_CLASSNOTREG);
    }
    CHECK(object.CreateInstance(CLSID_BlowfishObject) == REGDB_E_CLASSNOTREG);
    OleUninitialize();
    return 0;
}
