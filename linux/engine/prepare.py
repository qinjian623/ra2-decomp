"""Stage the VC6 sources for Clang. Never patch the matching tree."""
from pathlib import Path
import argparse
import re
import subprocess
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
INCLUDE = re.compile(rb'(?m)^(\s*#\s*include\s*[<"])([^">]+)([">])')


def collect(tibsun):
    inputs = {}
    for base in (tibsun, ROOT / "include"):
        for item in base.rglob("*"):
            if item.suffix.lower() in (".h", ".hh", ".hpp", ".inl") and item.is_file():
                inputs[Path("include") / item.relative_to(base)] = item
    inputs[Path("include/wolapi/wolapi_i.c")] = tibsun / "wolapi/wolapi_i.c"
    inputs[Path("include/tibsun_block.inc")] = tibsun / "blowfish.cpp"
    # Dialogs include resources/resource_ids.h relative to their source files.
    for item in (ROOT / "src").rglob("*"):
        if item.suffix in (".cpp", ".h") and item.is_file():
            inputs[item.relative_to(ROOT)] = item
    return inputs


def prepare(output, tibsun, apple_arm64=False):
    for name in ("always.h", "blowfish.cpp", "wolapi/wolapi_i.c"):
        if not (tibsun / name).is_file():
            raise SystemExit(f"Missing {tibsun / name}. See linux/toolchain/README.md")
    if output.resolve() in (ROOT, tibsun.resolve()) or output.resolve().is_relative_to(ROOT / 'src'):
        raise SystemExit("Use a dedicated binary directory for the staged sources")
    output.mkdir(parents=True, exist_ok=True)
    marker = output / ".ra2-stage"
    if not marker.is_file() and any(output.iterdir()):
        raise SystemExit(f"Refusing to overwrite an existing directory: {output}")
    inputs = collect(tibsun)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        stage = Path(tmp)
        for rel, path in inputs.items():
            dest = stage / rel
            dest.parent.mkdir(parents=True, exist_ok=True)
            dest.write_bytes(path.read_bytes())
        # Short options work with both GNU patch and the macOS BSD patch.
        subprocess.run(["patch", "-s", "-p1", "-t", "-F", "0", "-N",
                        "-i", str(HERE / "clang.patch")], cwd=stage, check=True)
        if apple_arm64:
            from prepare_arm64 import port
            port(stage)
            subprocess.run(["patch", "-s", "-p1", "-t", "-F", "0", "-N",
                            "-i", str(HERE / "arm64.patch")], cwd=stage, check=True)
            import runpy
            for transform in sorted((HERE / "arm64").glob("*_gpu.py")):
                runpy.run_path(str(transform))["apply"](stage)
        marker.touch()
        for rel in inputs:
            path = output / rel
            data = INCLUDE.sub(lambda m: m[0].replace(b'\\', b'/'), (stage / rel).read_bytes())
            if not path.exists() or path.read_bytes() != data:
                path.parent.mkdir(parents=True, exist_ok=True)
                path.write_bytes(data)
        for folder in ("src", "include"):
            for path in (output / folder).rglob("*"):
                if path.is_file() and path.relative_to(output) not in inputs:
                    path.unlink()


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("output", type=Path)
    parser.add_argument("--tibsun", type=Path, default=ROOT / "reference/tibsun/code")
    parser.add_argument("--apple-arm64", action="store_true")
    args = parser.parse_args()
    prepare(args.output, args.tibsun, args.apple_arm64)
