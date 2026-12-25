// SPDX-License-Identifier: GPL-3.0-or-later
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <windows.h>
#include <winreg.h>

namespace fs = std::filesystem;
namespace
{
#define CHECK(expr)                                                                                \
    do {                                                                                           \
        if (!(expr))                                                                               \
            throw std::runtime_error(std::string("line ") + std::to_string(__LINE__) +             \
                                     ": " #expr);                                                  \
    } while (false)

constexpr char test_key[] = "Software\\LocalTest";
constexpr BYTE payload[] = {0, 0xff, 43, 0, 17};

struct Sandbox {
    fs::path directory;
    Sandbox()
    {
        char path[] = "registry-test-XXXXXX";
        CHECK(mkdtemp(path));
        directory = fs::absolute(path);
        CHECK(setenv("XDG_CONFIG_HOME", directory.c_str(), 1) == 0);
        CHECK(unsetenv("RA2_CONFIG_READONLY") == 0);
    }
    ~Sandbox() { fs::remove_all(directory); }
};

LSTATUS create(HKEY parent, LPCSTR path, HKEY *out, LPDWORD disposition = nullptr,
               LPSTR cls = nullptr)
{
    return RegCreateKeyExA(parent, path, 0, cls, REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, nullptr,
                           out, disposition);
}

void read_existing()
{
    HKEY key;
    CHECK(!RegOpenKeyExA(HKEY_CURRENT_USER, "SOFTWARE\\localtest", 0, KEY_READ, &key));
    DWORD bytes, type;
    CHECK(!RegQueryValueExA(key, "Data", nullptr, &type, nullptr, &bytes));
    CHECK(bytes == sizeof(payload) && type == REG_BINARY);
    BYTE out[32] = {42};
    bytes = 1;
    CHECK(RegQueryValueExA(key, "DATA", nullptr, &type, out, &bytes) == ERROR_MORE_DATA);
    CHECK(bytes == sizeof(payload) && out[0] == 42);
    CHECK(!RegQueryValueExA(key, "data", nullptr, &type, out, &bytes));
    CHECK(bytes == sizeof(payload) && !std::memcmp(out, payload, bytes));
    bytes = sizeof out;
    CHECK(!RegQueryValueExA(key, nullptr, nullptr, &type, out, &bytes));
    CHECK(type == REG_SZ && bytes == 4 && !std::memcmp(out, "xyz", 4));
    CHECK(RegSetValueExA(key, "Data", 0, REG_BINARY, nullptr, 0) == ERROR_ACCESS_DENIED);
    CHECK(RegDeleteValueA(key, "Data") == ERROR_ACCESS_DENIED);
    CHECK(!RegCloseKey(key));
    CHECK(RegCloseKey(key) == ERROR_INVALID_HANDLE);
    CHECK(RegQueryValueExA(key, "Data", nullptr, &type, nullptr, &bytes) == ERROR_INVALID_HANDLE);
    CHECK(RegOpenKeyExA(HKEY_LOCAL_MACHINE, test_key, 0, KEY_READ, &key) == ERROR_FILE_NOT_FOUND);
}

void enumerate(HKEY parent)
{
    HKEY child;
    char cls[] = "example";
    CHECK(!create(parent, "Abc", &child, nullptr, cls));
    CHECK(!RegCloseKey(child));
    CHECK(!create(parent, "Abc\\Inner", &child));
    CHECK(!RegCloseKey(child));
    DWORD children, max_key, max_class, values, max_name, max_data;
    FILETIME changed{};
    CHECK(!RegQueryInfoKeyA(parent, nullptr, nullptr, nullptr, &children, &max_key, &max_class,
                            &values, &max_name, &max_data, nullptr, &changed));
    CHECK(children == 1 && max_key == 3 && max_class == 7 && values == 2 && max_name == 4 &&
          max_data == sizeof payload && changed.dwHighDateTime);
    char name[32]{}, label[32]{};
    DWORD n = 2, len = sizeof label;
    CHECK(RegEnumKeyExA(parent, 0, name, &n, nullptr, label, &len, &changed) == ERROR_MORE_DATA);
    CHECK(n == 3 && !*name);
    n = sizeof name;
    CHECK(!RegEnumKeyExA(parent, 0, name, &n, nullptr, label, &len, &changed));
    CHECK(!std::strcmp(name, "Abc") && !std::strcmp(label, cls) && n == 3 && len == 7);
    CHECK(RegEnumKeyExA(parent, 1, name, &n, nullptr, nullptr, nullptr, nullptr) ==
          ERROR_NO_MORE_ITEMS);
    CHECK(RegDeleteKeyA(parent, "Abc") == ERROR_ACCESS_DENIED);
    CHECK(!RegDeleteKeyA(parent, "abc\\inner"));
    CHECK(!RegDeleteKeyA(parent, "ABC"));
}

void default_directory()
{
    Sandbox sandbox;
    CHECK(!unsetenv("XDG_CONFIG_HOME"));
    CHECK(!setenv("HOME", sandbox.directory.c_str(), 1));
    HKEY key;
    CHECK(!create(HKEY_CURRENT_USER, test_key, &key));
    CHECK(!RegCloseKey(key));
#ifdef __APPLE__
    CHECK(fs::is_regular_file(sandbox.directory / "Library/Application Support/RA2 Native/Player/registry"));
#else
    CHECK(fs::is_regular_file(sandbox.directory / ".config/ra2-decomp/registry"));
#endif
}

void test_registry(const char *executable)
{
    Sandbox sandbox;
    HKEY key;
    CHECK(RegOpenKeyExA(HKEY_CURRENT_USER, test_key, 0, KEY_READ, &key) == ERROR_FILE_NOT_FOUND);
    CHECK(!RegOpenKeyExA(HKEY_CURRENT_USER, nullptr, 0, KEY_READ, &key));
    DWORD count;
    CHECK(!RegQueryInfoKeyA(key, nullptr, nullptr, nullptr, &count, nullptr, nullptr, nullptr,
                            nullptr, nullptr, nullptr, nullptr) &&
          count == 0);
    CHECK(!RegCloseKey(key));
    CHECK(!RegCloseKey(HKEY_CURRENT_USER));
    CHECK(!setenv("RA2_CONFIG_READONLY", "1", 1));
    CHECK(create(HKEY_CURRENT_USER, test_key, &key) == ERROR_ACCESS_DENIED);
    CHECK(fs::is_empty(sandbox.directory));
    CHECK(!unsetenv("RA2_CONFIG_READONLY"));

    DWORD action;
    CHECK(!create(HKEY_CURRENT_USER, test_key, &key, &action) && action == REG_CREATED_NEW_KEY);
    CHECK(!RegSetValueExA(key, "Data", 0, REG_BINARY, payload, sizeof payload));
    CHECK(!RegSetValueExA(key, nullptr, 0, REG_SZ, reinterpret_cast<const BYTE *>("xyz"), 4));
    CHECK(!RegCloseKey(key));
    CHECK(!create(HKEY_CURRENT_USER, test_key, &key, &action) && action == REG_OPENED_EXISTING_KEY);

    pid_t child = fork();
    CHECK(child >= 0);
    if (!child) {
        execlp(executable, executable, "read", static_cast<char *>(nullptr));
        _exit(127);
    }
    int status;
    CHECK(waitpid(child, &status, 0) == child && WIFEXITED(status) && WEXITSTATUS(status) == 0);
    enumerate(key);

    CHECK(!setenv("RA2_CONFIG_READONLY", "1", 1));
    CHECK(RegSetValueExA(key, "Data", 0, REG_BINARY, nullptr, 0) == ERROR_ACCESS_DENIED);
    CHECK(RegDeleteKeyA(HKEY_CURRENT_USER, test_key) == ERROR_ACCESS_DENIED);
    read_existing();
    CHECK(!unsetenv("RA2_CONFIG_READONLY"));
    CHECK(!RegDeleteValueA(key, "data"));
    CHECK(RegDeleteValueA(key, "Data") == ERROR_FILE_NOT_FOUND);
    CHECK(!RegDeleteKeyA(HKEY_CURRENT_USER, test_key));
    CHECK(RegDeleteValueA(key, nullptr) == ERROR_KEY_DELETED);
    CHECK(!RegCloseKey(key));

    auto file = sandbox.directory / "ra2-decomp" / "registry";
    std::ofstream(file, std::ios::trunc) << "truncated";
    CHECK(create(HKEY_CURRENT_USER, test_key, &key) == ERROR_BADDB);
    CHECK(fs::file_size(file) == 9);
    auto other = sandbox.directory / "other";
    fs::rename(file, other);
    fs::create_symlink(other, file);
    CHECK(create(HKEY_CURRENT_USER, test_key, &key) == ERROR_ACCESS_DENIED);
    CHECK(fs::file_size(other) == 9);
}
} // namespace

int main(int argc, char **argv)
{
    try {
        if (argc == 2 && !std::strcmp(argv[1], "read"))
            read_existing();
        else {
            test_registry(argv[0]);
            default_directory();
        }
        return 0;
    } catch (const std::exception &error) {
        std::fprintf(stderr, "%s\n", error.what());
        return 1;
    }
}
