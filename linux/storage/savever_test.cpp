// SPDX-License-Identifier: GPL-3.0-or-later
// Exercise the game's own SaveVersionInfo, then open the file in a fresh
// executable. CONTENTS is an opaque fixture, not a playable saved game.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <sys/wait.h>
#include <unistd.h>
#include "always.h"
#include "savever.h"
#include <comdef.h>

#define CHECK(test)                                                                                      \
    do {                                                                                                 \
        if (!(test)) {                                                                                   \
            std::fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #test);                              \
            std::abort();                                                                                \
        }                                                                                                \
    } while (false)

namespace
{
constexpr DWORD rw = STGM_SHARE_EXCLUSIVE | STGM_READWRITE;
constexpr WCHAR title[] = L"\u6d77\u5cb8\u5730\u5e26";
constexpr WCHAR house[] = L"Player A";
constexpr char player[] = "player 1";
constexpr char payload[] = "Storage test payload";
void save(const WCHAR* path)
{
    IStoragePtr doc;
    CHECK(StgCreateDocfile(path, STGM_CREATE | rw, 0, &doc) == S_OK);
    SaveVersionInfo info;
    info.Set_Version(1);
    info.Set_Internal_Version(123456);
    info.Set_Scenario_Description(title);
    info.Set_Player_House(house);
    info.Set_Player_Name(player);
    info.Set_Executable_Name("SUN.EXE");
    info.Set_Scenario_Number(14);
    info.Set_Campaign_Number(-1);
    info.Set_Game_Type(7);
    FILETIME when{0x12345678, 0x01da0000};
    info.Set_Start_Time(when);
    info.Set_Play_Time(when);
    info.Set_Last_Time(when);
    CHECK(info.Save(doc) == S_OK);
    IStreamPtr content;
    CHECK(doc->CreateStream(L"CONTENTS", rw | STGM_CREATE, 0, 0, &content) == S_OK);
    CHECK(content->Write(payload, sizeof(payload), nullptr) == S_OK);
    content.Release();
    CHECK(doc->Commit(0) == S_OK);
}
void load(const WCHAR* path)
{
    IStoragePtr doc;
    CHECK(StgOpenStorage(path, nullptr, rw, nullptr, 0, &doc) == S_OK);
    SaveVersionInfo info;
    CHECK(info.Load(doc) == S_OK);
    CHECK(info.Get_Version() == 1 && info.Get_Internal_Version() == 123456);
    CHECK(info.Get_Scenario_Number() == 14 && info.Get_Campaign_Number() == -1 &&
          info.Get_Game_Type() == 7);
    CHECK(!wcscmp(info.Get_Scenario_Description(), title));
    CHECK(!wcscmp(info.Get_Player_House(), house));
    CHECK(!std::strcmp(info.Get_Player_Name(), player));
    CHECK(!std::strcmp(info.Get_Executable_Name(), "SUN.EXE"));
    CHECK(info.Get_Start_Time().dwLowDateTime == 0x12345678 &&
          info.Get_Last_Time().dwHighDateTime == 0x01da0000);
    doc.Release();
    CHECK(StgOpenStorage(path, nullptr, STGM_SHARE_DENY_WRITE, nullptr, 0, &doc) == S_OK);
    IStreamPtr content;
    CHECK(doc->OpenStream(L"CONTENTS", nullptr, STGM_SHARE_EXCLUSIVE, 0, &content) == S_OK);
    char actual[sizeof(payload)]{};
    CHECK(content->Read(actual, sizeof(actual), nullptr) == S_OK &&
          !std::memcmp(actual, payload, sizeof(payload)));
}
} // namespace

int main(int argc, char** argv)
{
    WCHAR path[256];
    if (argc == 3) {
        CHECK(ra2_mb_to_wide(argv[2], -1, path, 256) > 0);
        if (!std::strcmp(argv[1], "--read"))
            load(path);
        else if (!std::strcmp(argv[1], "--write"))
            save(path);
        else
            return 2;
        return 0;
    }
    char directory[] = "ra2-savever-XXXXXX";
    CHECK(mkdtemp(directory));
    char name[128];
    std::snprintf(name, sizeof(name), "%s/test.sav", directory);
    CHECK(ra2_mb_to_wide(name, -1, path, 256) > 0);
    save(path);
    const auto pid = fork();
    CHECK(pid >= 0);
    if (!pid) {
        execl(argv[0], argv[0], "--read", name, static_cast<char*>(nullptr));
        _exit(127);
    }
    int status;
    CHECK(waitpid(pid, &status, 0) == pid && WIFEXITED(status) && !WEXITSTATUS(status));
    CHECK(unlink(name) == 0 && rmdir(directory) == 0);
    return 0;
}
