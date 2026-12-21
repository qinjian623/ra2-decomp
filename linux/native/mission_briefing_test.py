#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check Read_Scenario and the original F1 dialog against the same mission index."""
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from mission_test import fixtures, raw_shape, to_ini, trial_text  # noqa: E402
from trial_campaign import campaign  # noqa: E402

# The old index has a missing CSF label but a usable UTF-16 Name. Its
# second chapter uses a valid label, so stale text will fail both checks.
legacy = """[MISSION.MAP]
Name=4e2d,7ee7,
UIName=TRIAL:Unknown
Briefing=TRIAL:Bridge
LSLoadMessage=TRIAL:Heading
LSLoadBriefing=TRIAL:Bridge
LS800BriefLocX=32
LS800BriefLocY=24
[INTERCEPT.MAP]
UIName=TRIAL:PortName
Briefing=TRIAL:Missing
LSLoadBriefing=TRIAL:Port
LSLoadMessage=TRIAL:Missing
LS800BriefLocX=32
LS800BriefLocY=24
"""
expansion = """[MISSION.MAP]
Name=4e2d,7ee7,
UIName=TRIAL:BeaconName
Briefing=TRIAL:Beacon
LSLoadBriefing=TRIAL:Beacon
LSLoadMessage=TRIAL:Heading
LS800BkgdName=SECTOR.SHP
LS800BkgdPal=SECTOR.PAL
LS800BriefLocX=32
LS800BriefLocY=24
[INTERCEPT.MAP]
UIName=TRIAL:RailName
Briefing=TRIAL:Rail
LSLoadBriefing=TRIAL:Rail
LSLoadMessage=TRIAL:RailName
LS800BkgdName=ABSENT.SHP
LS800BkgdPal=ABSENT.PAL
LS800BriefLocX=32
LS800BriefLocY=24
"""
labels = {
    "TRIAL:Heading": ("Check 100% ready", "进度 100%"),
    "TRIAL:Bridge": ("Reach the bridge.", "到达桥头。"),
    "TRIAL:PortName": ("Harbor", "港口"),
    "TRIAL:Port": ("Watch the harbor.", "留意港口。"),
    "TRIAL:BeaconName": ("Beacon", "灯塔"),
    "TRIAL:Beacon": ("Reach the beacon.", "前往灯塔。"),
    "TRIAL:RailName": ("Freight yard", "货站"),
    "TRIAL:Rail": ("Protect the train.", "保护列车。"),
}


def check(exe, with_md, partial=False):
    with TemporaryDirectory(prefix="campaign briefing ") as directory:
        root = Path(directory)
        fixtures(root)
        campaign(root)
        (root / "MISSIONMD.INI").unlink()
        (root / "Mission.ini").write_bytes(to_ini(legacy))
        if with_md:
            (root / "Sector.shp").write_bytes(raw_shape(16, 10))
            palette = bytes((63, 0, 0)) * 256
            (root / ("Absent.pal" if partial else "Sector.pal")).write_bytes(palette)
            for shape in ("SPLDBR.SHP", "TTLBR800.SHP", "SPLDBRL.SHP"):
                (root / shape).write_bytes(raw_shape(8, 6))
            if not partial:
                (root / "SPLDBR.PAL").write_bytes(palette)
                (root / "LDSCRN.PAL").write_bytes(palette)
            (root / "MiSsIoNmD.InI").write_bytes(to_ini(expansion))
        # Keep both sets of labels in both tables. Picking the wrong INI
        # or locale produces plausible text, not an incidental missing key.
        for chinese, filename in enumerate(("RA2MD.CSF", "TRIALZH.CSF")):
            strings = {key: pair[chinese] for key, pair in labels.items()}
            (root / filename).write_bytes(trial_text(chinese=bool(chinese), extra=strings))

        env = {k: v for k, v in os.environ.items() if not k.startswith(("RA2_TEST_", "RA2_TRIAL_"))}
        env.update(XDG_CONFIG_HOME=directory, XDG_DATA_HOME=directory,
                   RA2_TRIAL_KIND="campaign", RA2_TEST_BRIEFING_TITLE="1", RA2_TEST_LOAD_ART="1",
                   SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software", SDL_AUDIO_DRIVER="dummy",
                   RA2_LANGUAGE="en" if with_md else "zh")
        result = subprocess.run([exe, "--test-campaign"], cwd=root, env=env, timeout=90,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, encoding="utf-8",
                                errors="replace")
        log = result.stdout
        if (result.returncode or "Sanitizer" in log or "runtime error:" in log or
                "ra2: campaign timeout, restart, cell triggers, advance, relay, load and win OK" not in log):
            raise AssertionError(f"campaign with_md={with_md} returned {result.returncode}\n{log}")
        loading = [line for line in log.splitlines() if line.startswith("ra2: loading ")]
        want = [f"ra2: loading MISSION.MAP title=1 text=1 picture={int(with_md and not partial)}",
                f"ra2: loading INTERCEPT.MAP title={int(with_md)} text=1 picture=0"]
        if loading != want:
            raise AssertionError(f"with_md={with_md} partial={partial} expected {want!r}, got {loading!r}\n{log}")
        # mission_view sends F1 at frame 3 of each chapter. The C++ probe
        # compares control 1767 against Scen->BriefingText before printing OK.
        pair = (("Beacon", "Reach the beacon."), ("Freight yard", "Protect the train.")) if with_md else (
            ("中继", "到达桥头。"), ("港口", "留意港口。"))
        expected = []
        for name, (title, briefing) in zip(("MISSION.MAP", "INTERCEPT.MAP"), pair):
            expected += [f"ra2: mission title {name} {title}", f"ra2: briefing {name} [OK] {briefing}"]
        actual = [line for line in log.splitlines() if line.startswith(("ra2: mission title ", "ra2: briefing "))]
        if actual != expected:
            raise AssertionError(f"with_md={with_md} expected {expected!r}, got {actual!r}\n{log}")


if __name__ == "__main__":
    program = Path(sys.argv[1]).resolve()
    check(program, False)
    check(program, True)
    check(program, True, partial=True)
    print("Mission titles, loading screens and F1 briefings from MISSION.INI and MISSIONMD.INI OK")
