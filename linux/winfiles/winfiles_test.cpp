// SPDX-License-Identifier: GPL-3.0-or-later
#include "game_directory.h"
#include "file_path.h"
#include "optical.h"
#include "ra2_files.h"
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <unistd.h>
#include <windows.h>

namespace fs = std::filesystem;
namespace
{
#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr))                                                                               \
            throw std::runtime_error(std::string("line ") + std::to_string(__LINE__) +             \
                                     ": " #expr);                                                  \
    } while (false)

struct Game {
    fs::path cwd = fs::current_path();
    fs::path sandbox;
    Game()
    {
        char path[] = "winfiles-test-XXXXXX";
        CHECK(mkdtemp(path));
        sandbox = cwd / path;
        fs::create_directory(sandbox / "game");
        CHECK(ra2::platform::set_game_directory((sandbox / "game").c_str()));
    }
    ~Game()
    {
        fs::current_path(cwd);
        fs::remove_all(sandbox);
    }
};

HANDLE create(const char *name, DWORD mode)
{
    return CreateFileA(name, GENERIC_READ | GENERIC_WRITE, 0, nullptr, mode, FILE_ATTRIBUTE_NORMAL,
                       nullptr);
}

void directories()
{
    char out[MAX_PATH];
    CHECK(GetCurrentDirectoryA(0, nullptr) == 4);
    CHECK(GetCurrentDirectoryA(sizeof out, out) == 3 && !std::strcmp(out, "C:\\"));
    CHECK(CreateDirectoryA("Data", nullptr));
    CHECK(!CreateDirectoryA("data", nullptr) && GetLastError() == ERROR_ALREADY_EXISTS);
    CHECK(SetCurrentDirectoryA("dAtA"));
    CHECK(GetCurrentDirectoryA(sizeof out, out) == 7 && !std::strcmp(out, "C:\\Data"));
    CHECK(!SetCurrentDirectoryA(".."));
    CHECK(SetCurrentDirectoryA("C:\\"));
    CHECK(GetTempFileNameA("Data", "ABCDEF", 0, out));
    CHECK(!std::strncmp(out, "Data\\ABC", 8) && fs::is_empty(fs::path("Data") / (out + 5)));
    CHECK(DeleteFileA(out));
    CHECK(GetTempFileNameA("Data", "TMP", 7, out) == 7);
    CHECK(!DeleteFileA(out)); // Explicit unique value generates only a name.

    const auto n = GetLogicalDriveStringsA(0, nullptr);
    CHECK(n == 5 + 4*ra2::files::optical_count() && n <= sizeof out);
    CHECK(GetLogicalDriveStringsA(n - 1, out) == n);
    CHECK(GetLogicalDriveStringsA(n, out) == n - 1 && out[n-1] == 0);
    CHECK(!std::memcmp(out, "C:\\", 4) && GetDriveTypeA(out) == DRIVE_FIXED);
    CHECK(GetDriveTypeA("A:\\") == DRIVE_NO_ROOT_DIR);
    for (unsigned i = 4; i < n - 1; i += 4) {
        char *root = out + i;
        CHECK(root[0] == 'C' + i/4 && !std::strcmp(root+1, ":\\"));
        CHECK(GetDriveTypeA(root) == DRIVE_CDROM);
        int fd = ra2::files::open_optical(root[0]);
        if (fd < 0) {
            CHECK(!GetVolumeInformationA(root,nullptr,0,nullptr,nullptr,nullptr,nullptr,0));
            continue;
        }
        close(fd);
        char fs[16]{};
        DWORD flags = 0;
        CHECK(GetVolumeInformationA(root, nullptr, 0, nullptr, nullptr, &flags, fs, sizeof fs));
        CHECK((flags & FILE_READ_ONLY_VOLUME) && (!std::strcmp(fs,"CDFS") || !std::strcmp(fs,"UDF")));
    }
    CHECK(ra2::files::optical_path("d:\\map.mix") && ra2::files::optical_path("Z:/"));
    CHECK(!ra2::files::optical_path("C:\\") && !ra2::files::optical_path("d:foo"));
    CHECK(!ra2::files::optical_path(nullptr) && !ra2::files::optical_path(""));
    CHECK(!SetCurrentDirectoryA("D:\\") && GetLastError() == ERROR_ACCESS_DENIED);
    CHECK(create("d:\\test.mix", CREATE_NEW) == INVALID_HANDLE_VALUE && GetLastError() == ERROR_WRITE_PROTECT);
    CHECK(!CreateDirectoryA("D:\\temporary",nullptr) && GetLastError() == ERROR_WRITE_PROTECT);
    CHECK(!DeleteFileA("D:\\test.mix") && GetLastError() == ERROR_WRITE_PROTECT);
    DWORD sectors, bytes, free, total, flags, max_name;
    CHECK(GetDiskFreeSpaceA(nullptr, &sectors, &bytes, &free, &total));
    CHECK(sectors && bytes && total && free <= total);
    CHECK(GetVolumeInformationA(nullptr, nullptr, 0, nullptr, &max_name, &flags, out, sizeof out));
    CHECK(*out && max_name);
    CHECK(!GetVolumeInformationA(nullptr, nullptr, 0, nullptr, nullptr, nullptr, out, 1));
    CHECK(GetLastError() == ERROR_MORE_DATA);
}

void operations()
{
    const char name[] = "Data\\Test.MIX";
    CHECK(create(name, OPEN_EXISTING) == INVALID_HANDLE_VALUE &&
          GetLastError() == ERROR_FILE_NOT_FOUND);
    HANDLE file = create(name, CREATE_NEW);
    CHECK(file != INVALID_HANDLE_VALUE);
    CHECK(create(name, CREATE_NEW) == INVALID_HANDLE_VALUE && GetLastError() == ERROR_FILE_EXISTS);
    DWORD n;
    CHECK(WriteFile(file, "hello", 5, &n, nullptr) && n == 5);
    CHECK(create("data/test.mix", CREATE_ALWAYS) == INVALID_HANDLE_VALUE &&
          GetLastError() == ERROR_SHARING_VIOLATION);
    CHECK(!DeleteFileA(name) && GetLastError() == ERROR_SHARING_VIOLATION);
    CHECK(GetFileSize(file, &n) == 5 && n == 0);
    CHECK(SetFilePointer(file, -2, nullptr, FILE_END) == 3);
    char data[8]{};
    CHECK(ReadFile(file, data, sizeof data, &n, nullptr) && n == 2 && !strcmp(data, "lo"));
    CHECK(ReadFile(file, data, sizeof data, &n, nullptr) && n == 0);
    CHECK(SetFilePointer(file, -1, nullptr, FILE_BEGIN) == INVALID_SET_FILE_POINTER &&
          GetLastError() == ERROR_NEGATIVE_SEEK);
    LONG high = 1;
    CHECK(SetFilePointer(file, 5, &high, FILE_BEGIN) == 5 && high == 1);
    CHECK(SetFilePointer(file, 0, nullptr, FILE_BEGIN) == 0);
    BY_HANDLE_FILE_INFORMATION info;
    CHECK(GetFileInformationByHandle(file, &info) && info.nFileSizeLow == 5 &&
          info.nNumberOfLinks == 1);
    constexpr unsigned long long timestamp = 133485408000000000ULL;
    FILETIME ft{DWORD(timestamp), DWORD(timestamp >> 32)};
    CHECK(SetFileTime(file, &info.ftCreationTime, nullptr, &ft));
    FILETIME got;
    CHECK(GetFileTime(file, nullptr, nullptr, &got));
    CHECK(got.dwHighDateTime == ft.dwHighDateTime && got.dwLowDateTime == ft.dwLowDateTime);
    CHECK(!FindClose(file));
    CHECK(CloseHandle(file));
    CHECK(!ReadFile(file, data, 1, &n, nullptr) && GetLastError() == ERROR_INVALID_HANDLE);
    CHECK(!GetFileTime(file, nullptr, nullptr, &got) && GetLastError() == ERROR_INVALID_HANDLE);
    CHECK(!CopyFileA(name, name, FALSE));
    CHECK(CopyFileA(name, "Data/second.mix", TRUE));
    CHECK(!CopyFileA(name, "Data/SECOND.MIX", TRUE) && GetLastError() == ERROR_FILE_EXISTS);
    CHECK(CopyFileA(name, "Data/SECOND.MIX", FALSE));
    CHECK(fs::file_size("Data/second.mix") == 5);

    auto input = CreateFileA("data/test.mix", GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                             0, nullptr);
    CHECK(input != INVALID_HANDLE_VALUE);
    CHECK(!WriteFile(input, "bad", 3, &n, nullptr) && GetLastError() == ERROR_ACCESS_DENIED && !n);
    CHECK(CloseHandle(input));
    RawFileClass native("DATA\\TEST.MIX");
    CHECK(native.Open());
    HANDLE original = native.Get_File_Handle();
    CHECK(GetFileTime(original, nullptr, nullptr, &got));
    CHECK(got.dwHighDateTime == ft.dwHighDateTime && got.dwLowDateTime == ft.dwLowDateTime);
    native.Close();
    CHECK(!GetFileTime(original, nullptr, nullptr, &got));
}

void delete_read_only_save()
{
    const char path[] = "Data/Resume.sav";
    std::ofstream(path) << "saved";
    fs::permissions(path, fs::perms::owner_read | fs::perms::group_read | fs::perms::others_read);
    WIN32_FIND_DATAA item{};
    auto search = FindFirstFileA("data\\*.SAV", &item);
    CHECK(search != INVALID_HANDLE_VALUE && (item.dwFileAttributes & FILE_ATTRIBUTE_READONLY));
    CHECK(FindClose(search));
    CHECK(create("DATA\\RESUME.SAV", CREATE_ALWAYS) == INVALID_HANDLE_VALUE &&
          GetLastError() == ERROR_ACCESS_DENIED);
    CHECK(!DeleteFileA("DATA\\RESUME.SAV") && GetLastError() == ERROR_ACCESS_DENIED);
    std::string contents;
    std::ifstream(path) >> contents;
    CHECK(contents == "saved");
    fs::permissions(path, fs::perms::owner_write, fs::perm_options::add);
    CHECK(DeleteFileA("DATA\\RESUME.SAV") && !fs::exists(path));
}

void enumeration()
{
    WIN32_FIND_DATAA item;
    auto search = FindFirstFileA("data\\*.MiX", &item);
    CHECK(search != INVALID_HANDLE_VALUE && !std::strcmp(item.cFileName, "second.mix"));
    CHECK(FindNextFileA(search, &item) && !std::strcmp(item.cFileName, "Test.MIX") &&
          item.nFileSizeLow == 5);
    CHECK(!FindNextFileA(search, &item) && GetLastError() == ERROR_NO_MORE_FILES);
    CHECK(FindClose(search));
    CHECK(!FindClose(search) && GetLastError() == ERROR_INVALID_HANDLE);
    search = FindFirstFileA("DATA/Te?t.*", &item);
    CHECK(search != INVALID_HANDLE_VALUE && !std::strcmp(item.cFileName, "Test.MIX"));
    CHECK(FindClose(search));
    search = FindFirstFileA("*.*", &item);
    CHECK(search != INVALID_HANDLE_VALUE && (item.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY));
    CHECK(FindClose(search));
    CHECK(FindFirstFileA("*.pkt", &item) == INVALID_HANDLE_VALUE &&
          GetLastError() == ERROR_FILE_NOT_FOUND);
}

void unicode_enumeration()
{
    CHECK(fs::create_directory("Карты"));
    std::ofstream("Карты/Été中.sav") << "one";
    std::ofstream("Карты/Été中文.sav") << "two";
    auto single = [](const char* pattern, const char* expected) {
        WIN32_FIND_DATAA item{};
        auto search = FindFirstFileA(pattern, &item);
        CHECK(search != INVALID_HANDLE_VALUE && !std::strcmp(item.cFileName, expected));
        CHECK(!FindNextFileA(search, &item) && GetLastError() == ERROR_NO_MORE_FILES);
        CHECK(FindClose(search));
    };
    // Each question mark consumes one character, regardless of its UTF-8 byte length.
    single("карты\\ÉTÉ?.SAV", "Été中.sav");
    single("КартЫ/été??.sav", "Été中文.sav");
    single("КАРТЫ\\éT*文.Sav", "Été中文.sav");
}

void save_directory(const fs::path &sandbox)
{
    using ra2::files::set_save_directory;
    const auto game = fs::current_path();
    const auto saves = sandbox / "独立存档";
    CHECK(fs::create_directory(saves));
    std::ofstream("SAVE0000.SAV") << "old";
    std::ofstream("SAVE0001.SAV") << "stock";
    std::ofstream("SAVE.ini") << "rules";
    std::ofstream("Data/child.sav") << "child";
    std::ofstream(saves / "Save0001.Sav") << "local save";
    std::ofstream(saves / "SAVE.ini") << "unused";
    fs::create_symlink(game / "SAVE0001.SAV", saves / "SAVE0003.SAV");
    fs::create_directory_symlink(saves, sandbox / "alias");
    CHECK(set_save_directory(saves.c_str()));
    CHECK(!set_save_directory("Data") && !set_save_directory((sandbox / "missing").c_str()));
    CHECK(!set_save_directory((sandbox / "alias").c_str()));
    CHECK(!set_save_directory((saves / ".." / "game").c_str()));
    CHECK(fs::current_path() == game && ra2::files::game_root() == game.string());

    // The original dialog tests SAVE%04X.SAV before creating or deleting it.
    CHECK(!RawFileClass("SAVE0000.sav").Is_Available() && !DeleteFileA("SAVE0000.sav"));
    CHECK(RawFileClass(".\\SAVE0001.SAV").Size() == 10);
    CHECK(RawFileClass((game / "save0001.sav").c_str()).Size() == 10);
    CHECK(RawFileClass("SAVE.ini").Size() == 5);
    CHECK(!RawFileClass("../SAVE0001.SAV").Is_Available());
    CHECK(!RawFileClass((saves / "Save0001.Sav").c_str()).Is_Available());
    CHECK(!DeleteFileA("SAVE0003.SAV") && !RawFileClass("SAVE0003.SAV").Write("x", 1));
    HANDLE file = create("C:\\SAVE0002.sAV", CREATE_NEW);
    DWORD n = 0;
    CHECK(file != INVALID_HANDLE_VALUE && WriteFile(file, "slot", 4, &n, nullptr) && n == 4);
    CHECK(CloseHandle(file) && !fs::exists("SAVE0002.sAV") && fs::file_size(saves / "SAVE0002.sAV") == 4);
    auto list = [](const char *pattern) {
        WIN32_FIND_DATAA entry{};
        auto search = FindFirstFileA(pattern, &entry);
        CHECK(search != INVALID_HANDLE_VALUE);
        std::string names;
        do {
            names += entry.cFileName;
            names += ';';
        } while (FindNextFileA(search, &entry));
        CHECK(GetLastError() == ERROR_NO_MORE_FILES && FindClose(search));
        return names;
    };
    const std::string both = "Save0001.Sav;SAVE0002.sAV;";
    CHECK(list("*.SAV") == both && list("./SAVE????.sav") == both);
    CHECK(list("SaVe*.*") == "SAVE.ini;" + both);
    CHECK(list("save000?.sa?") == both && list("save0001.sav") == "Save0001.Sav;");
    CHECK(SetCurrentDirectoryA("data"));
    CHECK(list("*.sav") == "child.sav;" && list("C:\\*.sav") == both);
    CHECK(SetCurrentDirectoryA("C:\\"));
    CHECK(DeleteFileA("save0001.sav") && !fs::exists(saves / "Save0001.Sav"));
    CHECK(RawFileClass("SAVE0002.SAV").Delete() && !fs::exists(saves / "SAVE0002.sAV"));
    CHECK(RawFileClass("Save0001.sav").Write("test", 4) == 4);
    CHECK(fs::file_size(saves / "Save0001.sav") == 4 && fs::file_size("SAVE0001.SAV") == 5);
    CHECK(set_save_directory(nullptr));
    CHECK(list("*.sav") == "SAVE0000.SAV;SAVE0001.SAV;" && RawFileClass("save0001.sav").Size() == 5);
}

void original_preferences(const fs::path &sandbox)
{
    using ra2::files::set_config_directory;
    const auto prefs = sandbox / "玩家 设置";
    CHECK(fs::create_directory(prefs));
    std::ofstream("RA2MD.INI") << "stock";
    std::ofstream("Data/RA2MD.INI") << "subdirectory";
    std::ofstream(prefs / "Ra2Md.Ini") << "old";
    CHECK(set_config_directory(prefs.c_str()));
    CHECK(!set_config_directory("Data"));
    CHECK(!set_config_directory((sandbox / "alias").c_str()));
    CHECK(RawFileClass(".\\RA2MD.INI").Size() == 3);
    CHECK(RawFileClass("Data\\ra2md.ini").Size() == 12);
    CHECK(RawFileClass("SAVE.INI").Size() == 5);
    CHECK(setenv("RA2_CONFIG_READONLY","1",1) == 0);
    CHECK(!RawFileClass("ra2md.ini").Write("test", 4));
    CHECK(fs::file_size(prefs / "Ra2Md.Ini") == 3);
    CHECK(unsetenv("RA2_CONFIG_READONLY") == 0);
    CHECK(RawFileClass("ra2md.ini").Write("test",4) == 4);
    CHECK(RawFileClass("KeyboardMD.ini").Write("keys",4) == 4);
    CHECK(fs::file_size(prefs / "Ra2Md.Ini") == 4 && fs::file_size("RA2MD.INI") == 5);
    CHECK(fs::file_size(prefs / "KeyboardMD.ini") == 4 && !fs::exists("KeyboardMD.ini"));
    CHECK(set_config_directory(nullptr));
    CHECK(RawFileClass("Ra2Md.ini").Size() == 5);
}

void paths(const fs::path &sandbox)
{
    auto outside = sandbox / "external";
    std::ofstream(outside) << "unchanged";
    fs::create_symlink(outside, "file.link");
    fs::create_directory_symlink(sandbox, "DirLink");
    fs::create_hard_link(outside, "hard.link");
    for (const auto *name :
         {"..\\external", "Data/../../external", "DirLink/external", "file.link",
          "C:\\..\\external", "Z:\\external", "\\\\host\\file", outside.c_str()}) {
        CHECK(create(name, CREATE_ALWAYS) == INVALID_HANDLE_VALUE);
        CHECK(!CopyFileA("Data/Test.MIX", name, FALSE));
        CHECK(!DeleteFileA(name));
        CHECK(!RawFileClass(name).Write("bad", 3));
    }
    CHECK(create("hard.link", TRUNCATE_EXISTING) == INVALID_HANDLE_VALUE);
    CHECK(!RawFileClass("hard.link").Write("x", 1));
    CHECK(!SetCurrentDirectoryA("DirLink") && !CreateDirectoryA("DirLink/folder", nullptr));
    CHECK(!fs::exists(sandbox / "folder") && fs::file_size(outside) == 9);
}

void mappings()
{
    HANDLE f = create("Data/Test.MIX", OPEN_EXISTING);
    CHECK(f != INVALID_HANDLE_VALUE);
    CHECK(!MapViewOfFileEx(f, FILE_MAP_READ, 0, 0, 0, nullptr));
    auto m = CreateFileMappingA(f, nullptr, PAGE_READONLY, 0, 0, nullptr);
    CHECK(m && CloseHandle(f));
    CHECK(!MapViewOfFileEx(m, FILE_MAP_WRITE, 0, 0, 0, nullptr));
    CHECK(!MapViewOfFileEx(m, FILE_MAP_READ, 0, 0, 6, nullptr));
    auto data = MapViewOfFileEx(m, FILE_MAP_READ, 0, 0, 0, nullptr);
    CHECK(data && CloseHandle(m) && !std::memcmp(data, "hello", 5));
    CHECK(UnmapViewOfFile(data));
    CHECK(!UnmapViewOfFile(data) && GetLastError() == ERROR_INVALID_ADDRESS);
    m = CreateFileMappingA(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 131072, nullptr);
    CHECK(m);
    auto one = MapViewOfFileEx(m, FILE_MAP_ALL_ACCESS, 0, 0, 0, nullptr);
    auto two = MapViewOfFileEx(m, FILE_MAP_READ, 0, 0, 0, nullptr);
    CHECK(one && two);
    std::memcpy(one, "shared", 6);
    CHECK(!std::memcmp(two, "shared", 6));
    // An explicit, aligned address inside a live view must never replace it.
    auto aligned = reinterpret_cast<char*>((reinterpret_cast<std::uintptr_t>(one) + 65535) &
                                           ~std::uintptr_t(65535));
    *aligned = 'x';
    CHECK(!MapViewOfFileEx(m, FILE_MAP_READ, 0, 65536, 1024, aligned));
    CHECK(GetLastError() == ERROR_INVALID_ADDRESS && *aligned == 'x');
    CHECK(UnmapViewOfFile(one) && UnmapViewOfFile(two) && CloseHandle(m));
}
} // namespace

int main()
try {
    Game game;
    directories();
    operations();
    delete_read_only_save();
    enumeration();
    unicode_enumeration();
    save_directory(game.sandbox);
    original_preferences(game.sandbox);
    paths(game.sandbox);
    mappings();
} catch (const std::exception &e) {
    std::fprintf(stderr, "%s (Win32 %u)\n", e.what(), static_cast<unsigned>(GetLastError()));
    return 1;
}
