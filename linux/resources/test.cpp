// SPDX-License-Identifier: GPL-3.0-or-later
#include "resources.h"
#include "resource_ids.h"
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <windows.h>
#include <winver.h>

#define CHECK(expr) do { if (!(expr)) { std::fprintf(stderr, "%d: %s\n", __LINE__, #expr); return 1; } } while (false)

namespace {
struct Header {
    std::uint32_t size, header;
    std::uint16_t type_marker, type, id_marker, id;
    std::uint32_t data_version;
    std::uint16_t flags, language;
    std::uint32_t version, characteristics;
};
static_assert(sizeof(Header) == 32);
} // namespace

int main(int argc, char **argv)
{
    using ra2::resources::dialog;
    CHECK(argc == 2);
    auto file = std::fopen(argv[1], "rb");
    CHECK(file);
    auto module = GetModuleHandleA(nullptr);
    CHECK(module);
    char path[MAX_PATH];
    DWORD cookie = 42;
    CHECK(GetModuleFileNameA(module, path, sizeof(path)));
    CHECK(!GetFileVersionInfoSizeA("unknown.exe", &cookie) && cookie == 0);
    const auto size = GetFileVersionInfoSizeA(path, &cookie);
    CHECK(size >= sizeof(VS_FIXEDFILEINFO));
    std::vector<unsigned char> info(size);
    CHECK(!GetFileVersionInfoA(path, cookie, size - 1, info.data()));
    CHECK(GetLastError() == ERROR_INSUFFICIENT_BUFFER);
    CHECK(GetFileVersionInfoA(path, cookie, size, info.data()));
    void* value = nullptr;
    UINT length = 0;
    CHECK(VerQueryValueA(info.data(), "\\", &value, &length));
    CHECK(length == sizeof(VS_FIXEDFILEINFO));
    auto* version = static_cast<VS_FIXEDFILEINFO*>(value);
    CHECK(version->dwSignature == VS_FFI_SIGNATURE && version->dwFileVersionMS == 0x10000);
    CHECK(version->dwFileVersionLS == 0x10001);
    CHECK(VerQueryValueA(info.data(), "\\VarFileInfo\\Translation", &value, &length));
    CHECK(length == 4);
    auto* translation = static_cast<WORD*>(value);
    CHECK(translation[0] == 0x409 && translation[1] == 1200);
    CHECK(VerQueryValueA(info.data(), "\\StringFileInfo\\040904B0\\ProductVersion", &value, &length));
    CHECK(length == 5 && !std::strcmp(static_cast<char*>(value), "1.11"));
    CHECK(static_cast<unsigned char*>(value) >= info.data() &&
          static_cast<unsigned char*>(value) + length <= info.data() + size);
    CHECK(!VerQueryValueA(info.data(), "\\StringFileInfo\\040904b0\\Missing", &value, &length));
    CHECK(!value && !length && translation[0] == 0x409);
    CHECK(!VerQueryValueA(nullptr, "\\", &value, &length));

    int total = 0, basic = 0, extended = 0;
    unsigned controls = 0;
    Header h{};
    // Use the actual .res emitted by llvm-rc as an independent reference.
    while (std::fread(&h, sizeof(h), 1, file) == 1) {
        CHECK(h.header == sizeof(h) && h.type_marker == 0xffff && h.id_marker == 0xffff);
        if (!h.size) continue;
        CHECK(h.language == 0x409 && h.size < 1024 * 1024);
        std::vector<unsigned char> bytes((h.size + 3) & ~3u);
        CHECK(std::fread(bytes.data(), 1, bytes.size(), file) == bytes.size());
        auto handle = FindResourceA(module, MAKEINTRESOURCEA(h.id), MAKEINTRESOURCEA(h.type));
        CHECK(handle && SizeofResource(module, handle) == h.size);
        auto loaded = LoadResource(nullptr, handle);
        const auto *ptr = LockResource(loaded);
        CHECK(ptr && ra2_resource_size(ptr) == h.size && !(reinterpret_cast<uintptr_t>(ptr) & 3));
        CHECK(!std::memcmp(ptr, bytes.data(), h.size));
        CHECK(LockResource(LoadResource(module, handle)) == ptr);
        ++total;
        const auto *d = dialog(ptr);
        if (h.type != 5) {
            CHECK(!d);
            continue;
        }
        CHECK(d && d->id == h.id && d->extended == !std::memcmp(ptr, "\1\0\xff\xff", 4));
        const size_t offset = d->extended ? 16 : 8;
        CHECK(d->count == unsigned(bytes[offset] + 256 * bytes[offset + 1]));
        CHECK(d->controls || !d->count);
        controls += d->count;
        if (d->extended) ++extended;
        else ++basic;
    }
    CHECK(std::feof(file) && !std::ferror(file));
    std::fclose(file);
    CHECK(total == 101 && basic == 54 && extended == 45 && controls == 1660);

    auto handle = FindResourceA(nullptr, MAKEINTRESOURCEA(IDD_MAIN_MENU), RT_DIALOG);
    CHECK(handle == FindResourceA(nullptr, "#226", "#5"));
    auto menu = dialog(LockResource(LoadResource(nullptr, handle)));
    CHECK(menu && menu->extended && menu->width == 533 && menu->height == 369);
    CHECK(menu->font_size == 8 && !std::strcmp(menu->font, "MS Sans Serif"));
    CHECK((menu->style & WS_CHILD) && menu->count == 11);
    const auto &exit = menu->controls[0];
    CHECK(exit.id == IDC_EXIT_GAME && !std::strcmp(exit.title, "GUI:ExitGame"));
    CHECK(!std::strcmp(exit.class_name, "Button") && (exit.style & BS_OWNERDRAW));
    CHECK(exit.x == 425 && exit.y == 330 && exit.width == 108 && exit.height == 23);
    auto simple = FindResourceA(nullptr, MAKEINTRESOURCEA(IDD_EXCEPTION_SIMPLE), RT_DIALOG);
    auto dialog_box = dialog(LockResource(LoadResource(nullptr, simple)));
    CHECK(dialog_box && !dialog_box->extended && dialog_box->count == 5);
    CHECK(!std::strcmp(dialog_box->title, "Yuri's Revenge") && dialog_box->controls[0].id == ~0u);
    CHECK(FindResourceA(nullptr, MAKEINTRESOURCEA(IDR_MODE), RT_MENU));
    CHECK(FindResourceA(nullptr, MAKEINTRESOURCEA(1), RT_VERSION));

    CHECK(!FindResourceA(nullptr, "#65536", RT_DIALOG) && GetLastError() == ERROR_RESOURCE_NAME_NOT_FOUND);
    CHECK(!FindResourceA(nullptr, "#226", RT_BITMAP) && GetLastError() == ERROR_RESOURCE_TYPE_NOT_FOUND);
    CHECK(!FindResourceA(reinterpret_cast<HMODULE>(&h), "#226", RT_DIALOG));
    CHECK(GetLastError() == ERROR_MOD_NOT_FOUND);
    CHECK(!SizeofResource(nullptr, nullptr) && !LoadResource(nullptr, nullptr));
    CHECK(!LockResource(reinterpret_cast<HGLOBAL>(&h)) && GetLastError() == ERROR_RESOURCE_DATA_NOT_FOUND);
    CHECK(!ra2_resource_size(nullptr) && !ra2_resource_size(&h) && !dialog(&h));
}
