#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""List only graphics that the trial can open from the local game directory."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from bootstrap_test import archive, hva  # noqa: E402
from outpost_art import write as buildings  # noqa: E402
from rover_model import rover  # noqa: E402
from unit_art import write as infantry  # noqa: E402


def empty(data, frame):
    offset = 8 + 24*frame
    return data[:offset] + bytes(24) + data[offset+24:]


def check(exe, root):
    local = root/"本机 资源"
    local.mkdir()
    env = dict(os.environ, HOME=str(root), XDG_CONFIG_HOME=str(root/"settings"),
               XDG_DATA_HOME=str(root/"data"), RA2_CONFIG_READONLY="1")

    def show():
        before = {p.name: p.stat().st_mtime_ns for p in local.iterdir()}
        result = subprocess.run([exe, "--game-dir", local, "--list-unit-art"], cwd=root, env=env,
                                text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=25)
        text = result.stdout
        if result.returncode or any(word in text for word in ("Sanitizer", "runtime error:", "Traceback")):
            raise AssertionError(f"{result.returncode}\n{text[-1400:]}")
        assert {p.name: p.stat().st_mtime_ns for p in local.iterdir()} == before
        assert str(root) not in text
        return text

    assert "Local unit art (0)" in show()
    infantry(local)
    text = show()
    assert "Walker=BEACON" in text and "Walker=MENDER" in text, text
    assert "actions=Ready,Guard,Walk,FireUp" in text
    other = root/"buildings"
    other.mkdir()
    buildings(other)
    files = {p.name: p.read_bytes() for path in (other,local) for p in path.iterdir()}
    for p in local.iterdir():
        p.unlink()
    files.update(rover())
    files["GAPOST.TEM"] = empty(files["BARRACK.SHP"],2)
    files["GAUP.TEM"] = empty(files["BUILDUP.SHP"],6)
    files["GGHALL.SHP"] = files["BARRACK.SHP"]
    files["BEACON.SHP"] = empty(files["BEACON.SHP"],88)
    files["BROKEN.SHP"] = empty(files["OUTPOST.SHP"],0)
    files["TORN.SHP"] = bytearray(files["GAPOST.TEM"])
    files["TORN.SHP"][60] = 1
    files["TORN.SHP"] = bytes(files["TORN.SHP"])
    files["TINY.HVA"] = hva(2)
    files["TINY.VXL"] = files["TWIN.VXL"]
    files["RULES.INI"] = b"[BuildingTypes]\n1=NotSelected\n"
    files["RULESMD.INI"] = (
        b"[BuildingTypes]\n1=Quarters\n2=Station\n3=Hangar\n4=Huge\n5=Broken\n6=Torn\n7=NoFile\n8=../other\n"
        b"[Quarters]\nImage=Bunks\n[Station]\nImage=Shelter\n[Hangar]\nImage=Factory\n"
        b"[InfantryTypes]\n1=Operator\n2=GuardOnly\n3=Copy\n[Operator]\nImage=Radio\n[Copy]\nImage=Radio\n"
        b"[VehicleTypes]\n1=Scout\n2=Missing\n[Scout]\nImage=Spotter\n[Missing]\nImage=../ROVER\n"
        b"[AircraftTypes]\n1=Survey\n2=Tiny\n[Survey]\nImage=Wing\n")
    files["ARTMD.INI"] = files["ART.INI"] + (
        b"[Bunks]\nImage=GAPOST\nBuildup=GAUP\nFoundation=2x2\nTheater=yes\nNewTheater=yes\nCameo=POSTICON\n"
        b"[Shelter]\nImage=GAHALL\nFoundation=3x3\nNewTheater=yes\n"
        b"[Factory]\nImage=OUTPOST\nFoundation=5x3\n[Huge]\nImage=OUTPOST\nFoundation=4x4\n"
        b"[Radio]\nImage=BEACON\nSequence=BotSteps\n[GuardOnly]\nImage=MENDER\nSequence=Short\n"
        b"[Short]\nGuard=0,2,2\nWalk=500,4,4\n[Spotter]\nImage=ROVER\nVoxel=yes\nCameo=HUBICON\n"
        b"[Wing]\nImage=TWIN\nVoxel=yes\n")
    files["ART.INI"] = b"[NotSelected]\nImage=OUTPOST\nFoundation=2x2\n"
    pack = local/"ra2Md.mix"
    pack.write_bytes(archive({"LOCALMD.MIX": archive(files)}))
    found = show()
    for item in ("Building Quarters  art=Bunks file=GAPOST.TEM", "buildup=GAUP.TEM stages=6",
                 "cameo=POSTICON.SHP", "Hub=Quarters", "file=GGHALL.SHP", "Plant=Station  roles: Plant Dock",
                 "Works=Hangar  roles: Works", "Infantry Operator  art=Radio file=BEACON.SHP",
                 "Walker=Copy", "actions=Guard (partial)", "Vehicle Scout  art=Spotter file=ROVER.VXL",
                 "turret=ROVERTUR.VXL barrel=ROVERBARL.VXL cameo=HUBICON.SHP", "Probe=Scout",
                 "Aircraft Survey  art=Wing file=TWIN.VXL motion=TWIN.HVA", "Kite=Survey"):
        assert item in found, (item,found)
    for item in ("=Huge","=Broken","=Torn","=Tiny","=Missing","=NoFile","=NotSelected","../"):
        assert item not in found, (item,found)
    # Invalid palette values must not wrap when scaled to eight bits.
    (local/"UNITTEM.PAL").write_bytes(bytes([100])*768)
    invalid = show()
    assert "Local unit art (0)" in invalid, invalid
    (local/"UNITTEM.PAL").unlink()
    (local/"CAMEO.PAL").write_bytes(bytes([100])*768)
    icons = show()
    assert "cameo=" not in icons and "Hub=Quarters" in icons
    (local/"ROVERTUR.HVA").write_bytes(b"bad animation")
    partial = show()
    assert "Probe=Scout" in partial and "turret=" not in partial and "barrel=" not in partial
    (local/"ROVER.HVA").write_bytes(b"bad animation")
    assert "Probe=Scout" not in show()
    print("Building sheets, infantry actions, vehicle parts and aircraft verified against local and nested MIX files")


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        check(Path(sys.argv[1]).resolve(),Path(folder))
