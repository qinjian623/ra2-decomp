// SPDX-License-Identifier: GPL-3.0-or-later
// MS-OLEPS simple PropertySetStream with the SummaryInformation FMTID.
// SaveVersionInfo also writes every field to an ordinary fallback stream.
#include "document.h"
#include <algorithm>
#include <cstdlib>
#include <cstring>
#define RA2_WIDE_IMPLEMENTATION
#include "ra2_wide.h"

namespace ra2::storage
{
namespace
{
struct Field {
    U32 id;
    const char16_t* name;
    VARTYPE type;
    // Maximum sizes include the terminating NUL. The fallback reader in
    // src/savever.cpp copies into fixed arrays, including a 64-byte player name.
    U32 units = 0, utf8 = 0;
};
constexpr Field fields[] = {
    {2, u"Scenario Description", VT_LPWSTR, 128},
    {3, u"Player House", VT_LPWSTR, 64},
    {4, u"Player Name", VT_LPWSTR, 64, 64},
    {8, u"Player Name2", VT_LPWSTR, 64, 64},
    {9, u"Version", VT_I4},
    {10, u"Play Time", VT_FILETIME},
    {12, u"Start Time", VT_FILETIME},
    {13, u"Last Save Time", VT_FILETIME},
    {16, u"Internal Version", VT_I4},
    {18, u"Executable Name", VT_LPWSTR, 127, 127},
    {100, u"Scenario Number", VT_I4},
    {101, u"Campaign", VT_I4},
    {102, u"GameType", VT_I4},
};

const Field* field(U32 id)
{
    for (const auto& f : fields)
        if (id == f.id) return &f;
    return nullptr;
}
void validate_text(const Field* f, const Byte* data, U32 units)
{
    require(units && units <= (f ? f->units : 4096u));
    require(!u16(data + (units - 1) * 2));
    std::vector<WCHAR> text(units);
    for (U32 i = 0; i + 1 < units; ++i) {
        text[i] = u16(data + 2 * i);
        require(text[i] != 0);
    }
    int count = ra2_wide_to_mb(text.data(), -1, nullptr, 0);
    require(count > 0 && (!f || !f->utf8 || static_cast<U32>(count) <= f->utf8));
}

// Keep the typed encodings so numeric and FILETIME values can round-trip
// without changing their bit patterns. Each returned range is validated.
using Properties = std::map<U32, Bytes>;
std::size_t property_size(U32 id, const Byte* p, std::size_t length)
{
    require(length >= 8);
    const U32 type = u32(p);
    const Field* f = field(id);
    require(!f || type == f->type);
    if (id == PID_CODEPAGE) require(type == VT_I2);
    switch (type) {
    case VT_I2:
    case VT_I4:
    case VT_UI4:
        return 8;
    case VT_FILETIME:
        require(length >= 12);
        return 12;
    case VT_LPWSTR: {
        const U32 units = u32(p + 4);
        require(units <= (length - 8) / 2 && units <= 4096);
        validate_text(f, p + 8, units);
        const U32 bytes = (8 + 2 * units + 3) & ~3u;
        require(bytes <= length);
        return bytes;
    }
    default:
        throw Malformed{};
    }
}

Properties decode(const Bytes& stream)
{
    require(stream.size() >= 56 && stream.size() <= max_property_bytes);
    const auto* h = stream.data();
    require(u16(h) == 0xfffe && u16(h + 2) <= 1 && u32(h + 24) == 1 &&
            !std::memcmp(h + 28, &FMTID_SummaryInformation, 16));
    const U32 start = u32(h + 44);
    require(start >= 48 && !(start % 4) && start <= stream.size() - 8);
    const auto* section = h + start;
    const U32 length = u32(section), count = u32(section + 4);
    require(length <= stream.size() - start && !(length % 4) && count <= max_properties &&
            length >= 8 + count * 8);
    std::vector<std::pair<U32, U32>> offsets;
    for (U32 i = 0; i < count; ++i) {
        const U32 id = u32(section + 8 + i * 8), pos = u32(section + 12 + i * 8);
        require(id && pos >= 8 + count * 8 && pos < length && !(pos % 4));
        offsets.emplace_back(pos, id);
    }
    std::sort(offsets.begin(), offsets.end());
    Properties props;
    for (U32 i = 0; i < count; ++i) {
        const auto [pos, id] = offsets[i];
        const U32 next = i + 1 < count ? offsets[i + 1].first : length;
        const auto* src = section + pos;
        const auto bytes = property_size(id, src, next - pos);
        require(props.emplace(id, Bytes(src, src + bytes)).second);
    }
    return props;
}

Bytes encode(const Properties& props)
{
    require(props.size() <= max_properties);
    std::size_t bytes = 8 + 8 * props.size();
    for (const auto& [id, value] : props)
        bytes += value.size();
    require(bytes <= max_property_bytes - 48);
    Bytes stream(48 + bytes);
    auto* h = stream.data();
    put16(h, 0xfffe);
    put32(h + 4, 0x00020006);
    put32(h + 24, 1);
    std::memcpy(h + 28, &FMTID_SummaryInformation, 16);
    put32(h + 44, 48);
    auto* section = h + 48;
    put32(section, bytes);
    put32(section + 4, props.size());
    U32 offset = 8 + 8 * props.size(), slot = 8;
    for (const auto& [id, value] : props) {
        put32(section + slot, id);
        put32(section + slot + 4, offset);
        std::memcpy(section + offset, value.data(), value.size());
        slot += 8;
        offset += value.size();
    }
    return stream;
}

Bytes serialize(U32 id, const PROPVARIANT& value)
{
    Bytes raw(8);
    put32(raw.data(), value.vt);
    switch (value.vt) {
    case VT_I4:
        put32(raw.data() + 4, value.lVal);
        break;
    case VT_UI4:
        put32(raw.data() + 4, value.ulVal);
        break;
    case VT_I2:
        put16(raw.data() + 4, value.iVal);
        break;
    case VT_FILETIME:
        raw.resize(12);
        put32(raw.data() + 4, value.filetime.dwLowDateTime);
        put32(raw.data() + 8, value.filetime.dwHighDateTime);
        break;
    case VT_LPWSTR: {
        require(value.pwszVal);
        U32 units = 0;
        while (units < 4096 && value.pwszVal[units])
            ++units;
        require(units < 4096);
        ++units;
        raw.resize((8 + 2 * units + 3) & ~3u);
        put32(raw.data() + 4, units);
        std::memcpy(raw.data() + 8, value.pwszVal, 2 * units);
        break;
    }
    default:
        throw Malformed{};
    }
    property_size(id, raw.data(), raw.size());
    return raw;
}

void deserialize(const Bytes& value, PROPVARIANT& out)
{
    const auto* p = value.data();
    out.vt = u16(p);
    switch (out.vt) {
    case VT_I2:
        out.iVal = static_cast<SHORT>(u16(p + 4));
        break;
    case VT_I4:
        out.lVal = static_cast<LONG>(u32(p + 4));
        break;
    case VT_UI4:
        out.ulVal = u32(p + 4);
        break;
    case VT_FILETIME:
        out.filetime = {u32(p + 4), u32(p + 8)};
        break;
    case VT_LPWSTR: {
        U32 bytes = 2 * u32(p + 4);
        out.pwszVal = static_cast<WCHAR*>(std::malloc(bytes));
        if (!out.pwszVal) throw std::bad_alloc{};
        std::memcpy(out.pwszVal, p + 8, bytes);
        break;
    }
    default:
        throw Malformed{};
    }
}

class PropertyStorage final : public Com<PropertyStorage, IPropertyStorage>, public Element
{
  public:
    using Element::Element;
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID id, void** out) noexcept override
    {
        if (!out) return E_POINTER;
        *out = nullptr;
        if (id != IID_IUnknown && id != IID_IPropertyStorage) return E_NOINTERFACE;
        *out = static_cast<IPropertyStorage*>(this);
        AddRef();
        return S_OK;
    }
    HRESULT STDMETHODCALLTYPE ReadMultiple(ULONG count, const PROPSPEC* keys,
                                           PROPVARIANT* out) noexcept override
    {
        if (!count || count > max_properties || !keys || !out) return E_INVALIDARG;
        for (ULONG i = 0; i < count; ++i)
            out[i] = {};
        const HRESULT hr = checked([&]() -> HRESULT {
            Guard lock(doc->mutex);
            const auto props = decode(data());
            bool found = false;
            for (ULONG i = 0; i < count; ++i) {
                if (keys[i].ulKind != PRSPEC_PROPID) return STG_E_INVALIDFUNCTION;
                const auto it = props.find(keys[i].propid);
                if (it == props.end()) continue;
                deserialize(it->second, out[i]);
                found = true;
            }
            return found ? S_OK : S_FALSE;
        });
        if (FAILED(hr))
            for (ULONG i = 0; i < count; ++i)
                PropVariantClear(out + i);
        return hr;
    }
    HRESULT STDMETHODCALLTYPE WriteMultiple(ULONG count, const PROPSPEC* keys, const PROPVARIANT* values,
                                            PROPID) noexcept override
    {
        if (!writable()) return STG_E_ACCESSDENIED;
        if (!count || count > max_properties || !keys || !values) return E_INVALIDARG;
        return checked([&]() -> HRESULT {
            Guard lock(doc->mutex);
            auto props = decode(data());
            for (ULONG i = 0; i < count; ++i) {
                if (keys[i].ulKind != PRSPEC_PROPID || keys[i].propid < PID_FIRST_USABLE)
                    return STG_E_INVALIDFUNCTION;
                const auto id = keys[i].propid;
                try {
                    props[id] = serialize(id, values[i]);
                } catch (const Malformed&) {
                    return E_INVALIDARG;
                }
            }
            auto updated = encode(props);
            if (!doc->fits(data(), updated.size())) return STG_E_MEDIUMFULL;
            data().swap(updated);
            doc->dirty = true;
            return S_OK;
        });
    }
    HRESULT STDMETHODCALLTYPE Commit(DWORD flags) noexcept override
    {
        return flags ? STG_E_INVALIDFLAG : S_OK;
    }
    HRESULT STDMETHODCALLTYPE Revert() noexcept override { return STG_E_INVALIDFUNCTION; }
    HRESULT STDMETHODCALLTYPE Enum(IEnumSTATPROPSTG**) noexcept override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE DeleteMultiple(ULONG, const PROPSPEC*) noexcept override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE ReadPropertyNames(ULONG, const PROPID*, LPOLESTR*) noexcept override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE WritePropertyNames(ULONG, const PROPID*, const LPOLESTR*) noexcept override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE DeletePropertyNames(ULONG, const PROPID*) noexcept override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE SetTimes(const FILETIME*, const FILETIME*,
                                       const FILETIME*) noexcept override
    {
        return E_NOTIMPL;
    }
    HRESULT STDMETHODCALLTYPE SetClass(REFCLSID) noexcept override { return E_NOTIMPL; }
    HRESULT STDMETHODCALLTYPE Stat(STATPROPSETSTG*) noexcept override { return E_NOTIMPL; }
};
} // namespace

bool metadata_stream(const Name& name, U32 size)
{
    if (same(name, summary)) {
        require(size <= max_property_bytes);
        return true;
    }
    // SaveVersionInfo also accepts older documents with separate fields.
    for (const auto& f : fields) {
        if (!same(name, f.name)) continue;
        require(size <= (f.type == VT_LPWSTR ? 2 * f.units : 8u));
        return true;
    }
    return false;
}

void validate_metadata(const Streams& streams)
{
    auto set = streams.find(summary);
    if (set != streams.end()) decode(set->second);
    for (const auto& f : fields) {
        const auto it = streams.find(f.name);
        if (it == streams.end()) continue;
        auto& data = it->second;
        if (f.type == VT_LPWSTR) {
            require(!(data.size() % 2));
            validate_text(&f, data.data(), data.size() / 2);
        } else
            require(data.size() == (f.type == VT_FILETIME ? 8u : 4u));
    }
}
Bytes empty_summary()
{
    PROPVARIANT codepage{};
    codepage.vt = VT_I2;
    codepage.iVal = 1200;
    return encode({{PID_CODEPAGE, serialize(PID_CODEPAGE, codepage)}});
}
IPropertyStorage* property_handle(const std::shared_ptr<Document>& doc, Streams::iterator item,
                                  DWORD mode)
{
    return new PropertyStorage(doc, item, mode);
}
} // namespace ra2::storage

extern "C" HRESULT WINAPI PropVariantClear(PROPVARIANT* value)
{
    if (!value) return E_INVALIDARG;
    switch (value->vt) {
    case VT_LPWSTR:
        std::free(value->pwszVal);
        break;
    case VT_EMPTY:
    case VT_I2:
    case VT_I4:
    case VT_UI4:
    case VT_FILETIME:
        break;
    default:
        return E_NOTIMPL;
    }
    *value = {};
    return S_OK;
}
