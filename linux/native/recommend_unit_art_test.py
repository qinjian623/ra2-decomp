#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Recommend only usable unit art from local, generated RULES and ART."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from outpost_art import write as buildings  # noqa: E402
from rover_model import rover  # noqa: E402
from unit_art import unit_files  # noqa: E402


def check(exe, root):
    local = root/"本机 图片"
    local.mkdir()
    env = dict(os.environ, HOME=str(root), XDG_CONFIG_HOME=str(root/"settings"),
               XDG_DATA_HOME=str(root/"data"), RA2_CONFIG_READONLY="1")

    def run(option="--recommend-unit-art", status=0):
        before = {p.name: p.stat().st_mtime_ns for p in local.iterdir()}
        result = subprocess.run([exe, "--game-dir", local, option], cwd=root, env=env,
                                text=True, capture_output=True, timeout=25)
        assert result.returncode == status, (result.returncode, result.stderr[-1200:])
        assert not any(s in result.stderr for s in ("Sanitizer", "runtime error:", "Traceback")), result.stderr
        assert {p.name: p.stat().st_mtime_ns for p in local.iterdir()} == before
        assert str(root) not in result.stdout
        return result.stdout

    buildings(local)
    # ART alone has usable sheets, but no evidence that one belongs to a particular role.
    assert run(status=1) == ""
    units = unit_files()
    art = local/"ART.INI"
    art.write_bytes(art.read_bytes() + units.pop("ART.INI") + (
        b"[Unknown]\nImage=BARRACK\n[Wide]\nImage=OUTPOST\nFoundation=3x3\n"
        b"[Floor]\nImage=OUTPOST\nFoundation=5x3\n[Short]\nImage=MENDER\nSequence=BadWalk\n"
        b"[BadWalk]\nGuard=0,2,2\nWalk=500,4,4\n[Wheels]\nImage=ROVER\nVoxel=yes\n"))
    for name, data in {**units, **rover()}.items():
        if not (local/name).exists():
            (local/name).write_bytes(data)
    rules = local/"RULES.INI"
    rules.write_bytes(
        b"[AI]\nBuildConst=NoFile, Mystery, Dockside\nBuildBarracks=Missing, zPOST, APost\n"
        b"[General]\nEngineer=Partial\nBaseUnit=Crane\nHarvesterUnit=Truck\nPadAircraft=Glider\n"
        b"[BuildingTypes]\n0=APost\n1=ZPost\n2=Dockside\n3=Mystery\n4=GarageBay\n"
        b"5=Workshop\n6=Solar\n7=NoFile\n8=FirstAid\n9=Bank\n"
        b"[APost]\nImage=BARRACK\nFactory=InfantryType\n[ZPost]\nImage=BARRACK\n"
        b"[Dockside]\nImage=Wide\nFactory=UnitType\nNaval=yes\n[Mystery]\nImage=Unknown\n"
        b"[GarageBay]\nImage=OUTPOST\nUnitsGainSelfHeal=1\n[Workshop]\nImage=Floor\nFactory=UnitType\n"
        b"[Solar]\nImage=OUTPOST\nPower=40\n[FirstAid]\nImage=BARRACK\nInfantryGainSelfHeal=1\n"
        b"[Bank]\nImage=OUTPOST\nProduceCashAmount=40\n"
        b"[InfantryTypes]\n1=Partial\n2=Repairer\n[Partial]\nImage=Short\nEngineer=yes\n"
        b"[Repairer]\nImage=MENDER\nEngineer=yes\n"
        b"[VehicleTypes]\n1=Crane\n2=Truck\n3=Float\n4=Car\n[Crane]\nImage=Wheels\n"
        b"[Truck]\nImage=Wheels\n[Float]\nImage=Wheels\nNaval=yes\nPassengers=4\n"
        b"[Car]\nImage=Wheels\n[AircraftTypes]\n1=Glider\n[Glider]\nImage=TWIN\n")
    expected = {"Post=ZPost", "Dock=Dockside", "Garage=GarageBay", "Works=Workshop", "Power=Solar",
                "Clinic=FirstAid", "Revenue=Bank", "Fixer=Repairer", "Constructor=Crane",
                "Collector=Truck", "Ferry=Float", "Kite=Glider"}
    result = run()
    lines = result.splitlines()
    assert lines[0] == "[UnitArt]" and sorted(lines[1:]) == sorted(expected), result
    listing = run("--list-unit-art")
    assert {line.split(": ", 1)[1] for line in listing.splitlines()
            if line.startswith("  recommended: ")} == expected, listing
    for manual in ("Hub=Mystery", "Walker=Partial", "Probe=Car", "Hub=APost"):
        assert manual in listing, (manual, listing)
    # An expansion list can specify a different order. Missing animation files
    # suppress every role that would have depended on the same incomplete model.
    (local/"RULESMD.INI").write_bytes(rules.read_bytes().replace(b"zPOST, APost", b"APost, ZPost"))
    (local/"ROVER.HVA").write_bytes(b"bad")
    expected -= {"Post=ZPost", "Constructor=Crane", "Collector=Truck", "Ferry=Float"}
    assert sorted(run().splitlines()) == sorted(expected | {"[UnitArt]", "Post=APost"})
    print("Recommended roles, INI order, original type names and manual choices verified")


if __name__ == "__main__":
    with TemporaryDirectory() as folder:
        check(Path(sys.argv[1]).resolve(), Path(folder))
