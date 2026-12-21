# SPDX-License-Identifier: GPL-3.0-or-later
"""Attach the engine's short-range building shield to the trial power plant."""
from mission_art import shapes
from mission_test import register_animation, to_ini
from production_mission_test import Sprite


def pulse():
    frames = []
    for frame in range(16):
        image = Sprite(208, 112)
        for delay, color in ((0, 41), (3, 42), (6, 39)):
            radius = 8 + 6 * (frame - delay)
            if radius > 4:
                image.disk(104, 56, radius, color)
                image.disk(104, 56, radius - 3, 0)
        frames.append(image.pixels)
    return shapes(208, 112, frames)


def icon():
    image = Sprite(60, 48)
    image.fill(0, 0, 60, 48, 33)
    for row in range(30):
        width = 15 if row < 15 else 30 - row
        image.fill(30 - width, row + 8, width * 2, 1, 42)
        image.fill(30, row + 8, width, 1, 41)
    return shapes(60, 48, [image.pixels, bytes(60 * 48)])


def shields(root):
    path = root / "rulesmd.ini"
    rules = path.read_text().replace("[General]\n", """[General]
ForceShieldRadius=4
ForceShieldDuration=96
ForceShieldBlackoutDuration=165
ForceShieldPlayFadeSoundTime=24
ForceShieldInvokeAnim=ARCFLASH
""")
    # The engine grants this once per house and revokes it when its last
    # power plant is lost. Set the timer longer than the power outage.
    rules = rules.replace("[Power]\n", "[Power]\nSuperWeapon=Cover\n")
    rules += """
[SuperWeaponTypes]
0=Cover
[Cover]
Name=Shield
Type=ForceShield
Action=ForceShield
RechargeTime=0.30
IsPowered=yes
SidebarImage=FIELDIC
ShowTimer=no
DisableableFromShell=no
"""
    path.write_bytes(to_ini(register_animation(rules, "ARCFLASH")))
    with (root / "artmd.ini").open("ab") as art:
        art.write(to_ini("""
[ARCFLASH]
Normalized=no
Rate=300
LoopStart=0
LoopEnd=15
LoopCount=1
Surface=yes
"""))
    (root / "ARCFLASH.SHP").write_bytes(pulse())
    (root / "FIELDIC.SHP").write_bytes(icon())
