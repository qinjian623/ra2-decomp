#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Build the project's MASM sources for Linux i386 using UASM and GNU binutils.

uv run --frozen linux/asm/build_i386.py --test
uv run --frozen linux/asm/build_i386.py --from-coff build/exelink/obj --test

Only use --from-coff with objects that tools/exelink/build.py has already split
and retired. No game EXE or VC6 tools are needed for the default UASM build.
"""
import argparse
import json
import os
from pathlib import Path
import re
import shutil
import struct
import subprocess
import sys
import tempfile

HERE = Path(__file__).resolve().parent
ROOT = HERE.parents[1]
sys.path.insert(0, str(ROOT / "tools/exelink"))
import build as exelink  # noqa: E402  (also adds tools/ to sys.path)
from coff import CoffObject, REL_DIR32, REL_REL32, STORAGE_EXTERNAL  # noqa: E402

# These are deliberately NOT Itanium C++ names. The methods expect ECX=this
# and callee cleanup. cell.asm also calls VC6 methods and reads class offsets.
SPECIAL = {
    "?BlitForward@?$BlitTransLucent50@G@@UBEXPAXPBXHH00HH@Z": "ra2_msvc_blit50",
    "?Draw_Shroud_Or_Fog_Shape@CellClass@@QAEXABVPoint2D@@ABV?$TRect@H@@H@Z": "ra2_msvc_shroud",
    "?LoadFile@FileSystem@@SIPBXPBD_N@Z": "ra2_msvc_LoadFile",
    "?GetFrameBounds@SHPStruct@@QBE?AV?$TRect@H@@H@Z": "ra2_msvc_GetFrameBounds",
    "?GetPixels@SHPStruct@@QBEPAEH@Z": "ra2_msvc_GetPixels",
    "?Get_Buffer_Offset@ABuffer@@QAEIVPoint2D@@@Z": "ra2_msvc_GetBufferOffset",
    "?Scen@@3PAVScenarioClass@@A": "ra2_msvc_Scen",
    "?AlphaBuffer@@3PAVABuffer@@A": "ra2_msvc_AlphaBuffer",
    "?TacticalRect@@3V?$TRect@H@@A": "ra2_msvc_TacticalRect",
    "?DAT_007E4EB8@@3HB": "ra2_msvc_SkipPixel",
    "??_C@_07BIFH@FOG?4SHP?$AA@": "ra2_msvc_FogFilename",
    "_Iso_Blit_Asm2": "ra2_legacy_iso2",
    "_Iso_Blit_Asm1": "ra2_legacy_iso1",
    "_Asm_Ripple_Deform_Points": "ra2_legacy_ripple",
}
EXCLUDE = Path("src/ra2asm/cell.asm")


def run(*cmd, cwd=None):
    proc = subprocess.run(cmd, cwd=cwd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    if proc.returncode:
        raise RuntimeError(f"{cmd[0]} failed ({proc.returncode})\n{proc.stdout}")
    return proc.stdout


def name_for(name):
    if name in SPECIAL:
        return SPECIAL[name]
    if not name.startswith("_"):
        raise ValueError(f"unrecognized COFF symbol {name!r}")
    return name[1:]


def assemble(uasm, sources, objdir, includes):
    if not all((includes / name).is_file() for name in ("difftb.inc", "indextb.inc", "nybbtb.inc")):
        raise ValueError("SOS tables missing under reference/tibsun/code")
    for src in sources:
        obj = objdir / src.with_suffix(".obj")
        obj.parent.mkdir(parents=True, exist_ok=True)
        path = ROOT / src
        if src.name == "winasm.asm":
            # MASM infers WORD from a macro inside brackets. UASM needs the
            # size outside the brackets, and an explicit end to the MMX block.
            source = path.read_text(encoding="latin1")
            source = re.sub(r"(movsx\s+(?:ebp|edx),\s*)\[esi \+ TRANSFORM_COMPONENT",
                            r"\1word ptr [esi + TRANSFORM_COMPONENT", source)
            source = source.replace("_TEXT$mycode segment", "_TEXT$mmx ends\n_TEXT$mycode segment")
            path = obj.with_suffix(".asm")
            path.write_text(source, encoding="latin1")
        run(uasm, "-coff", "-Cx", "-Zg", "-X", "-zlf", "-nologo", f"-I{includes}",
            f"-Fo{obj}", path, cwd=obj.parent)
        # UASM 2.57 leaves trailing bytes after NUL in some long section
        # names, e.g. "/4\0ta". Normalize before the repository COFF reader.
        data = bytearray(obj.read_bytes())
        for n in range(struct.unpack_from("<H", data, 2)[0]):
            p = 20 + 40 * n
            data[p:p + 8] = data[p:p + 8].split(b"\0")[0].ljust(8, b"\0")
        obj.write_bytes(data)

    # Follow the very same object cuts, routine and data retirement rules as
    # tools/exelink/build.py. In particular only the YR voxel and CPU exports
    # must survive in the final archive.
    starts = exelink.check.asm_object_starts()
    replacements = exelink.reconstructed_exports(objdir)
    routines = set().union(*replacements.values())
    for src in sources:
        obj = objdir / src.with_suffix(".obj")
        data = obj.read_bytes()
        for symbol in starts.get(src.as_posix(), ()):
            data = exelink.comdatize.split(data, symbol)
        if not exelink.check.is_reconstructed(ROOT / src):
            data = exelink.comdatize.retire(data, routines)
            owner = src.relative_to("src").as_posix()
            if owner in replacements:
                data = exelink.retire_data(data, replacements[owner])
        obj.write_bytes(exelink.comdatize.ungroup_retired(exelink.comdatize.comdatize(data)[0]))


def public(coff):
    return [s for s in coff.symbols if s.storage == STORAGE_EXTERNAL]


def compare(native, reference):
    """Require matching public positions, data and relocation targets, not opcode identity."""
    def live(obj):
        return [s for s in obj.sections if s.data and not s.name.startswith(".debug")]

    def signature(obj):
        sections = live(obj)
        ranks = {s.number: i for i, s in enumerate(sections)}

        def position(sym):
            return (ranks.get(sym.section), sym.value,
                    sym.name if sym.storage == STORAGE_EXTERNAL else None)

        def relocs(s):
            return sorted((r.offset, r.type, position(obj.by_index[r.symbol]),
                           s.data[r.offset:r.offset + 4]) for r in s.relocs)

        return (sorted((s.name, position(s)) for s in public(obj)),
                [(s.name, len(s.data), relocs(s)) for s in sections])

    if signature(native) != signature(reference):
        raise ValueError("VC6 symbols, section sizes or relocation targets differ")
    different = 0
    for a, b in zip(live(native), live(reference)):
        if not a.is_code and a.data != b.data:
            raise ValueError(f"VC6 data differs in {a.name}")
        different += sum(x != y for x, y in zip(a.data, b.data))
    return different


def convert(obj, dest):
    """Write ELF32 and fix COFF DISP32 addends, which objcopy does not adjust."""
    coff = CoffObject(obj.read_bytes())
    names = {s.name: name_for(s.name) for s in public(coff)}
    dest.parent.mkdir(exist_ok=True, parents=True)
    flags = ["-I", "pe-i386", "-O", "elf32-i386", "--strip-unneeded",
             "--remove-section=.debug*", "--add-section=.note.GNU-stack=/dev/null",
             "--set-section-flags=.note.GNU-stack=readonly,noload"]
    for old, new in names.items():
        flags.extend(["--redefine-sym", f"{old}={new}"])
    for name in sorted({s.name for s in coff.sections if "$" in s.name and s.is_code}):
        flags.extend(["--rename-section", name + "=" + name.replace("$", ".")])
    run("objcopy", *flags, obj, dest)

    body = bytearray(dest.read_bytes())
    if body[:6] != b"\x7fELF\x01\x01" or struct.unpack_from("<HH", body, 16) != (1, 3):
        raise ValueError("expected a little-endian i386 relocatable object")
    table, = struct.unpack_from("<I", body, 32)
    size, count = struct.unpack_from("<HH", body, 46)
    headers = [struct.unpack_from("<10I", body, table + i * size) for i in range(count)]
    sections = [h for h in headers if h[2] & 2 and h[5]]  # SHF_ALLOC, nonempty
    live = [s for s in coff.sections if s.data and not s.name.startswith(".debug")]
    if len(sections) != len(live):
        raise ValueError("ELF section count changed")
    for sec, h in zip(live, sections):
        data = body[h[4]:h[4] + h[5]]
        if data != sec.data or bool(h[2] & 4) != sec.is_code:
            raise ValueError(f"objcopy changed section {sec.name} or its executable flag")
        for r in sec.relocs:
            if r.type == REL_REL32:
                # COFF: target - (place + 4). ELF R_386_PC32: target - place.
                offset = h[4] + r.offset
                addend, = struct.unpack_from("<I", body, offset)
                struct.pack_into("<I", body, offset, (addend - 4) & 0xffffffff)
            elif r.type != REL_DIR32:
                raise ValueError(f"unsupported i386 relocation {r.type}")
    dest.write_bytes(body)
    return {"exports": sorted(names[s.name] for s in public(coff) if s.section > 0),
            "imports": sorted(names[s.name] for s in public(coff) if s.section == 0),
            "relocations": sum(len(s.relocs) for s in live)}


def cpp(out, source, obj):
    run("clang++", "-m32", "-O2", "-std=c++17", "-fno-pie", "-fno-stack-protector",
        "-fno-exceptions", "-fno-rtti", "-ffreestanding", "-nostdinc++",
        "-I", out, "-c", HERE / source, "-o", obj)


def build(args):
    out = args.out.resolve()
    out.mkdir(parents=True, exist_ok=True)
    sources = [p.relative_to(ROOT) for p in exelink.sources() if p.suffix == ".asm"]
    if args.from_coff:
        objdir = args.from_coff.resolve()
        index = json.loads((objdir / "objects.json").read_text())
        if not index.get("success") or index["reconstructed_exports"] != exelink.reconstructed_exports(objdir):
            raise ValueError("expected a complete exelink object directory")
    else:
        uasm = shutil.which(args.uasm)
        if not uasm:
            raise ValueError("UASM missing (pass --uasm /path/to/uasm or --from-coff build/exelink/obj)")
        objdir = out / "coff"
        assemble(Path(uasm).resolve(), sources, objdir, args.tibsun.resolve())

    report = {}
    members = []
    for src in sources:
        obj = objdir / src.with_suffix(".obj")
        dest = out / "elf" / ("_".join(src.relative_to("src").parts).removesuffix(".asm") + ".o")
        record = convert(obj, dest)
        record["object"] = str(dest.relative_to(out))
        record["archived"] = src != EXCLUDE
        if args.compare:
            reference = args.compare / src.with_suffix(".obj")
            record["vc6_code_byte_changes"] = compare(CoffObject(obj.read_bytes()),
                                                      CoffObject(reference.read_bytes()))
        report[str(src)] = record
        if record["archived"]:
            members.append(dest)

    # Use the actual game declaration, not a second guess at its layout.
    isotype = (ROOT / "src/isotype.cpp").read_text(encoding="latin1")
    start = isotype.index("struct IsoBlitState {")
    end = isotype.index("\n};", start) + 3
    (out / "iso_state.h").write_text(isotype[start:end] + "\n")
    bridge = out / "elf" / "iso_bridge.o"
    cpp(out, "iso_bridge.cpp", bridge)
    members.append(bridge)
    # A partial link also catches duplicate external definitions and ABI names.
    partial = out / "combined.o"
    run("ld", "-m", "elf_i386", "-r", "-o", partial, *members)
    imports = sorted(line.split()[-1] for line in run("nm", "-u", partial).splitlines())
    archive = out / "libra2asm.a"
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        fresh = Path(tmp) / archive.name
        run("ar", "rcsD", fresh, *members)
        fresh.replace(archive)
    (out / "report.json").write_text(json.dumps({"sources": report, "imports": imports}, indent=2) + "\n")
    print(f"{len(sources)} MASM sources converted, {len(members)-1} in {archive} + i386 bridge")
    print("Required from the game:", ", ".join(imports))
    if args.test:
        test = out / "test.o"
        cpp(out, "test.cpp", test)
        program = out / "asm-test"
        run("ld", "-m", "elf_i386", "-z", "noexecstack", "-o", program, test, archive)
        result = subprocess.run([program], timeout=15)
        if result.returncode < 0:
            raise ValueError(f"i386 tests stopped by signal {-result.returncode}")
        if result.returncode > 0:
            raise ValueError(f"i386 assertion failed at test.cpp:{result.returncode + 64}")
        print("i386 tests passed")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--out", type=Path, default=ROOT / "build/asm-port")
    parser.add_argument("--tibsun", type=Path, default=ROOT / "reference/tibsun/code")
    parser.add_argument("--from-coff", type=Path, help="use processed exelink objects instead of UASM")
    parser.add_argument("--uasm", default="uasm", help="path to the Linux UASM executable")
    parser.add_argument("--compare", type=Path, help="compare positions, data and relocations with VC6")
    parser.add_argument("--test", action="store_true")
    for key in ("CPATH", "CPLUS_INCLUDE_PATH", "C_INCLUDE_PATH", "INCLUDE"):
        os.environ.pop(key, None)
    build(parser.parse_args())
