#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Emit the original table bits and the game's current tile layout for C++."""
import re
import struct
import sys
from pathlib import Path


def read_tables(path):
    tables = {}
    current = None
    for line in path.read_text(encoding="latin1").splitlines():
        match = re.fullmatch(r"\s*(?:(\w+)\s+)?dd\s+(.+)", line.partition(";")[0])
        if match:
            name, data = match.groups()
            if name:
                current = tables[name] = []
            for token in data.split(","):
                token = token.strip()
                current.append(int(token[:-1], 16) if token.endswith("h") else int(token))
    expected = {"sin_tab": 10244, "asin_tab": 4100, "tan_tab": 4100,
                "atan_tab": 4098, "sqrt_tab": 16386}
    if {k: len(v) for k, v in tables.items()} != expected:
        raise ValueError(f"Unexpected FastMath table layout in {path}")
    return tables


def literal(value):
    # A hex float literal round-trips the stored binary32 exactly, including
    # signed zero. Unlike runtime sin() this also preserves the original errors.
    number, = struct.unpack("<f", struct.pack("<I", value))
    return number.hex() + "f"


def generate(src, out):
    tables = read_tables(src / "asmdata/fastmathtab.asm")
    with (out / "fastmath_tables.cpp").open("w") as f:
        f.write('// SPDX-License-Identifier: GPL-3.0-or-later\n'
                '// Copyright 2026 OpenTS contributors\n'
                '// Generated from src/asmdata/fastmathtab.asm\nextern "C" {\n')
        for name, values in tables.items():
            kind, encode = ("int", str) if name == "sqrt_tab" else ("float", literal)
            f.write(f"{kind} {name}[] = {{\n")
            for i in range(0, len(values), 8):
                f.write("    " + ", ".join(map(encode, values[i:i+8])) + ",\n")
            f.write("};\n")
        f.write("}\n")

    # As in build_i386.py, do not maintain a second definition by hand.
    source = (src / "isotype.cpp").read_text(encoding="latin1")
    start = source.index("struct IsoBlitState {")
    end = source.index("};", start) + 2
    notice = source.split("\n\n", 1)[0]
    (out / "iso_state.h").write_text(notice + "\n#pragma once\n" + source[start:end] + "\n")


if __name__ == "__main__":
    generate(Path(sys.argv[1]), Path(sys.argv[2]))
