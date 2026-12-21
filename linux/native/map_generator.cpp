// SPDX-License-Identifier: GPL-3.0-or-later
#include "always.h"
#include "map_generator.h"
#include <SDL3/SDL.h>
#include <charconv>
#include <cstdlib>
#include <filesystem>

namespace ra2::game {
namespace {
constexpr int count = 17221, number = 17222;
constexpr struct { const char* label; const char* option; } sizes[] = {
    {"Small", "small"}, {"Medium", "medium"}, {"Large", "large"}, {"Huge", "huge"}
};
}

std::string generated_map_directory()
{
    const char* data = std::getenv("XDG_DATA_HOME");
    const char* home = std::getenv("HOME");
    std::filesystem::path folder;
    if (data && data[0]) folder = data;
    else if (home && home[0]) folder = std::filesystem::path(home) / ".local/share";
    return folder.is_absolute() ? (folder / "ra2-decomp/maps").string() : "";
}

bool MapGenerator::populate(HWND window) const
{
    auto add = [&](int id, const char* type, DWORD style, int x, int y, int w, int h, const char* label) {
        return CreateWindowExA(0, type, label, WS_CHILD | WS_VISIBLE | style, x, y, w, h,
                               window, HMENU(id), GetModuleHandleA(nullptr), nullptr);
    };
    constexpr DWORD combo = WS_TABSTOP | CBS_DROPDOWNLIST | CBS_HASSTRINGS | WS_VSCROLL;
    constexpr DWORD numeric = WS_TABSTOP | ES_NUMBER | ES_AUTOHSCROLL;
    // Keep the map list and its briefing intact. The seed caption spans
    // the button column so it fits at the original English and Chinese sizes.
    if (!add(17226, "Static", SS_CENTERIMAGE, 32, 506, 92, 22, "Terrain") ||
        !add(terrain_box, "ComboBox", combo, 32, 532, 92, 110, "") ||
        !add(17223, "Static", SS_CENTERIMAGE, 132, 506, 66, 22, "Players") ||
        !add(count, "ComboBox", combo, 132, 532, 66, 167, "") ||
        !add(17232, "Static", SS_CENTERIMAGE, 206, 506, 88, 22, "Map size") ||
        !add(size_box, "ComboBox", combo, 206, 532, 88, 110, "") ||
        !add(17233, "Static", SS_CENTERIMAGE, 302, 506, 78, 22, "Ore 0-100") ||
        !add(ore_box, "Edit", numeric, 302, 532, 78, 27, ore_density.c_str()) ||
        !add(17224, "Static", SS_CENTERIMAGE, 388, 506, 204, 22, "Seed (blank for random)") ||
        !add(number, "Edit", numeric, 388, 532, 60, 27, seed.c_str()) ||
        !add(button, "Button", WS_TABSTOP | BS_OWNERDRAW, 456, 528, 132, 36, "Generate map"))
        return false;
    for (int box : {terrain_box, count, size_box}) {
        SendDlgItemMessageA(window, box, CB_SETITEMHEIGHT, WPARAM(-1), 23);
        SendDlgItemMessageA(window, box, CB_SETITEMHEIGHT, 0, 20);
    }
    for (auto* name : {"Land", "Lake", "Islands"})
        if (SendDlgItemMessageA(window, terrain_box, CB_ADDSTRING, 0, LPARAM(name)) < 0) return false;
    SendDlgItemMessageA(window, terrain_box, CB_SETCURSEL, int(terrain), 0);
    for (int n = 2; n <= 8; ++n) {
        const auto text = std::to_string(n);
        if (SendDlgItemMessageA(window, count, CB_ADDSTRING, 0, LPARAM(text.c_str())) < 0) return false;
    }
    SendDlgItemMessageA(window, count, CB_SETCURSEL, players - 2, 0);
    for (const auto& item : sizes)
        if (SendDlgItemMessageA(window, size_box, CB_ADDSTRING, 0, LPARAM(item.label)) < 0) return false;
    SendDlgItemMessageA(window, size_box, CB_SETCURSEL, int(size), 0);
    SendDlgItemMessageA(window, ore_box, EM_LIMITTEXT, 3, 0);
    SendDlgItemMessageA(window, number, EM_LIMITTEXT, 5, 0);
    return true;
}

void MapGenerator::read(HWND window)
{
    int index = SendDlgItemMessageA(window, count, CB_GETCURSEL, 0, 0);
    if (index >= 0 && index <= 6) players = index + 2;
    char text[16]{};
    GetDlgItemTextA(window, number, text, sizeof(text));
    seed = text;
    GetDlgItemTextA(window, ore_box, text, sizeof(text));
    ore_density = text;
    index = SendDlgItemMessageA(window, size_box, CB_GETCURSEL, 0, 0);
    if (index >= 0 && index <= int(Size::Huge)) size = Size(index);
    index = SendDlgItemMessageA(window, terrain_box, CB_GETCURSEL, 0, 0);
    if (index >= 0 && index <= int(Terrain::islands)) terrain = Terrain(index);
}

const char* MapGenerator::export_options(std::string& name, std::vector<std::string>& flags) const
{
    unsigned density = 0;
    const auto* last = ore_density.data() + ore_density.size();
    auto result = std::from_chars(ore_density.data(), last, density);
    if (result.ec != std::errc() || result.ptr != last || density > 100)
        return "Enter ore density from 0 to 100";
    unsigned value = 0;
    if (seed.empty()) value = SDL_rand(65536);
    else {
        const auto* end = seed.data() + seed.size();
        auto n = std::from_chars(seed.data(), end, value);
        if (n.ec != std::errc() || n.ptr != end || value > 65535) return "Enter a seed from 0 to 65535";
    }
    name = "Field-" + std::to_string(players) + "P-" + std::to_string(value);
    flags = {"--players", std::to_string(players), "--seed", std::to_string(value)};
    if (terrain == Terrain::lake) {
        name += "-Lake";
        flags.emplace_back("--lake");
    } else if (terrain == Terrain::islands) {
        name += "-Islands";
        flags.emplace_back("--islands");
    }
    // Default settings keep the old name so existing exports can be reused.
    if (size != Size::Small) {
        const auto& item = sizes[int(size)];
        name += "-";
        name += item.label;
        flags.insert(flags.end(), {"--map-size", item.option});
    }
    if (density != 40) {
        name += "-Ore" + std::to_string(density);
        flags.insert(flags.end(), {"--ore-density", std::to_string(density)});
    }
    name += ".map";
    return nullptr;
}

const char* MapGenerator::request(std::string& map, std::vector<std::string>& args) const
{
    namespace fs = std::filesystem;
    std::string name;
    std::vector<std::string> flags;
    if (auto error = export_options(name, flags)) return error;
    auto directory = generated_map_directory();
    const auto* readonly = std::getenv("RA2_CONFIG_READONLY");
    if (directory.empty() || (readonly && std::string(readonly) == "1")) return "Cannot write to the maps folder";
    auto path = fs::path(directory) / name;
    std::error_code error;
    fs::create_directories(directory, error);
    if (error || path.string().size() >= _MAX_PATH) return "Cannot write to the maps folder";
    if (fs::is_regular_file(fs::symlink_status(path, error))) {
        map = path.string();
        args.clear();
        return nullptr;
    }
    map = path.string();
    args = {"--export-map", map};
    args.insert(args.end(), flags.begin(), flags.end());
    return nullptr;
}
} // namespace ra2::game
