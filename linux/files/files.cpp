// SPDX-License-Identifier: GPL-3.0-or-later
// Linux implementation of the file interfaces in include/{rawfile,bfiofile}.h.
#include "file_path.h"
#include "ra2_files.h"
#ifdef RA2_PLATFORM_HANDLES
#include "handles.h"
#include <windows.h>
#endif

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <ctime>
#include <fcntl.h>
#include <memory>
#include <new>
#include <sys/stat.h>
#include <unistd.h>
#include <utility>

namespace Game
{
bool IsReadingAudioFile;
}

namespace
{
const char *mode(int rights)
{
    switch (rights) {
    case FileClass::READ:
        return "rb";
    case FileClass::WRITE:
        return "wb";
    case FileClass::READ | FileClass::WRITE:
        return "r+b";
    default:
        return nullptr;
    }
}

// A handle stays valid even when Cache/Free changes the stream's buffer.
// setvbuf is only valid before the first operation on a stream. Duplicating
// the descriptor preserves its offset and does not reopen or truncate a path.
struct File
#ifdef RA2_PLATFORM_HANDLES
    : ra2::platform::FileHandle
#endif
{
    explicit File(std::FILE *fp) : stream(fp) {}
    std::FILE *stream;

    ~File()
    {
        if (stream)
            std::fclose(stream);
#ifdef RA2_PLATFORM_HANDLES
        if (fd >= 0)
            close(fd);
#endif
    }
#ifdef RA2_PLATFORM_HANDLES
    // Metadata callers may outlive the stream or a change of its buffer.
    int fd = -1;
    int descriptor() const override { return fd; }
#endif

    bool rebuffer(void *data, int length, int rights)
    {
        if (std::fflush(stream) != 0)
            return false;
        int fd = fcntl(fileno(stream), F_DUPFD_CLOEXEC, 0);
        if (fd == -1)
            return false;
        std::FILE *next = fdopen(fd, mode(rights));
        if (!next) {
            close(fd);
            return false;
        }
        if (std::setvbuf(next, static_cast<char *>(data), data ? _IOFBF : _IONBF, length)) {
            std::fclose(next);
            return false;
        }
        std::fclose(stream);
        stream = next;
        return true;
    }
};

auto acquire(void *handle)
{
#ifdef RA2_PLATFORM_HANDLES
    return ra2::platform::lookup<File>(handle);
#else
    return static_cast<File *>(handle);
#endif
}

bool rebuffer(void *handle, void *data, int size, int rights)
{
    auto file = acquire(handle);
    return file && file->rebuffer(data, size, rights);
}

int file_size(int fd)
{
    struct stat status;
    if (fstat(fd, &status) != 0)
        return 0;
    return static_cast<int>(std::min<off_t>(status.st_size, INT_MAX));
}

unsigned dos_time(const std::tm &t)
{
    if (t.tm_year < 80 || t.tm_year > 207)
        return 0;
    return (unsigned(t.tm_year - 80) << 25) | ((t.tm_mon + 1) << 21) | (t.tm_mday << 16) |
           (t.tm_hour << 11) | (t.tm_min << 5) | (t.tm_sec >> 1);
}
} // namespace

RawFileClass::RawFileClass(const char *name) : RawFileClass() { RawFileClass::Set_Name(name); }

RawFileClass::~RawFileClass()
{
    RawFileClass::Close();
    if (Allocated)
        std::free(const_cast<char *>(Filename));
}

void RawFileClass::Error(int error, int, const char *) { errno = error; }

const char *RawFileClass::Set_Name(const char *name)
{
    // name may point to File_Name() or a substring of it.
    char *copy = name ? strdup(name) : nullptr;
    if (name && !copy) {
        Error(ENOMEM, false, name);
        return nullptr;
    }
    if (Allocated)
        std::free(const_cast<char *>(Filename));
    Filename = copy;
    Allocated = copy != nullptr;
    BiasStart = 0;
    BiasLength = -1;
    return Filename;
}

int RawFileClass::Open(const char *name, int rights)
{
    Close();
    return Set_Name(name) && Open(rights);
}

int RawFileClass::Open(int rights)
{
    RawFileClass::Close();
    if (!mode(rights)) {
        Error(EINVAL, false, Filename);
        return false;
    }
    int fd = ra2::files::open_file(Filename, rights, BiasLength >= 0);
    if (fd == -1)
        return false;
    auto *fp = fdopen(fd, mode(rights));
    if (!fp) {
        close(fd);
        return false;
    }
    std::unique_ptr<File> file(new (std::nothrow) File(fp));
    if (!file) {
        std::fclose(fp);
        return false;
    }
    if (std::setvbuf(fp, nullptr, _IONBF, 0) || (BiasStart && fseeko(fp, BiasStart, SEEK_SET)))
        return false;
#ifdef RA2_PLATFORM_HANDLES
    file->fd = fcntl(fd, F_DUPFD_CLOEXEC, 0);
    if (file->fd < 0)
        return false;
    auto key = ra2::platform::publish(std::move(file));
    if (!key)
        return false;
    Handle = key;
#else
    Handle = file.release();
#endif
    Rights = rights;
    return true;
}

bool RawFileClass::Is_Available(int)
{
    if (RawFileClass::Is_Open())
        return true;
    int fd = ra2::files::open_file(Filename, READ);
    if (fd < 0)
        return false;
    close(fd);
    return true;
}

void RawFileClass::Close()
{
    if (!RawFileClass::Is_Open())
        return;
    auto key = std::exchange(Handle, NULL_HANDLE);
    auto file = acquire(key);
    if (!file)
        return;
    int result = std::fclose(std::exchange(file->stream, nullptr));
#ifdef RA2_PLATFORM_HANDLES
    CloseHandle(key);
#else
    delete file;
#endif
    if (result != 0)
        Error(errno, false, Filename);
}

int RawFileClass::Read(void *buffer, int size)
{
    if (!buffer || size <= 0)
        return 0;
    bool temporary = !RawFileClass::Is_Open();
    if (temporary && !Open(READ))
        return 0;
    if (!(Rights & READ)) {
        Error(EBADF, false, Filename);
        return 0;
    }
    auto file = acquire(Handle);
    if (!file)
        return 0;
    auto *fp = file->stream;
    if (BiasLength >= 0)
        size = std::min(size, BiasLength - RawFileClass::Seek(0));
    int count = 0;
    if ((Rights & WRITE) && fseeko(fp, 0, SEEK_CUR) != 0)
        Error(errno, false, Filename);
    else if (size > 0) {
        count = static_cast<int>(std::fread(buffer, 1, size, fp));
        if (std::ferror(fp))
            Error(errno, false, Filename);
    }
    Game::IsReadingAudioFile = false;
    if (temporary)
        Close();
    return count;
}

int RawFileClass::Write(const void *buffer, int size)
{
    if (!buffer || size <= 0)
        return 0;
    bool temporary = !RawFileClass::Is_Open();
    if (temporary && !Open(WRITE))
        return 0;
    if (!(Rights & WRITE)) {
        Error(EBADF, false, Filename);
        return 0;
    }
    auto file = acquire(Handle);
    if (!file)
        return 0;
    auto *fp = file->stream;
    int pos = RawFileClass::Seek(0);
    size = std::min(size, (BiasLength >= 0 ? BiasLength : INT_MAX) - pos);
    int count = 0;
    if ((Rights & READ) && fseeko(fp, 0, SEEK_CUR) != 0)
        Error(errno, false, Filename);
    else if (size > 0) {
        count = static_cast<int>(std::fwrite(buffer, 1, size, fp));
        if (count != size)
            Error(errno, false, Filename);
    }
    if (temporary)
        Close();
    return count;
}

int RawFileClass::Raw_Seek(int pos, int dir)
{
    if (!RawFileClass::Is_Open()) {
        Error(EBADF, false, Filename);
        return 0;
    }
    auto file = acquire(Handle);
    if (!file)
        return 0;
    auto *fp = file->stream;
    if ((pos || dir != SEEK_CUR) && fseeko(fp, pos, dir) != 0) {
        Error(errno, false, Filename);
        return 0;
    }
    off_t now = ftello(fp);
    if (now < 0 || now > INT_MAX) {
        Error(now < 0 ? errno : EOVERFLOW, false, Filename);
        return 0;
    }
    return static_cast<int>(now);
}

int RawFileClass::Seek(int pos, int dir)
{
    if (!RawFileClass::Is_Open())
        return 0;
    if (pos == 0 && dir == SEEK_CUR)
        return std::max(0, Raw_Seek(0) - BiasStart);
    std::int64_t target = pos;
    switch (dir) {
    case SEEK_SET:
        break;
    case SEEK_CUR:
        target += Raw_Seek(0) - BiasStart;
        break;
    case SEEK_END:
        target += RawFileClass::Size();
        break;
    default:
        Error(EINVAL, false, Filename);
        return 0;
    }
    int limit = BiasLength >= 0 ? BiasLength : INT_MAX;
    int relative = static_cast<int>(std::clamp<std::int64_t>(target, 0, limit));
    return std::max(0, Raw_Seek(BiasStart + relative, SEEK_SET) - BiasStart);
}

int RawFileClass::Size()
{
    if (BiasLength >= 0)
        return BiasLength;
    if (RawFileClass::Is_Open()) {
        auto file = acquire(Handle);
        if (!file)
            return 0;
        auto *fp = file->stream;
        if ((Rights & WRITE) && std::fflush(fp))
            Error(errno, false, Filename);
        return file_size(fileno(fp));
    }
    int fd = ra2::files::open_file(Filename, READ);
    if (fd == -1)
        return 0;
    int size = file_size(fd);
    close(fd);
    return size;
}

void RawFileClass::Bias(int start, int length)
{
    // Offsets inside nested MIX files are relative to the current window.
    if (start == 0 && length == -1) {
        BiasStart = 0;
        BiasLength = -1;
    } else if (start < 0 || length < -1) {
        BiasLength = 0;
        Error(EINVAL, false, Filename);
    } else {
        int available = RawFileClass::Size();
        start = std::min(start, available);
        BiasStart += start;
        BiasLength = available - start;
        if (length >= 0)
            BiasLength = std::min(length, BiasLength);
    }
    if (RawFileClass::Is_Open())
        RawFileClass::Seek(0, SEEK_SET);
}

int RawFileClass::Create()
{
    Close();
    if (!Open(WRITE))
        return false;
    Close();
    return true;
}

int RawFileClass::Delete()
{
    Close();
    return ra2::files::remove_file(Filename);
}

unsigned RawFileClass::Get_Date_Time()
{
    if (!RawFileClass::Is_Open())
        return 0;
    struct stat status;
    std::tm utc;
    auto file = acquire(Handle);
    if (!file || fstat(fileno(file->stream), &status) || !gmtime_r(&status.st_mtime, &utc))
        return 0;
    return dos_time(utc);
}

bool RawFileClass::Set_Date_Time(unsigned value)
{
    if (!RawFileClass::Is_Open() || !value)
        return false;
    std::tm utc{};
    utc.tm_year = YEAR(value) - 1900;
    utc.tm_mon = MONTH(value) - 1;
    utc.tm_mday = DAY(value);
    utc.tm_hour = HOUR(value);
    utc.tm_min = MINUTE(value);
    utc.tm_sec = SECOND(value);
    const timespec times[] = {{0, UTIME_OMIT}, {timegm(&utc), 0}};
    auto file = acquire(Handle);
    if (!file)
        return 0;
    auto *fp = file->stream;
    return dos_time(utc) == value && std::fflush(fp) == 0 && futimens(fileno(fp), times) == 0;
}

BufferIOFileClass::BufferIOFileClass()
    : IsAllocated(false), IsOpen(false), IsDiskOpen(false), IsCached(false), IsChanged(false),
      UseBuffer(false), BufferRights(0), Buffer(nullptr), BufferSize(0), BufferPos(0),
      BufferFilePos(0), BufferChangeBeg(-1), BufferChangeEnd(-1), FileSize(0), FilePos(0),
      TrueFileStart(0)
{
}

BufferIOFileClass::BufferIOFileClass(const char *name) : BufferIOFileClass() { Set_Name(name); }

BufferIOFileClass::~BufferIOFileClass()
{
    BufferIOFileClass::Close();
    Free();
}

bool BufferIOFileClass::Cache(int size, void *ptr)
{
    if (UseBuffer)
        return !size && !ptr;
    if (size < 0 || (ptr && size < MINIMUM_BUFFER_SIZE)) {
        Error(EINVAL);
        return false;
    }
    const int capacity = size ? std::max<int>(size, MINIMUM_BUFFER_SIZE) : Size();
    if (!capacity)
        return false;
    auto *data = ptr ? static_cast<char *>(ptr) : new (std::nothrow) char[capacity];
    if (!data)
        return false;
    if (BASECLASS::Is_Open() && !rebuffer(Get_File_Handle(), data, capacity, Rights)) {
        if (!ptr)
            delete[] data;
        return false;
    }
    IsAllocated = !ptr;
    Buffer = data;
    BufferSize = capacity;
    UseBuffer = true;
    return true;
}

void BufferIOFileClass::Free()
{
    if (!UseBuffer)
        return;
    if (BASECLASS::Is_Open() && !rebuffer(Get_File_Handle(), nullptr, 0, Rights)) {
        Error(errno);
        BASECLASS::Close();
    }
    if (IsAllocated)
        delete[] static_cast<char *>(Buffer);
    Buffer = nullptr;
    BufferSize = 0;
    IsAllocated = IsChanged = UseBuffer = false;
}

bool BufferIOFileClass::Commit()
{
    if (!IsChanged || !BASECLASS::Is_Open())
        return false;
    auto file = acquire(Get_File_Handle());
    if (!file || std::fflush(file->stream)) {
        Error(errno);
        return false;
    }
    IsChanged = false;
    return true;
}

const char *BufferIOFileClass::Set_Name(const char *name)
{
    Commit();
    return BASECLASS::Set_Name(name);
}

bool BufferIOFileClass::Is_Available(int forced) { return BASECLASS::Is_Available(forced); }

bool BufferIOFileClass::Is_Open() const { return BASECLASS::Is_Open(); }

int BufferIOFileClass::Open(const char *name, int rights)
{
    Close();
    return Set_Name(name) && Open(rights);
}

int BufferIOFileClass::Open(int rights)
{
    BufferIOFileClass::Close();
    if (!BASECLASS::Open(rights))
        return false;
    if (UseBuffer && !rebuffer(Get_File_Handle(), Buffer, BufferSize, rights)) {
        BASECLASS::Close();
        return false;
    }
    return true;
}

int BufferIOFileClass::Read(void *buffer, int size) { return BASECLASS::Read(buffer, size); }

int BufferIOFileClass::Write(const void *buffer, int size)
{
    int count = BASECLASS::Write(buffer, size);
    if (UseBuffer && count && BASECLASS::Is_Open())
        IsChanged = true;
    return count;
}

int BufferIOFileClass::Seek(int pos, int dir) { return BASECLASS::Seek(pos, dir); }

int BufferIOFileClass::Size() { return BASECLASS::Size(); }

void BufferIOFileClass::Close()
{
    Commit();
    BASECLASS::Close();
    IsChanged = false;
}
