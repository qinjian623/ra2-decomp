// SPDX-License-Identifier: GPL-3.0-or-later
// Inspect only the container, metadata and compression format. Saved objects
// include process-specific pointers and must not be instantiated by this tool.
#include "check_save.h"
#include <cstdio>

#include "always.h"
#include <comdef.h>
#include "save_contents.h"
#include "save_document.h"
#include "saveload.h"
#include "savever.h"

namespace
{
bool display_text(const WCHAR* text, char (&out)[512])
{
    if (!ra2_wide_to_mb(text, -1, out, sizeof(out))) return false;
    for (char* p = out; *p; ++p)
        if (static_cast<unsigned char>(*p) < 32 || *p == 127) *p = ' ';
    return true;
}

std::string display_time(FILETIME utc)
{
    FILETIME local;
    SYSTEMTIME time;
    if ((!utc.dwLowDateTime && !utc.dwHighDateTime) || !FileTimeToLocalFileTime(&utc, &local) ||
        !FileTimeToSystemTime(&local, &time) || time.wYear > 9999)
        return {};
    char text[32];
    std::snprintf(text, sizeof(text), "%04u-%02u-%02u %02u:%02u:%02u", time.wYear, time.wMonth,
                  time.wDay, time.wHour, time.wMinute, time.wSecond);
    return text;
}
} // namespace

ra2::storage::SaveDetails ra2::storage::inspect_save(const char* name, bool verify_contents)
{
    SaveDetails details;
    auto fail = [&](const char* reason) {
        details.error = reason;
        return details;
    };
    WCHAR path[4096];
    if (!name || !*name || !ra2_mb_to_wide(name, -1, path, 4096))
        return fail("invalid save filename");
    IStoragePtr doc;
    const auto hr = open_save_for_inspection(path, verify_contents, &doc);
    if (hr == STG_E_FILENOTFOUND || hr == STG_E_PATHNOTFOUND) return fail("save not found");
    if (hr == STG_E_DOCFILECORRUPT) return fail("invalid save container or metadata");
    if (hr != S_OK) return fail("could not open save for reading");

    SaveVersionInfo info;
    char description[512], house[512];
    if (info.Load(doc) != S_OK || !display_text(info.Get_Scenario_Description(), description) ||
        !display_text(info.Get_Player_House(), house))
        return fail("invalid or incomplete save metadata");

    details.description = description;
    details.house = house;
    details.saved_at = display_time(info.Get_Last_Time());
    details.version = info.Get_Version();
    details.internal_version = unsigned(info.Get_Internal_Version());
    details.game_type = info.Get_Game_Type();
    details.campaign = info.Get_Campaign_Number();
    details.scenario = info.Get_Scenario_Number();
    if (details.internal_version == ExpectedGameVersion)
        details.compatibility = SaveCompatibility::linux_build;
    else if (details.internal_version == 178328)
        details.compatibility = SaveCompatibility::windows;
    if (!verify_contents) return details;

    IStreamPtr content;
    if (doc->OpenStream(L"CONTENTS", nullptr, STGM_SHARE_EXCLUSIVE, 0, &content) != S_OK)
        return fail("missing CONTENTS stream");
    SaveContents result;
    if (!inspect_contents(content, result)) return fail("invalid compressed CONTENTS stream");
    details.verified = true;
    details.blocks = result.blocks;
    details.bytes = result.bytes;
    return details;
}

int check_save(const char* name)
{
    using ra2::storage::SaveCompatibility;
    const auto result = ra2::storage::inspect_save(name, true);
    if (!result.error.empty()) {
        std::fprintf(stderr, "ra2: %s: %s\n", name ? name : "", result.error.c_str());
        return 1;
    }
    std::printf("ra2: %s, house %s\n", result.description.c_str(), result.house.c_str());
    std::printf("ra2: version %d, internal 0x%08x, game type %d, campaign %d, scenario %d\n",
                result.version, result.internal_version, result.game_type, result.campaign,
                result.scenario);
#ifdef __APPLE__
    constexpr auto platform = "macOS";
#else
    constexpr auto platform = "Linux";
#endif
    if (result.compatibility == SaveCompatibility::linux_build)
        std::printf("ra2: matches the current %s save version.\n", platform);
    else if (result.compatibility == SaveCompatibility::windows)
        std::printf("ra2: Windows save. Its object layout is incompatible with the %s engine.\n", platform);
    else
        std::printf("ra2: incompatible save version for the %s engine.\n", platform);
    std::printf("ra2: CONTENTS: %u LZO blocks, %llu unpacked bytes. Game objects not loaded.\n",
                result.blocks, static_cast<unsigned long long>(result.bytes));
    return 0;
}
