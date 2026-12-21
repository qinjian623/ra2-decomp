#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run peer matches on a map with high ground and four starts."""
from pathlib import Path
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from base_map_test import four_corners as field  # noqa: E402
from lan_group_test import match  # noqa: E402


if __name__ == "__main__":
    with TemporaryDirectory(prefix="IPX maps ") as tmp:
        root = Path(tmp)
        path = root / "四角高原 1.yrm"
        path.write_bytes(field())
        for players, positions in ((3, (4, 1, 2)), (4, (2, 3, 1, 4))):
            match(Path(sys.argv[1]).resolve(), root, players, path, positions)
            assert path.read_bytes() == field()
