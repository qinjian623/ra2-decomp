#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Run the original animated menu with generated interface and scenario data."""
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from lan_mission_test import multiplayer_fixtures  # noqa: E402
from mission_test import archive, mission, raw_shape, to_ini  # noqa: E402


def fixtures(root):
    multiplayer_fixtures(root, skirmish=True)
    # Only indices 0, 1 and 9 are playable. Slots in between include
    # neutral and passive houses and must never be chosen at random.
    path = root / "rulesmd.ini"
    rules = path.read_text()
    for team in ("TeamA", "TeamB"):
        rules = rules.replace(f"[{team}]\n", f"[{team}]\nMultiplay=yes\nUIName=HELLO\n")
    extra = [f"Reserve{i}" for i in range(4, 10)]
    names = "".join(f"{i}={name}\n" for i, name in enumerate(extra, 4))
    rules = rules.replace("[Sides]\n", names + "[Sides]\n")
    rules += "".join(f"[{name}]\nSide=SideA\nColor=Red\n" for name in extra)
    path.write_bytes(to_ini(rules + "Multiplay=yes\nUIName=HELLO\n"))
    # The original side panel uses the button background height for both
    # layout and animation. Give it full rows and the needed animation frames.
    for name, width, height, frames in (
        ("SDBTNANM", 164, 37, 20), ("SDMPBTN", 164, 42, 12),
        ("SDTP", 164, 156, 12), ("SDBTNBKGD", 164, 37, 12),
        ("SDWRNTMP", 164, 45, 8), ("SDBTM", 164, 30, 12),
        ("MNBTTN", 164, 37, 20), ("MNSCRNL", 400, 340, 8), ("MNSCRNS", 320, 300, 8),
    ):
        (root / f"{name}.SHP").write_bytes(raw_shape(width, height, frames, 20))
    # Reset should preview the MIX defaults. Esc must keep the local overrides.
    (root / "KeyboardMD.ini").write_bytes(to_ini("[Hotkey]\nStopObject=83\nGuardObject=71\n"))
    common = {name: raw_shape() for name in ("BUILDNGZ.SHA", "WRENCH.SHP", "POWEROFF.SHP")}
    common["KEYBOARDMD.INI"] = to_ini("[Hotkey]\nStopObject=75\n")
    (root / "conqmd.mix").write_bytes(archive(common))
    # The multiplayer fixture removes the player, units and houses. Use the
    # single-player source with the same generated terrain for the campaign.
    multiplayer = (root / "mission.map").read_bytes()
    (root / "SCOUT.map").write_bytes(to_ini(mission) + multiplayer[multiplayer.index(b"[Map]"):])
    (root / "BATTLEMD.INI").write_bytes(to_ini(
        "[Battles]\n0=TestMission\n1=all1\n[TestMission]\nScenario=mission.map\nCD=0\n"
        "Description=HELLO\n[all1]\nScenario=SCOUT.map\nCD=0\nDescription=HELLO\n"))
    # A change of filename distinguishes accepting a new map from cancelling
    # the picker and leaving its last preview visible.
    (root / "second.map").write_bytes(multiplayer.replace(
        b"Name=Signal test", b"Name=Second trial", 1))
    (root / "FIELD.PKT").write_bytes(to_ini(
        "[MultiMaps]\n1=Mission\n2=Second\n"
        "[Mission]\nDescriptionText=Trial\nMinPlayers=2\nMaxPlayers=2\nGameMode=standard,ffa\n"
        "[Second]\nDescriptionText=Trial two\nMinPlayers=2\nMaxPlayers=2\nGameMode=standard,ffa,river\n"))


if __name__ == "__main__":
    with TemporaryDirectory() as directory:
        root, exe = Path(directory), Path(sys.argv[1]).resolve()
        fixtures(root)
        subprocess.run([exe, "--test-engine-menu"], cwd=root, check=True, timeout=150)
        path = root / "rulesmd.ini"
        default = path.read_text().replace("[MultiplayerDialogSettings]\n",
                                           "[MultiplayerDialogSettings]\nMoney=8100\n", 1)
        path.write_bytes(to_ini(default))
        extra = default.replace("Money=8100", "Money=9400").replace("Sample=42", "Sample=42\nName=Orchard", 1)
        (root/"RuLeMdExtra.InI").write_bytes(to_ini(extra))
        for mode in ("--test-rules-picker", "--test-rules-cancel"):
            subprocess.run([exe, mode], cwd=root, check=True, timeout=20)
