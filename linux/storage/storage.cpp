// SPDX-License-Identifier: GPL-3.0-or-later
#include "document.h"
#include "memory_stream.h"
#include "save_document.h"
#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>
#define RA2_WIDE_IMPLEMENTATION
#include "ra2_wide.h"

namespace ra2::storage
{
namespace
{
HRESULT file_error()
{
    switch (errno) {
    case ENOENT:
        return STG_E_FILENOTFOUND;
    case ENOTDIR:
        return STG_E_PATHNOTFOUND;
    case EEXIST:
        return STG_E_FILEALREADYEXISTS;
    case EINVAL:
    case ENAMETOOLONG:
        return STG_E_INVALIDNAME;
    case ENOSPC:
    case EFBIG:
        return STG_E_MEDIUMFULL;
    case EWOULDBLOCK:
        return STG_E_SHAREVIOLATION;
    default:
        return STG_E_ACCESSDENIED;
    }
}
HRESULT write_file(int fd, const Bytes& data)
{
    std::size_t done = 0;
    while (done < data.size()) {
        ssize_t n = write(fd, data.data() + done, data.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return STG_E_WRITEFAULT;
        done += n;
    }
    return fsync(fd) == 0 ? S_OK : STG_E_WRITEFAULT;
}
HRESULT read_file(int fd, Bytes& data)
{
    std::size_t done = 0;
    while (done < data.size()) {
        ssize_t n = read(fd, data.data() + done, data.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return STG_E_READFAULT;
        done += n;
    }
    return S_OK;
}
bool allowed(DWORD mode, bool create, bool root)
{
    const DWORD access = mode & 3;
    const DWORD sharing = mode & 0x70;
    if (mode & ~(3 | 0x70 | (create ? STGM_CREATE : 0))) return false;
    if (access != STGM_READWRITE && (create || access != STGM_READ)) return false;
    return sharing == STGM_SHARE_EXCLUSIVE || (root && !access && sharing == STGM_SHARE_DENY_WRITE);
}
Name stream_name(const WCHAR* text)
{
    Name name;
    if (text)
        while (name.size() <= 31 && text[name.size()])
            name.push_back(text[name.size()]);
    return name;
}
} // namespace

bool Document::current() const
{
    struct stat held{}, visible{};
    return fstat(fd, &held) == 0 &&
           fstatat(path.parent, path.leaf.c_str(), &visible, AT_SYMLINK_NOFOLLOW) == 0 &&
           held.st_dev == visible.st_dev && held.st_ino == visible.st_ino;
}
Document::~Document()
{
    if (fd < 0) return;
    if (placeholder && current()) unlinkat(path.parent, path.leaf.c_str(), 0);
    close(fd);
}
bool Document::fits(const Bytes& target, std::size_t length) const
{
    std::size_t remaining = max_data;
    for (const auto& entry : streams)
        if (&entry.second != &target) remaining -= entry.second.size();
    return length <= remaining;
}
HRESULT Document::commit()
{
    Guard lock(mutex);
    if (!dirty) return S_OK;
    if (!(mode & STGM_READWRITE)) return STG_E_ACCESSDENIED;
    validate_metadata(streams);
    const Bytes data = encode_compound(streams);

    // A failed save must not replace a previous save. Write and sync the
    // complete CFB beside it, then replace the locked file in one rename.
    static std::atomic<unsigned> sequence{0};
    char temp[80];
    int next = -1;
    for (int i = 0; i < 32; ++i) {
        std::snprintf(temp, sizeof(temp), ".ra2-save-%u-%u.tmp", static_cast<unsigned>(getpid()),
                      ++sequence);
        next = openat(path.parent, temp, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
        if (next >= 0 || errno != EEXIST) break;
    }
    if (next < 0) return file_error();
    HRESULT hr = flock(next, LOCK_EX | LOCK_NB) < 0 ? file_error() : write_file(next, data);
    if (SUCCEEDED(hr) && !current()) hr = STG_E_NOTCURRENT;
    if (SUCCEEDED(hr) && renameat(path.parent, temp, path.parent, path.leaf.c_str()) < 0)
        hr = file_error();
    if (FAILED(hr)) {
        unlinkat(path.parent, temp, 0);
        close(next);
        return hr;
    }
    close(fd);
    fd = next;
    dirty = placeholder = false;
    return S_OK;
}

namespace
{
class Stream final : public Com<Stream, IStream>, public Element
{
    std::size_t position = 0;

  public:
    using Element::Element;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) noexcept override
    {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id != IID_IStream && id != IID_ISequentialStream && id != IID_IUnknown) return E_NOINTERFACE;
        *out = static_cast<IStream*>(this);
        AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE Read(void* dst, ULONG length, ULONG* read) noexcept override
    {
        if (read) *read = 0;
        if (!dst && length) return STG_E_INVALIDPOINTER;
        Guard lock(doc->mutex);
        const std::size_t available = position < data().size() ? data().size() - position : 0;
        const auto n = std::min<std::size_t>(length, available);
        if (n) std::memcpy(dst, data().data() + position, n);
        position += n;
        if (read) *read = n;
        return n == length ? S_OK : S_FALSE;
    }
    HRESULT STDMETHODCALLTYPE Write(const void* src, ULONG length, ULONG* written) noexcept override
    {
        if (written) *written = 0;
        if (!src && length) return STG_E_INVALIDPOINTER;
        if (!writable()) return STG_E_ACCESSDENIED;
        if (!length) return S_OK;
        return checked([&]() -> HRESULT {
            Guard lock(doc->mutex);
            if (length > max_data - position || !doc->fits(data(), position + length))
                return STG_E_MEDIUMFULL;
            if (position + length > data().size()) data().resize(position + length);
            std::memcpy(data().data() + position, src, length);
            position += length;
            if (written) *written = length;
            doc->dirty = true;
            return S_OK;
        });
    }
    HRESULT STDMETHODCALLTYPE Seek(LARGE_INTEGER move, DWORD origin,
                                   ULARGE_INTEGER* result) noexcept override
    {
        Guard lock(doc->mutex);
        std::int64_t start;
        switch (origin) {
        case STREAM_SEEK_SET:
            start = 0;
            break;
        case STREAM_SEEK_CUR:
            start = position;
            break;
        case STREAM_SEEK_END:
            start = data().size();
            break;
        default:
            return STG_E_INVALIDFUNCTION;
        }
        if (move.QuadPart < -start || move.QuadPart > static_cast<std::int64_t>(max_data) - start)
            return STG_E_INVALIDFUNCTION;
        position = start + move.QuadPart;
        if (result) result->QuadPart = position;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE SetSize(ULARGE_INTEGER length) noexcept override
    {
        if (!writable()) return STG_E_ACCESSDENIED;
        return checked([&]() -> HRESULT {
            Guard lock(doc->mutex);
            if (length.QuadPart > max_data || !doc->fits(data(), length.QuadPart))
                return STG_E_MEDIUMFULL;
            data().resize(length.QuadPart);
            doc->dirty = true;
            return S_OK;
        });
    }
    HRESULT STDMETHODCALLTYPE Stat(STATSTG* out, DWORD flags) noexcept override
    {
        if (!out) return STG_E_INVALIDPOINTER;
        if (flags != STATFLAG_NONAME) return STG_E_INVALIDFLAG;
        Guard lock(doc->mutex);
        *out = {};
        out->grfMode = mode;
        out->type = STGTY_STREAM;
        out->cbSize.QuadPart = data().size();
        return S_OK;
    }
    // Streams write directly into the containing document. The final
    // IStorage::Commit publishes all streams together, as in Save_Game.
    HRESULT STDMETHODCALLTYPE Commit(DWORD flags) noexcept override
    {
        return flags ? STG_E_INVALIDFLAG : S_OK;
    }
    HRESULT STDMETHODCALLTYPE Revert() noexcept override { return STG_E_INVALIDFUNCTION; }
    HRESULT STDMETHODCALLTYPE Clone(IStream** out) noexcept override
    {
        if (!out) return STG_E_INVALIDPOINTER;
        *out = nullptr;
        return checked([&]() -> HRESULT {
            Guard lock(doc->mutex);
            auto* clone = new Stream(doc, item, mode);
            clone->position = position;
            *out = clone;
            return S_OK;
        });
    }
    HRESULT STDMETHODCALLTYPE CopyTo(IStream* dest, ULARGE_INTEGER length, ULARGE_INTEGER* read,
                                     ULARGE_INTEGER* written) noexcept override
    {
        if (read) read->QuadPart = 0;
        if (written) written->QuadPart = 0;
        if (!dest) return STG_E_INVALIDPOINTER;
        return checked([&]() -> HRESULT {
            // A clone can write into an overlapping range, or dest may be this
            // stream itself. Snapshot only available bytes, never the caller's
            // (possibly UINT64_MAX) request. Don't call another COM object
            // while holding the document mutex.
            Bytes bytes;
            {
                Guard lock(doc->mutex);
                if (!length.QuadPart || position >= data().size()) return S_OK;
                const auto n = std::min<std::uint64_t>(length.QuadPart, data().size() - position);
                bytes.assign(data().begin() + position, data().begin() + position + n);
                position += bytes.size();
                if (read) read->QuadPart = bytes.size();
            }
            ULONG done = 0;
            const HRESULT hr = dest->Write(bytes.data(), bytes.size(), &done);
            if (written) written->QuadPart = done;
            if (FAILED(hr)) return hr;
            return done == bytes.size() ? S_OK : STG_E_MEDIUMFULL;
        });
    }
    HRESULT STDMETHODCALLTYPE LockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) noexcept override
    {
        return STG_E_INVALIDFUNCTION;
    }
    HRESULT STDMETHODCALLTYPE UnlockRegion(ULARGE_INTEGER, ULARGE_INTEGER, DWORD) noexcept override
    {
        return STG_E_INVALIDFUNCTION;
    }
};

class Storage final : public Com<Storage, IStorage, IPropertySetStorage>
{
    std::shared_ptr<Document> doc;

    template <class Make>
    HRESULT element(const Name& name, DWORD mode, bool create, bool property, Make make)
    {
        if (!valid_name(name)) return STG_E_INVALIDNAME;
        if (!allowed(mode, create, false)) return STG_E_INVALIDFLAG;
        if ((mode & STGM_READWRITE) && !(doc->mode & STGM_READWRITE)) return STG_E_ACCESSDENIED;
        Guard lock(doc->mutex);
        if (doc->busy.count(name)) return STG_E_SHAREVIOLATION;
        auto it = doc->streams.find(name);
        if (it == doc->streams.end()) {
            if (!create) return STG_E_FILENOTFOUND;
            if (doc->streams.size() >= max_streams) return STG_E_MEDIUMFULL;
        } else if (create && !(mode & STGM_CREATE))
            return STG_E_FILEALREADYEXISTS;
        if (create) {
            Bytes data = property ? empty_summary() : Bytes{};
            const bool added = it == doc->streams.end();
            if (added) it = doc->streams.emplace(name, Bytes{}).first;
            if (!doc->fits(it->second, data.size())) {
                if (added) doc->streams.erase(it);
                return STG_E_MEDIUMFULL;
            }
            try {
                make(it);
            } catch (...) {
                if (added) doc->streams.erase(it);
                throw;
            }
            it->second.swap(data);
            doc->dirty = true;
        } else
            make(it);
        return S_OK;
    }

  public:
    explicit Storage(std::shared_ptr<Document> d) : doc(std::move(d)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) noexcept override
    {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id == IID_IUnknown || id == IID_IStorage)
            *out = static_cast<IStorage*>(this);
        else if (id == IID_IPropertySetStorage)
            *out = static_cast<IPropertySetStorage*>(this);
        else
            return E_NOINTERFACE;
        AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE CreateStream(LPCOLESTR name, DWORD mode, DWORD r1, DWORD r2,
                                           IStream** out) noexcept override
    {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (r1 || r2) return E_INVALIDARG;
        return checked([&] {
            return element(stream_name(name), mode, true, false,
                           [&](auto it) { *out = new Stream(doc, it, mode); });
        });
    }
    HRESULT STDMETHODCALLTYPE OpenStream(LPCOLESTR name, void* r1, DWORD mode, DWORD r2,
                                         IStream** out) noexcept override
    {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (r1 || r2) return E_INVALIDARG;
        return checked([&] {
            return element(stream_name(name), mode, false, false,
                           [&](auto it) { *out = new Stream(doc, it, mode); });
        });
    }
    HRESULT STDMETHODCALLTYPE Create(REFFMTID id, const CLSID* clsid, DWORD flags, DWORD mode,
                                     IPropertyStorage** out) noexcept override
    {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id != FMTID_SummaryInformation || clsid || flags != PROPSETFLAG_DEFAULT)
            return STG_E_INVALIDFUNCTION;
        return checked([&] {
            return element(summary, mode, true, true,
                           [&](auto it) { *out = property_handle(doc, it, mode); });
        });
    }
    HRESULT STDMETHODCALLTYPE Open(REFFMTID id, DWORD mode, IPropertyStorage** out) noexcept override
    {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id != FMTID_SummaryInformation) return STG_E_FILENOTFOUND;
        return checked([&] {
            return element(summary, mode, false, true,
                           [&](auto it) { *out = property_handle(doc, it, mode); });
        });
    }
    HRESULT STDMETHODCALLTYPE Commit(DWORD flags) noexcept override
    {
        if (flags) return STG_E_INVALIDFLAG;
        return checked([&] { return doc->commit(); });
    }
    HRESULT STDMETHODCALLTYPE Stat(STATSTG* out, DWORD flags) noexcept override
    {
        if (!out) return STG_E_INVALIDPOINTER;
        if (flags != STATFLAG_NONAME) return STG_E_INVALIDFLAG;
        *out = {};
        out->type = STGTY_STORAGE;
        out->grfMode = doc->mode;
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE CreateStorage(LPCOLESTR, DWORD, DWORD, DWORD, IStorage**) noexcept override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE OpenStorage(LPCOLESTR, IStorage*, DWORD, SNB, DWORD,
                                          IStorage**) noexcept override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE CopyTo(DWORD, const IID*, SNB, IStorage*) noexcept override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE MoveElementTo(LPCOLESTR, IStorage*, LPCOLESTR, DWORD) noexcept override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE Revert() noexcept override { return STG_E_INVALIDFUNCTION; }
    HRESULT STDMETHODCALLTYPE EnumElements(DWORD, void*, DWORD, IEnumSTATSTG**) noexcept override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE DestroyElement(LPCOLESTR) noexcept override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE RenameElement(LPCOLESTR, LPCOLESTR) noexcept override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetElementTimes(LPCOLESTR, const FILETIME*, const FILETIME*,
                                              const FILETIME*) noexcept override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE SetClass(REFCLSID) noexcept override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE SetStateBits(DWORD, DWORD) noexcept override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Delete(REFFMTID) noexcept override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Enum(IEnumSTATPROPSETSTG**) noexcept override { return E_NOTIMPL; }
};

enum class Inspection { none, metadata, complete };
HRESULT open_document(LPCOLESTR name, DWORD mode, bool create, IStorage** out,
                      Inspection inspect = Inspection::none)
{
    if (!allowed(mode, create, true)) return STG_E_INVALIDFLAG;
    if (!name || !*name) return STG_E_INVALIDNAME;
    char filename[4096];
    if (!ra2_wide_to_mb(name, -1, filename, sizeof(filename))) return STG_E_INVALIDNAME;
    auto doc = std::make_shared<Document>();
    doc->mode = mode;
    auto& path = doc->path;
    if (inspect != Inspection::none) {
        if (create || mode != STGM_SHARE_DENY_WRITE) return STG_E_ACCESSDENIED;
        if (!path.resolve_inspection(filename)) return file_error();
    } else if (!path.resolve(filename, create)) {
        return file_error();
    }
    const int flags = O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK | ((mode & STGM_READWRITE) ? O_RDWR : O_RDONLY);
    if (create) {
        doc->fd = openat(path.parent, path.leaf.c_str(), flags | O_CREAT | O_EXCL, 0600);
        if (doc->fd >= 0)
            doc->placeholder = true;
        else if (errno != EEXIST || !(mode & STGM_CREATE))
            return file_error();
    }
    struct stat info{};
    if (doc->fd < 0) {
        if (fstatat(path.parent, path.leaf.c_str(), &info, AT_SYMLINK_NOFOLLOW) < 0) return file_error();
        if (!S_ISREG(info.st_mode)) return STG_E_ACCESSDENIED;
        doc->fd = openat(path.parent, path.leaf.c_str(), flags);
        if (doc->fd < 0) return file_error();
    }
    int sharing = (mode & STGM_SHARE_EXCLUSIVE) ? LOCK_EX : LOCK_SH;
    if (flock(doc->fd, sharing | LOCK_NB) < 0) return file_error();
    if (fstat(doc->fd, &info) < 0 || !S_ISREG(info.st_mode)) return STG_E_ACCESSDENIED;
    if (!doc->current()) return STG_E_NOTCURRENT;
    if (create)
        doc->dirty = true;
    else {
        if (info.st_size < 1536 || info.st_size > static_cast<off_t>(max_file) || info.st_size % 512)
            return STG_E_DOCFILECORRUPT;
        if (inspect == Inspection::metadata) {
            doc->streams = read_compound_metadata(doc->fd, info.st_size);
        } else {
            Bytes file(info.st_size);
            const HRESULT hr = read_file(doc->fd, file);
            if (FAILED(hr)) return hr;
            doc->streams = decode_compound(file);
        }
        validate_metadata(doc->streams);
    }
    *out = new Storage(std::move(doc));
    return S_OK;
}
} // namespace

HRESULT open_save_for_inspection(LPCOLESTR name, bool verify_contents, IStorage** out) noexcept
{
    if (!out) return E_POINTER;
    *out = nullptr;
    return checked([&] {
        return open_document(name, STGM_SHARE_DENY_WRITE, false, out,
                             verify_contents ? Inspection::complete : Inspection::metadata);
    });
}

HRESULT memory_stream(IStream** out) noexcept
{
    if (!out) return E_POINTER;
    *out = nullptr;
    return checked([&]() -> HRESULT {
        auto doc = std::make_shared<Document>();
        doc->mode = STGM_READWRITE | STGM_SHARE_EXCLUSIVE;
        auto item = doc->streams.emplace(u"CONTENTS", Bytes{}).first;
        *out = new Stream(doc, item, doc->mode);
        return S_OK;
    });
}
} // namespace ra2::storage

extern "C" HRESULT WINAPI StgCreateDocfile(LPCOLESTR name, DWORD mode, DWORD reserved, IStorage** out)
{
    if (!out) return E_POINTER;
    *out = nullptr;
    if (reserved) return E_INVALIDARG;
    return ra2::storage::checked([&] { return ra2::storage::open_document(name, mode, true, out); });
}
extern "C" HRESULT WINAPI StgOpenStorage(LPCOLESTR name, IStorage* priority, DWORD mode, SNB exclude,
                                         DWORD reserved, IStorage** out)
{
    if (!out) return E_POINTER;
    *out = nullptr;
    if (priority || exclude || reserved) return E_INVALIDARG;
    return ra2::storage::checked([&] { return ra2::storage::open_document(name, mode, false, out); });
}
