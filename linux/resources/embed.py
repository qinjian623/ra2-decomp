#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Validate llvm-rc's .res, then embed the data and decoded dialog templates."""
from argparse import ArgumentParser
import json
from pathlib import Path
import struct

RT_DIALOG = 5
RT_VERSION = 16
DS_SETFONT = 0x40
CONTROL_CLASSES = {
    0x80: "Button", 0x81: "Edit", 0x82: "Static",
    0x83: "ListBox", 0x84: "ScrollBar", 0x85: "ComboBox",
}


class Reader:
    def __init__(self, data):
        self.data = data
        self.pos = 0

    def take(self, length):
        start = self.pos
        self.pos += length
        if self.pos > len(self.data):
            raise ValueError(f"truncated data at byte {start}, need {length} bytes")
        return self.data[start:self.pos]

    def align(self):
        self.take(-self.pos % 4)

    def read(self, fmt):
        fmt = "<" + fmt
        return struct.unpack(fmt, self.take(struct.calcsize(fmt)))

    def field(self):
        """Read a zero-terminated UTF-16 string or an ordinal."""
        start = self.pos
        value, = self.read("H")
        if value == 0xffff:
            return self.read("H")[0]
        while value:
            value, = self.read("H")
        return self.data[start:self.pos - 2].decode("utf-16le")


def class_name(value):
    if isinstance(value, str):
        return value
    return CONTROL_CLASSES.get(value, f"#{value}")


def parse_dialog(data, resource_id):
    r = Reader(data)
    extended = data.startswith(b"\x01\x00\xff\xff")
    if extended:
        _, _, _, exstyle, style, count, *rect = r.read("HHIIIHhhhh")
    else:
        style, exstyle, count, *rect = r.read("IIHhhhh")
    r.field()  # menu, retained in the original bytes
    window_class = class_name(r.field()) or "#32770"
    title = r.field()
    if not isinstance(title, str):
        raise ValueError("invalid dialog title")
    font_size, font = 0, ""
    if style & DS_SETFONT:
        font_size, = r.read("H")
        if extended:
            r.read("HBB")  # weight, italic, charset
        font = r.field()
        if not isinstance(font, str):
            raise ValueError("invalid dialog font")
    controls = []
    for _ in range(count):
        r.align()
        if extended:
            _, ex, flags, *coords, cid = r.read("IIIhhhhI")
        else:
            flags, ex, *coords, cid = r.read("IIhhhhH")
            if cid == 0xffff:
                cid = 0xffffffff
        kind = class_name(r.field())
        label = r.field()
        extra, = r.read("H")
        if extra:
            raise ValueError("unexpected control creation data")
        text, icon = (label, 0) if isinstance(label, str) else ("", label)
        controls.append((flags, ex, cid, *coords, text, kind, icon))
    if r.pos != len(data):
        raise ValueError(f"unexpected {len(data) - r.pos} bytes after dialog")
    return (style, exstyle, resource_id, *rect, title, window_class, count), controls, (font, font_size, extended)


def records(data):
    r = Reader(data)
    seen = set()
    while r.pos < len(data):
        start = r.pos
        size, header = r.read("II")
        kind, name = r.field(), r.field()
        r.align()
        _, _, lang, _, _ = r.read("IHHII")
        if r.pos != start + header:
            raise ValueError(f"invalid .res header at {start}")
        offset = r.pos
        content = r.take(size)
        r.align()
        if (kind, name, size) == (0, 0, 0):
            continue  # .res signature
        if not isinstance(kind, int) or not isinstance(name, int) or lang != 0x409:
            raise ValueError(f"unexpected resource key {(kind, name, lang)}")
        if (kind, name) in seen:
            raise ValueError(f"duplicate resource {(kind, name)}")
        seen.add((kind, name))
        yield kind, name, offset, content


def values(fields):
    def literal(v):
        if type(v) is int:
            return f"{v}u" if v > 0x7fffffff else str(v)
        return json.dumps(v, ensure_ascii=False)
    return ", ".join(map(literal, fields))


def version_info(data):
    """Keep the original version block and append its ANSI string values.

    Version_Name uses VerQueryValueA. Its pointers stay valid until the
    caller releases the version block, even across subsequent queries.
    """
    raw = bytearray(data)
    fields = []
    src = Reader(data)

    def visit(parent, limit):
        start = src.pos
        length, size, text = src.read("HHH")
        stop = start + length
        if length < 8 or stop > limit or text not in (0, 1):
            raise ValueError("invalid VERSIONINFO header")
        key = src.field()
        if not isinstance(key, str) or (not start and key != "VS_VERSION_INFO"):
            raise ValueError("invalid VERSIONINFO name")
        path = parent + "\\" + key if start else ""
        src.align()
        offset = src.pos
        value = src.take(size * (2 if text else 1))
        if src.pos > stop:
            raise ValueError("truncated VERSIONINFO value")
        if size:
            if text:
                value = value.decode("utf-16le").rstrip("\0").encode("cp1252") + b"\0"
                offset = len(raw)
                raw.extend(value)
            fields.append((path or "\\", offset, len(value)))
        while src.pos < stop:
            src.align()
            if src.pos >= stop:
                break
            visit(path, stop)
        src.pos = stop

    visit("", len(data))
    return raw, fields


def generate(data):
    index, dialogs, items = [], [], []
    version, version_fields = None, None
    for kind, name, offset, content in records(data):
        dialog_index = -1
        if kind == RT_VERSION and name == 1:
            version, version_fields = version_info(content)
        elif kind == RT_DIALOG:
            try:
                fields, controls, font = parse_dialog(content, name)
            except ValueError as exc:
                raise ValueError(f"dialog {name}: {exc}") from exc
            pointer = f"controls + {len(items)}" if controls else "nullptr"
            dialog_index = len(dialogs)
            dialogs.append(f"    {{{values(fields)}, {pointer}, {values(font)}}},")
            items.extend(f"    {{{values(row)}}}," for row in controls)
        index.append(f"    {{{kind}, {name}, {offset}, {len(content)}, {dialog_index}}},")
    if not dialogs or not items:
        raise ValueError("the game resource file contains no usable dialogs")
    lines = ["// Generated by linux/resources/embed.py. Do not edit.",
             "alignas(4) constexpr unsigned char blob[] = {"]
    for start in range(0, len(data), 32):
        lines.append("    " + ",".join(map(str, data[start:start + 32])) + ",")
    for decl, entries in (("Control controls", items), ("Dialog dialogs", dialogs), ("Entry resources", index)):
        lines.append("};\nconstexpr " + decl + "[] = {")
        lines.extend(entries)
    if not version or not version_fields:
        raise ValueError("missing game version resource")
    lines.append("};\nalignas(4) constexpr unsigned char version_data[] = {")
    for start in range(0, len(version), 32):
        lines.append("    " + ",".join(map(str, version[start:start + 32])) + ",")
    lines.append("};\nconstexpr VersionField version_fields[] = {")
    lines.extend(f"    {{{values(field)}}}," for field in version_fields)
    lines.append("};\n")
    print(f"Embedded {len(index)} resources, {len(dialogs)} dialogs, {len(items)} controls")
    return "\n".join(lines)


if __name__ == "__main__":
    parser = ArgumentParser(description=__doc__)
    parser.add_argument("res", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    args.output.write_text(generate(args.res.read_bytes()), encoding="utf-8")
