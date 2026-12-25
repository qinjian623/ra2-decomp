# SPDX-License-Identifier: GPL-3.0-or-later
"""Apple Silicon changes applied only to temporary, Clang-patched sources."""
from pathlib import Path
import re


# DWL_USER was also spelled as its 32-bit byte offset (8) in this source.
# On Win64 offset 8 is DWLP_DLGPROC. Map both declarations and uses by name.
WINDOW_LONG = re.compile(
    r'\b([GS]etWindowLong)(A?)\(([^,\n]+),\s*'
    r'(DWL_USER|DWL_DLGPROC|8|GWL_USERDATA|GWL_WNDPROC|GWL_HWNDPARENT|GWL_HINSTANCE)'
    r'(?=[,)])(,\s*\((?:LONG|long)\))?')
DIALOG = re.compile(
    r'\b(?:int|BOOL)(?= CALLBACK \w+\(HWND[^,\n]*, UINT[^,\n]*, WPARAM[^,\n]*, LPARAM)')
SORT = re.compile(r'(qsort\((\w+), [^,\n]+, )4(, (?:Sort_Scores|Score_Compare)\))')


def window_long(match):
    fn, suffix, handle, slot, rest = match.groups()
    slot = 'DWLP_USER' if slot == '8' else slot.replace('WL_', 'WLP_')
    return fn + 'Ptr' + suffix + '(' + handle + ', ' + slot + (', (LONG_PTR)' if rest else '')


def transform(name, text):
    # Only dialog procedures return INT_PTR. EnumChildWindows callbacks still
    # return BOOL, and plain window styles/IDs still use the LONG API.
    text = WINDOW_LONG.sub(window_long, text)
    text = DIALOG.sub('INT_PTR', text)
    text = SORT.sub(r'\1sizeof(\2[0])\3', text)

    # SurfaceOffset and BufferSize are byte *counts*. Only the addresses
    # masked, incremented and compared by the circular buffers need widening.
    if name in ('abuffer.h', 'zbuffer.h', 'abuffer.cpp', 'zbuffer.cpp'):
        text = re.sub(r'\bunsigned int (?=(?:[AZ]Buffer::)?(?:Get_Buffer_Offset|Get_Buffer_End|'
                      r'Wrap_Overflow|Wrap_Underflow|BufferStart|BufferEnd|dst|position|new_offset|buffptr)\b)',
                      'std::uintptr_t ', text)
        text = text.replace('(unsigned int)', '(std::uintptr_t)')
    if name == 'blit.cpp':
        text = re.sub(r'\bint ([za]buffer_offset)\b', r'std::uintptr_t \1', text)
    if name == 'wave.cpp':
        text = re.sub(r'\bunsigned int (zoff|zoffset|depth_address)\b', r'std::uintptr_t \1', text)
    text = re.sub(r'(Wrap_(?:Overflow|Underflow)\()\(unsigned(?: int)?\)', r'\1(std::uintptr_t)', text)
    if name == 'isotype.cpp':
        text = re.sub(r'\(unsigned int\)(IsoDrawData\.(?:Alpha|Depth)Ptr)', r'(std::uintptr_t)\1', text)
    if name == 'vector.h':
        text = text.replace('((unsigned int)ptr - (unsigned int)&(*this)[0])',
                            '(reinterpret_cast<std::uintptr_t>(ptr) - reinterpret_cast<std::uintptr_t>(&(*this)[0]))')
    return text


def port(stage: Path):
    for folder in ('src', 'include'):
        for file in (stage / folder).rglob('*'):
            if file.suffix not in ('.cpp', '.h') or not file.is_file():
                continue
            before = file.read_bytes().decode('utf-8', 'surrogateescape')
            after = transform(file.name, before)
            if before != after:
                file.write_bytes(after.encode('utf-8', 'surrogateescape'))
