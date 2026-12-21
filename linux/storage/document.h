// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "compound.h"
#include "file_path.h"
#include <atomic>
#include <map>
#include <memory>
#include <mutex>
#include <new>
#include <windows.h>
#include <ole2.h>
#include <propidl.h>

namespace ra2::storage
{
static_assert(sizeof(WCHAR) == 2 && sizeof(DWORD) == 4 && sizeof(GUID) == 16);
using Guard = std::lock_guard<std::recursive_mutex>;
inline const Name summary = u"\005SummaryInformation";

template <class F> HRESULT checked(F operation) noexcept
{
    try {
        return operation();
    } catch (const Malformed&) {
        return STG_E_DOCFILECORRUPT;
    } catch (const std::bad_alloc&) {
        return E_OUTOFMEMORY;
    }
}

struct Document {
    files::Path path;
    int fd = -1;
    DWORD mode = 0;
    bool placeholder = false, dirty = false;
    Streams streams;
    // Cloned cursors hold the same exclusive name until the last one closes.
    std::map<Name, std::size_t, NameLess> busy;
    std::recursive_mutex mutex;
    ~Document();
    bool current() const;
    bool fits(const Bytes& target, std::size_t length) const;
    HRESULT commit();
};

// A document outlives every stream and property handle referring to it.
// All modes used by the engine require exclusive access to each open stream.
struct Element {
    std::shared_ptr<Document> doc;
    Streams::iterator item;
    DWORD mode;
    Element(const std::shared_ptr<Document>& d, Streams::iterator it, DWORD m) : doc(d), item(it), mode(m)
    {
        ++doc->busy[it->first];
    }
    ~Element()
    {
        Guard lock(doc->mutex);
        auto handle = doc->busy.find(item->first);
        if (--handle->second == 0) doc->busy.erase(handle);
    }
    Bytes& data() { return item->second; }
    bool writable() const { return (mode & STGM_READWRITE) != 0; }
};

template <class Impl, class Interface, class... Others> class Com : public Interface, public Others...
{
    std::atomic<ULONG> refs{1};

  public:
    ULONG STDMETHODCALLTYPE AddRef() noexcept override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() noexcept override
    {
        const auto n = --refs;
        if (!n) delete static_cast<Impl*>(this);
        return n;
    }
};

void validate_metadata(const Streams& streams);
Bytes empty_summary();
IPropertyStorage* property_handle(const std::shared_ptr<Document>& doc, Streams::iterator item,
                                  DWORD mode);
} // namespace ra2::storage
