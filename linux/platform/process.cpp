// SPDX-License-Identifier: GPL-3.0-or-later
#ifdef __APPLE__
#include <mach/mach.h>
#include <mach/mach_vm.h>
#endif
#include <windows.h>
#include <shellapi.h>
#include <unistd.h>
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <limits>

namespace {
BOOL unavailable(DWORD err = ERROR_CALL_NOT_IMPLEMENTED)
{
    SetLastError(err);
    return FALSE;
}

char executable;
} // namespace

HMODULE WINAPI GetModuleHandleA(LPCSTR name)
{
    if (!name) return reinterpret_cast<HMODULE>(&executable);
    SetLastError(ERROR_MOD_NOT_FOUND);
    return nullptr;
}

DWORD WINAPI GetModuleFileNameA(HMODULE module, LPSTR out, DWORD n)
{
    if (!out || !n) return unavailable(ERROR_INSUFFICIENT_BUFFER);
    if (module && module != GetModuleHandleA(nullptr)) return unavailable(ERROR_MOD_NOT_FOUND);
    // WinMain chdirs to this path. Keep it inside the selected game directory.
    const char path[] = "C:\\ra2";
    if (n < sizeof(path)) {
        std::memcpy(out, path, n - 1);
        out[n-1] = 0;
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return n;
    }
    std::memcpy(out, path, sizeof(path));
    return sizeof(path)-1;
}

void WINAPI GetStartupInfoA(STARTUPINFOA* info)
{
    if (info) {
        *info = {};
        info->cb = sizeof(*info);
        info->wShowWindow = SW_SHOWNORMAL;
    }
}

void WINAPI GlobalMemoryStatus(MEMORYSTATUS* info)
{
    if (!info) return;
    *info = {};
    info->dwLength = sizeof(*info);
    const long size = sysconf(_SC_PAGESIZE);
    const long total = sysconf(_SC_PHYS_PAGES);
#ifdef __APPLE__
    vm_statistics64_data_t stats{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    auto host = mach_host_self();
    auto result = host_statistics64(host, HOST_VM_INFO64,
                                    reinterpret_cast<host_info64_t>(&stats), &count);
    mach_port_deallocate(mach_task_self(), host);
    if (result != KERN_SUCCESS) return;
    const long avail = std::min(total, long(stats.free_count) + stats.inactive_count);
#else
    const long avail = sysconf(_SC_AVPHYS_PAGES);
#endif
    if (size <= 0 || total <= 0 || avail < 0) return;
    auto bytes = [size](long n) {
        return std::min<uint64_t>(UINT32_MAX, uint64_t(size) * n);
    };
    info->dwMemoryLoad = 100 - (uint64_t(avail) * 100 / total);
    info->dwTotalPhys = bytes(total);
    info->dwAvailPhys = bytes(avail);
    info->dwTotalVirtual = uint32_t(INT32_MAX);
    info->dwAvailVirtual = std::min<SIZE_T>(info->dwAvailPhys, info->dwTotalVirtual);
}

BOOL WINAPI GetVersionExA(OSVERSIONINFOA* info)
{
    if (!info || info->dwOSVersionInfoSize < sizeof(*info)) return unavailable(ERROR_INVALID_PARAMETER);
    // The supported Win32 API subset targets _WIN32_WINNT=0x0501.
    info->dwMajorVersion = 5;
    info->dwMinorVersion = 1;
    info->dwBuildNumber = 0;
    info->dwPlatformId = VER_PLATFORM_WIN32_NT;
#ifdef __APPLE__
    std::strcpy(info->szCSDVersion, "macOS");
#else
    std::strcpy(info->szCSDVersion, "Linux");
#endif
    return TRUE;
}

DWORD WINAPI FormatMessageA(DWORD flags, LPCVOID source, DWORD id, DWORD, LPSTR out, DWORD n, va_list*)
{
    if (!out || !n || (flags & FORMAT_MESSAGE_ALLOCATE_BUFFER)) return unavailable(ERROR_INVALID_PARAMETER);
    const char* message = nullptr;
    if (flags & FORMAT_MESSAGE_FROM_STRING) message = static_cast<const char*>(source);
    else if (flags & FORMAT_MESSAGE_FROM_SYSTEM) {
        switch (id) {
        case ERROR_SUCCESS: message = "Success"; break;
        case ERROR_FILE_NOT_FOUND: message = "File not found"; break;
        case ERROR_ACCESS_DENIED: message = "Access denied"; break;
        case ERROR_INVALID_HANDLE: message = "Invalid handle"; break;
        case ERROR_INVALID_PARAMETER: message = "Invalid parameter"; break;
#ifdef __APPLE__
        case ERROR_CALL_NOT_IMPLEMENTED: message = "Unsupported on macOS"; break;
#else
        case ERROR_CALL_NOT_IMPLEMENTED: message = "Unsupported on Linux"; break;
#endif
        case ERROR_PRIVILEGE_NOT_HELD: message = "Insufficient privileges"; break;
        case ERROR_NOT_ENOUGH_MEMORY: message = "Out of memory"; break;
        }
    }
    const int written = message ? std::snprintf(out, n, "%s", message) :
                                  std::snprintf(out, n, "Win32 error %lu", static_cast<unsigned long>(id));
    if (written < 0 || unsigned(written) >= n) return unavailable(ERROR_INSUFFICIENT_BUFFER);
    return written;
}

// Windows executables, DLLs and PE resources cannot be loaded by this native executable.
HMODULE WINAPI LoadLibraryA(LPCSTR) { SetLastError(ERROR_MOD_NOT_FOUND); return nullptr; }
BOOL WINAPI FreeLibrary(HMODULE) { return unavailable(ERROR_INVALID_HANDLE); }
FARPROC WINAPI GetProcAddress(HMODULE, LPCSTR) { SetLastError(ERROR_PROC_NOT_FOUND); return nullptr; }

BOOL WINAPI CreateProcessA(LPCSTR, LPSTR, SECURITY_ATTRIBUTES*, SECURITY_ATTRIBUTES*, BOOL, DWORD,
                           void*, LPCSTR, STARTUPINFOA*, PROCESS_INFORMATION* info)
{
    if (info) *info = {};
    return unavailable(ERROR_BAD_EXE_FORMAT);
}

BOOL WINAPI TerminateProcess(HANDLE, UINT) { return unavailable(ERROR_INVALID_HANDLE); }
BOOL WINAPI GetExitCodeProcess(HANDLE, DWORD*) { return unavailable(ERROR_INVALID_HANDLE); }
DWORD WINAPI WaitForInputIdle(HANDLE, DWORD) { SetLastError(ERROR_INVALID_HANDLE); return WAIT_FAILED; }
HINSTANCE WINAPI FindExecutableA(LPCSTR, LPCSTR, LPSTR out)
{
    if (out) *out = 0;
    return reinterpret_cast<HINSTANCE>(SE_ERR_NOASSOC);
}
UINT WINAPI GetWindowsDirectoryA(LPSTR out, UINT n)
{
    if (out && n) *out = 0;
    return unavailable(ERROR_PATH_NOT_FOUND);
}
BOOL WINAPI WinHelpA(HWND, LPCSTR, UINT, ULONG_PTR) { return unavailable(); }

BOOL WINAPI GetComputerNameA(LPSTR result, DWORD* capacity)
{
    char hostname[256]{};
    if (!capacity || gethostname(hostname, sizeof(hostname)-1)) return unavailable(ERROR_INVALID_PARAMETER);
    const auto n = std::strlen(hostname);
    if (!result || *capacity <= n) {
        *capacity = n+1;
        return unavailable(ERROR_BUFFER_OVERFLOW);
    }
    std::memcpy(result, hostname, n+1);
    *capacity = n;
    return TRUE;
}

void WINAPI ExitProcess(DWORD code) { std::exit(code); }
HANDLE WINAPI GetCurrentProcess() { return reinterpret_cast<HANDLE>(-1); }
BOOL WINAPI AllocConsole() { return unavailable(); }
BOOL WINAPI FreeConsole() { return unavailable(); }
BOOL WINAPI VirtualProtect(void*, SIZE_T, DWORD, DWORD*) { return unavailable(); }
BOOL WINAPI FlushInstructionCache(HANDLE, const void*, SIZE_T) { return unavailable(); }

// Only for the diagnostic code that examines a saved stack frame.
SIZE_T WINAPI VirtualQuery(const void* ptr, MEMORY_BASIC_INFORMATION* info, SIZE_T n)
{
    if (!info || n < sizeof(*info)) return unavailable(ERROR_INVALID_PARAMETER);
#ifdef __APPLE__
    const auto address = reinterpret_cast<mach_vm_address_t>(ptr);
    mach_vm_address_t start = address;
    mach_vm_size_t size = 0;
    vm_region_basic_info_data_64_t region{};
    mach_msg_type_number_t count = VM_REGION_BASIC_INFO_COUNT_64;
    mach_port_t object = MACH_PORT_NULL;
    auto result = mach_vm_region(mach_task_self(), &start, &size, VM_REGION_BASIC_INFO_64,
                                  reinterpret_cast<vm_region_info_t>(&region), &count, &object);
    if (MACH_PORT_VALID(object)) mach_port_deallocate(mach_task_self(), object);
    // mach_vm_region returns the next mapped area when the address is in a gap.
    if (result != KERN_SUCCESS || start > address || address - start >= size)
        return unavailable(ERROR_INVALID_ADDRESS);
    *info = {};
    info->AllocationBase = info->BaseAddress = reinterpret_cast<void*>(start);
    info->RegionSize = size;
    info->State = MEM_COMMIT;
    info->Type = region.shared ? MEM_MAPPED : MEM_PRIVATE;
    const auto mode = region.protection;
    info->AllocationProtect = info->Protect = mode & VM_PROT_EXECUTE ?
        (mode & VM_PROT_WRITE ? PAGE_EXECUTE_READWRITE : mode & VM_PROT_READ ? PAGE_EXECUTE_READ : PAGE_EXECUTE) :
        (mode & VM_PROT_WRITE ? PAGE_READWRITE : mode & VM_PROT_READ ? PAGE_READONLY : PAGE_NOACCESS);
    return sizeof(*info);
#else
    auto file = std::fopen("/proc/self/maps", "r");
    if (!file) return unavailable();
    char line[4096], mode[5];
    unsigned long start, end;
    const uintptr_t address = reinterpret_cast<uintptr_t>(ptr);
    while (std::fgets(line, sizeof(line), file)) {
        if (std::sscanf(line, "%lx-%lx %4s", &start, &end, mode) != 3 || address < start || address >= end)
            continue;
        *info = {};
        info->AllocationBase = info->BaseAddress = reinterpret_cast<void*>(start);
        info->RegionSize = end-start;
        info->State = MEM_COMMIT;
        info->Type = mode[3] == 'p' ? MEM_PRIVATE : MEM_MAPPED;
        info->AllocationProtect = info->Protect =
            mode[2] == 'x' ? (mode[0] == 'r' ? PAGE_EXECUTE_READ : PAGE_EXECUTE) :
            mode[1] == 'w' ? PAGE_READWRITE : mode[0] == 'r' ? PAGE_READONLY : PAGE_NOACCESS;
        std::fclose(file);
        return sizeof(*info);
    }
    std::fclose(file);
    return unavailable(ERROR_INVALID_ADDRESS);
#endif
}

BOOL WINAPI IsBadReadPtr(const void* ptr, UINT_PTR size)
{
    if (!size) return FALSE;
    MEMORY_BASIC_INFORMATION info;
    if (!VirtualQuery(ptr, &info, sizeof(info)) || info.Protect == PAGE_NOACCESS ||
        info.Protect == PAGE_EXECUTE) return TRUE;
    auto offset = uintptr_t(ptr) - uintptr_t(info.BaseAddress);
    return size > info.RegionSize - offset;
}
BOOL WINAPI IsBadCodePtr(FARPROC code)
{
    MEMORY_BASIC_INFORMATION info;
    return !VirtualQuery(reinterpret_cast<void*>(code), &info, sizeof(info)) ||
           (info.Protect != PAGE_EXECUTE_READ && info.Protect != PAGE_EXECUTE);
}
