# SPDX-License-Identifier: GPL-3.0-or-later
"""Use the existing silent VQA fixtures without a window or game install."""
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "movie"))
from vqa_test import clip


if __name__ == "__main__":
    binary = Path(sys.argv[1]).resolve()
    with tempfile.TemporaryDirectory() as tmp:
        for name, options in (("base", {}), ("indexed", {"palette": True}),
                              ("packed", {"packed": True}), ("runs", {"runs": True})):
            (Path(tmp) / (name + ".vqa")).write_bytes(clip(**options))
        subprocess.run([binary], cwd=tmp, check=True)
