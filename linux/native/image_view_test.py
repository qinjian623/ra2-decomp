#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Read user-selected files, nested game artwork and F11 screen captures."""
from itertools import groupby, product
import os
from pathlib import Path
from struct import pack, pack_into
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from outpost_art import shp, write  # noqa: E402
from startup_test import archive  # noqa: E402
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "map" / "tiles"))
from tiles_test import record, tmp  # noqa: E402


def pcx_fixture(indexed=False, rle=True, padded=True):
    """Return a 3x2 PCX and its RGB565 pixels in display order."""
    data = bytearray(128)
    pack_into("<4B6H", data, 0, 10, 5, int(rle), 8, 7, 11, 9, 12, 72, 72)
    planes = 1 if indexed else 3
    pack_into("<BHH", data, 65, planes, 4 if padded else 3, 1)
    colors = {0: (255, 0, 0), 1: (0, 255, 0), 255: (0, 0, 255),
              2: (255, 255, 255), 3: (18, 52, 86)}
    for indices in ((0, 1, 255), (2, 2, 3)):
        for channel in range(planes):
            row = bytes(indices) if indexed else bytes(colors[i][channel] for i in indices)
            if padded:
                row += b"\xc0"
            if not rle:
                data.extend(row)
                continue
            for value, group in groupby(row):
                count = len(list(group))
                if count > 1 or value >= 0xc0:
                    data.append(0xc0 | count)
                data.append(value)
    data.append(0x0c)
    if indexed:
        palette = bytearray(768)
        for i, rgb in colors.items():
            palette[3*i:3*i+3] = bytes(rgb)
        data.extend(palette)
    return bytes(data), (0xf800, 0x07e0, 0x001f, 0xffff, 0xffff, 0x11aa)


def check(exe, root):
    game = root/"图像 目录"
    game.mkdir()
    env = dict(os.environ, HOME=str(root), XDG_DATA_HOME=str(root/"data"),
               XDG_CONFIG_HOME=str(root/"config"), SDL_VIDEO_DRIVER="dummy",
               SDL_AUDIO_DRIVER="dummy", SDL_RENDER_DRIVER="software", RA2_CONFIG_READONLY="1")

    def run(*args, status=0):
        result = subprocess.run([exe,"--game-dir",game,*args], cwd=root, env=env, capture_output=True,
                                text=True, timeout=30)
        log = result.stdout + result.stderr
        if result.returncode != status or any(key in log for key in ("Sanitizer","runtime error:","Traceback")):
            raise AssertionError(f"{args}: {result.returncode}\n{log[-1500:]}")
        return log

    def view(file, *options, status=0):
        return run("--self-test","--image",file,*options,status=status)

    def samples(log, colors):
        assert "pixels " + " ".join(f"{v:04x}" for v in colors) in log, log[-500:]

    target = game/"快照 1.pCx"
    for flags in product((False,True),repeat=3):
        data, colors = pcx_fixture(*flags)
        target.write_bytes(data)
        samples(view(target.name,"--language","zh"),colors)
    # The three RGB planes do not require a trailing palette marker.
    target.write_bytes(pcx_fixture()[0][:-1])
    samples(view(target),colors)
    view(target,"--palette","wrong.pal",status=1)
    for bad in (data[:12],data[:-1],data[:128]+b"\xc0"+data[129:],
                data[:128]+b"\xff"+data[129:],data[:66]+b"\x02\x00"+data[68:]):
        target.write_bytes(bad)
        assert "cannot open image" in view(target.name,status=1)
    target.write_bytes(data)
    # One visible pixel per RGB plane. Padding varies per channel.
    tiny = bytearray(pcx_fixture(False,False)[0][:128])
    pack_into("<HH",tiny,8,7,11)
    pack_into("<H",tiny,66,2)
    target.write_bytes(tiny+bytes((18,1,52,2,86,3)))
    samples(view(target), (0x11aa,))
    # RGB runs can span planes in one scanline but not the next row.
    tiny[2] = 1
    target.write_bytes(tiny+b"\xc6\xff")
    samples(view(target),(0xffff,))
    target.write_bytes(tiny+b"\xc7\xff")
    view(target,status=1)
    target.write_bytes(data)
    print("RGB and indexed PCX, uncompressed and RLE, row padding and truncation OK")

    a = bytes([0,1,2,3,1,2])
    shape = shp([a,a[::-1]],3,2)
    sample = game/"unit.shp"
    sample.write_bytes(shape)
    assert "NO PALETTE" in view(sample)
    pal = b"\0\0\0\x3f\0\0\0\x3f\0\0\0\x3f".ljust(768,b"\0")
    (game/"UniTtEm.Pal").write_bytes(pal)
    rgb = (0,0xf800,0x07e0,0x001f,0xf800,0x07e0)
    log = view("UNIT.SHP")
    samples(log,rgb)
    assert "next 07e0 f800 001f 07e0 f800 0000" in log
    # H is opt-in. A nonzero mask halves only the background under a
    # transparent body pixel. Opaque body pixels use the normal palette.
    assert "paired 7bef f800 07e0 001f f800 07e0" in log
    sample.write_bytes(shp([a,bytes(6),a[::-1]],3,2))
    odd = view(sample)
    assert "next 0000 0000 0000 0000 0000 0000" in odd and "paired " not in odd
    # On a full-size canvas a newly cropped frame must clear the last one.
    shifted = bytearray(shape)
    pack_into("<4H",shifted,8+24,2,1,1,1)
    sample.write_bytes(shifted)
    assert "next 0000 0000 0000 0000 0000 07e0" in view(sample)
    # Sprite one pixel outside its canvas, including while stepping.
    pack_into("<H",shifted,8+24,3)
    sample.write_bytes(shifted)
    assert "frame bounds" in view(sample,status=1)
    sample.write_bytes(shape)
    # Compressed frame, offset one pixel right, repeated transparent run.
    cropped = pack("<4H4HB11xI",0,5,1,1,1,0,4,1,3,32) + b"\x06\0\x01\0\x02\x03"
    crop = game/"cropped.shp"
    crop.write_bytes(cropped)
    samples(view(crop), (0,0xf800,0,0,0x001f))
    for bad in (shape[:31],shape[:-1],cropped[:-1],cropped[:-2]+b"\x05\x03"):
        crop.write_bytes(bad)
        assert "cannot open image" in view(crop,status=1)
    # Some retail rows include a single extra transparent pixel at the end.
    tail = cropped[:32] + b"\x05\0\x01\0\x04"
    crop.write_bytes(tail)
    samples(view(crop), (0,0xf800,0,0,0))
    assert crop.read_bytes() == tail
    for bad in (tail[:-1]+b"\x05", tail[:-1]+b"\x02",
                cropped[:32]+b"\x07\0\x01\x01\x01\x01\x01",
                cropped[:32]+b"\x06\0\x01\0\x03\x03"):
        crop.write_bytes(bad)
        assert "cannot open image" in view(crop,status=1)
    crop.unlink()

    deep = root.joinpath(*(["测试 图片"]*24))
    deep.mkdir(parents=True)
    external = deep/"模型 样例.ShP"
    external.write_bytes(shape)
    assert len(os.fsencode(external)) > 260
    ext = external.with_suffix(".pal")
    ext.write_bytes(pal[:3]+pal[9:12]+pal[6:9]+pal[3:6]+pal[12:])
    samples(view(external), (0,0x001f,0x07e0,0xf800,0x001f,0x07e0))
    samples(view(external,"--palette","unittem.pal"),rgb)
    ext.write_bytes(pal[:-1])
    samples(view(external),rgb)
    view(external,"--palette",ext,status=1)
    ext.write_bytes(bytes([100])*768)
    view(external,"--palette",ext,status=1)
    view(external,"--palette","missing.pal",status=1)
    run("--palette","unittem.pal","--menu",status=64)
    run("--image",status=64)
    print("SHP canvas, transparent runs, adjacent and selected palettes, Chinese paths OK")

    art = b"[CAHUT]\r\nNewTheater=yes\r\nCameo=ICON\r\nAltCameo=ALT\r\nBuildup=GROW\r\nActiveAnimTwoDamaged=FLASH\r\n"
    # Theater sheets and real terrain tiles use the same extensions. A valid
    # first frame alone does not make the second, truncated frame browsable.
    tile = tmp(record(1))
    house = game / "温带 房屋.TeM"
    house.write_bytes(shape)
    samples(view(house, "--language", "zh"), rgb)
    for name in ("shadows.dEs", "newcity.UbN", "moon.LUN"):
        (game / name).write_bytes(cropped)
    for name, bad in (("grass01.TEM", tile), ("broken.SNO", shape[:-1]), ("empty.UBN", bytes(32)),
                      ("short.LUN", shape[:31]), ("badrow.DES", cropped[:-1])):
        (game / name).write_bytes(bad)
    assert "cannot open image" in view("grass01.TEM", status=1)
    blue = pal[:3]+pal[9:12]+pal[6:9]+pal[3:6]+pal[12:]
    winter = (0,0x001f,0x07e0,0xf800,0x001f,0x07e0)
    art += b"[Extra]\r\nImage=PATCH.TEM\r\n[Ground01]\r\nTheater=yes\r\n"
    placeholder = pack("<4H",0,0,0,2) + bytes([204])*48
    (game/"Blank.shp").write_bytes(placeholder)
    art += b"[EmptySprite]\r\nImage=Invisible\r\n"
    files = {"ARTMD.INI":art, "INVISIBLE.SHP":placeholder, "RULESMD.INI":b"[InfantryTypes]\r\n0=MAN\r\n",
             "UNUSED.SHP":shape, "TRIALART.INI":b"[BuildingImages]\r\nHub=Unused\r\n",
             "UNIT.SHP":shp([a[::-1]],3,2), "HUT.PAL":pal}
    for stem in ("CTHUT","MAN","GROW","FLASH","BASE"):
        files[stem+".SHP"] = shape
    (game/"ra2MD.MIX").write_bytes(archive({"LOCALMD.MIX":archive(files),
                                          "TEMPERAT.MIX":archive({"CTHUT.TEM":shape, "PATCH.TEM":cropped,
                                                                   "GROUND01.TEM":tile, "BASE.TEM":shape[:-1]}),
                                          "SNOWMD.MIX":archive({"CAHUT.SNO":shape, "UNITSNO.PAL":blue}),
                                          "URBAN.MIX":archive({"CUHUT.URB":shape, "ISOURB.PAL":blue}),
                                          "CAMEOMD.MIX":archive({"ICON.SHP":shape,"ALT.SHP":shape})}))
    (game/"Trialart.ini").write_bytes(b"[BuildingImages]\r\nHub=Base\r\n")
    report = run("--list-content")
    expected = {"CTHUT.SHP","MAN.SHP","ICON.SHP","ALT.SHP","GROW.SHP","FLASH.SHP","BASE.SHP",
                sample.name,target.name,house.name,"shadows.dEs","newcity.UbN","moon.LUN",
                "CTHUT.TEM","CAHUT.SNO","CUHUT.URB","PATCH.TEM"}
    assert f"Images ({len(expected)})" in report and all("  "+f+"\n" in report for f in expected), report
    assert "Blank.shp" not in report and "INVISIBLE.SHP" not in report, report
    assert "UNUSED.SHP" not in report and "  UNIT.SHP" not in report, report
    for bad in ("grass01.TEM","broken.SNO","empty.UBN","short.LUN","badrow.DES","GROUND01.TEM","BASE.TEM"):
        assert "  " + bad + "\n" not in report, report
    samples(view("cthut.tem"),rgb)
    samples(view("patch.TEM"),(0,0xf800,0,0,0x001f))
    samples(view("cahut.sno"),winter)
    samples(view("cuhut.urb"),winter)
    samples(view("CAHUT.SNO","--palette","unittem.pal"),rgb)
    samples(view("icon.shp"),rgb)
    samples(view("Unit.shp"),rgb)
    ref = "ra2md.mix:localmd.mix:"
    samples(view(ref+"unit.shp","--palette",ref+"HUT.PAL"),rgb[::-1])
    print("Art, rules, cameos and local overrides, loose files and nested MIX selection OK")

    external = root/"自制样例"
    external.mkdir()
    write(external)
    building = view(external/"BUILDUP.SHP")
    assert "frames 12" in building and "paired " in building
    print("Multi-frame shadow pairing, odd frame count and changing frame rectangles OK")
    assert "CAMEO.PAL" in view(external/"POSTICON.SHP")


if __name__ == "__main__":
    with TemporaryDirectory(prefix="native images ") as directory:
        check(Path(sys.argv[1]).resolve(strict=True),Path(directory))
