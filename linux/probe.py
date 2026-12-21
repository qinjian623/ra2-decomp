"""Run 'uv run linux/probe.py' for a native Clang compilation survey of unmodified src/*.cpp.

Exit 1 if any translation unit fails. Assembly, linking and Linux-specific
overrides in individual CMake targets are outside this survey.
"""
import argparse
from collections import Counter
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
from check import prepare_headers


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("-j", "--jobs", type=int, default=1)
    parser.add_argument("--output", type=Path, default=ROOT / "build/linux-probe.json")
    parser.add_argument("--m32", action="store_true", help="compile for Linux i386")
    parser.add_argument("--system-include", type=Path, help="additional native system headers")
    parser.add_argument("--compat", action="store_true", help="use Linux headers and VQA include directory")
    args = parser.parse_args()
    if not shutil.which("clang++") or args.jobs < 1:
        parser.error("clang++ and a positive job count are required")

    # Exclude Windows headers from toolchain/env.sh when running native Clang.
    env = dict(os.environ, LC_ALL="C")
    for key in ("CPATH", "CPLUS_INCLUDE_PATH", "C_INCLUDE_PATH"):
        env.pop(key, None)
    flags = ["clang++", "-std=c++17", "-fms-extensions", "-DNDEBUG",
             "-c", "-ferror-limit=1", "-fno-color-diagnostics"]
    if args.m32:
        flags.append("-m32")
    if args.system_include:
        flags.extend(["-isystem", str(args.system_include.resolve())])
    objdir = ROOT / "build" / ("probe-i386" if args.m32 else "probe-native")
    if args.compat:
        objdir = objdir / "compat"
    sources = sorted(p.relative_to(ROOT) for p in (ROOT / "src").rglob("*.cpp"))
    headers = prepare_headers(ROOT / "linux/compat" if args.compat else None)
    if args.compat:
        flags.append("-Wno-register")

    def probe(src):
        obj = objdir / src.with_suffix(".o")
        obj.parent.mkdir(parents=True, exist_ok=True)
        obj.unlink(missing_ok=True)
        includes = ["-I", headers]
        if args.compat:
            # vqalib has its own iff.h, distinct from the engine header.
            vqa = ["-I", headers / "vqalib"]
            includes = vqa + includes if src.parent.name == "vqalib" else includes + vqa
        result = subprocess.run([*flags, *includes, src, "-o", obj], cwd=ROOT, env=env,
                                capture_output=True, text=True, errors="replace")
        if not result.returncode:
            return None
        log = result.stderr.replace(str(headers) + "/", "")
        match = re.search(r"^(.*?)(?:fatal )?error: (.+)$", log, re.MULTILINE)
        if match:
            return {"at": match[1].rstrip(": "), "error": match[2]}
        return {"error": log.strip() or f"clang++ exited {result.returncode}"}

    try:
        with ThreadPoolExecutor(args.jobs) as pool:
            results = dict(zip(map(str, sources), pool.map(probe, sources)))
    finally:
        shutil.rmtree(headers)
    counts = Counter(row["error"] for row in results.values() if row)
    report = {"compiler": subprocess.check_output(["clang++", "--version"], text=True),
              "compat": args.compat, "flags": flags, "first_errors": counts, "files": results}
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text(json.dumps(report, indent=2) + "\n")
    print(f"{len(sources) - counts.total()}/{len(sources)} passed; report: {args.output}")
    for error, count in counts.most_common(10):
        print(f"{count:4d}  {error}")
    return int(bool(counts))


if __name__ == "__main__":
    sys.exit(main())
