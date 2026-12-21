#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the original Bootstrap on small, generated interface and rule files."""
from pathlib import Path
from struct import pack
import subprocess
import sys
import tempfile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "font"))
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "map" / "voxel"))
from model_test import hva, vxl  # noqa: E402
from startup_test import archive, csf  # noqa: E402
from preview_test import sprite  # noqa: E402
from font_test import font, glyphs  # noqa: E402


def fixtures(root):
    sample = archive({"test.txt": b"sample"})
    shapes = ("SDBTNANM SDMPBTN SDWRNTMP MNSCRNS MNSCRNL SDTP SDBTNBKGD SDBTM LWSCRNS "
              "LWSCRNL PUDLGBGN PUDLGBGA PUDLGBGS PUDLGBGY MNBTTN")
    art = {name + ".SHP": sprite() for name in shapes.split()}
    colors = bytes(range(64)) * 12
    palettes = ("UNITSNO TEMPERAT WAYPOINT PALETTE ANIM CAMEO MOUSEPAL SHELL SHELL2 DIALOGN "
                "DIALOGY DIALOG MAINBTTN SDBTNANM")
    art.update({name + ".PAL": colors for name in palettes.split()})
    art["GAME.FNT"] = font(sorted(glyphs))
    art["VOXELS.VPL"] = pack("<4i", 16, 31, 32, 0) + colors + bytes(range(256)) * 32
    art["RA2MD.CSF"] = csf()
    rules = {name + ".INI": f"[General]\r\nSample={42+i}\r\n".encode()
             for i, name in enumerate(("RULESMD", "ARTMD", "AIMD"))}
    rules["BATTLEMD.INI"] = (b"[Battles]\r\n0=TestMission\r\n[TestMission]\r\n"
                             b"Scenario=mission.map\r\nCD=0\r\nDescription=HELLO\r\n")
    rules["MPMODESMD.INI"] = (b"[Battle]\r\n1=HELLO,HELLO,example.ini,standard,true\r\n"
                              b"[FreeForAll]\r\n0=HELLO,HELLO,second.ini,ffa,false\r\n")
    # With no mounted disc the original loader requests the 00 archive slot.
    for name in ("conqmd", "genermd", "generic", "isogenmd", "isogen", "conquer",
                 "cameomd", "cameo", "mapsmd00", "multimd", "movmd00", "thememd"):
        (root / (name + ".mix")).write_bytes(sample)
    (root / "dpod.vxl").write_bytes(vxl(1))
    (root / "dpod.hva").write_bytes(hva(1))
    art["GLSLMD.SHP"] = sprite()
    art["GLSMD.PAL"] = colors
    (root / "RA2md.mix").write_bytes(archive({"CACHEMD.MIX": archive(art), "NTRLMD.MIX": sample,
                                             "LOCALMD.MIX": archive(rules)}))
    (root / "RA2.mix").write_bytes(archive({"CACHE.MIX": sample, "LOCAL.MIX": sample, "NEUTRAL.MIX": sample}))


def check(exe, root):
    def run(status, message):
        p = subprocess.run([exe], cwd=root, capture_output=True, timeout=10, text=True)
        if p.returncode != status or message not in p.stdout + p.stderr or "Sanitizer" in p.stderr:
            raise AssertionError(f"expected {status} {message}, got {p.returncode}\n{p.stdout}{p.stderr}")

    run(2, "RA2MD.MIX")
    fixtures(root)
    run(0, "bulk data OK")
    (root / "dpod.hva").write_bytes(hva(2))
    run(9, "DPOD.HVA")
    (root / "dpod.hva").write_bytes(hva(1))
    for name, data, message in [
        ("RA2.mix", b"no archive", "RA2.MIX"),
        ("GAME.FNT", b"no font", "GAME.FNT"),
        ("SDTP.SHP", b"", "incomplete interface shapes"),
        ("TEMPERAT.PAL", b"too short", "TEMPERAT.PAL"),
        ("voxels.vpl", pack("<4i", 0, 1, 33, 0), "VOXELS.VPL"),
    ]:
        file = root / name
        original = file.read_bytes() if file.exists() else None
        file.write_bytes(data)
        run(2, message)
        if original is None:
            file.unlink()
        else:
            file.write_bytes(original)
    run(0, "AI and campaign OK")


if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as directory:
        check(Path(sys.argv[1]).resolve(), Path(directory))
