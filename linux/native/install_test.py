#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Exercise the installed data path with independently named local resources."""
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from bootstrap_test import archive, csf, fixtures  # noqa: E402


def check(exe, root):
    def run(status, *messages, action="--check-install"):
        before = {p.relative_to(root): p.read_bytes() for p in root.rglob("*") if p.is_file()}
        result = subprocess.run([exe, "--game-dir", root, action], cwd=root.parent,
                                stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True,
                                errors="replace", timeout=20)
        text = result.stdout
        if (result.returncode != status or any(s not in text for s in messages)
                or "Sanitizer" in text or "runtime error:" in text):
            raise AssertionError(f"expected {status} and {messages}, got {result.returncode}\n{text[-1800:]}")
        if before != {p.relative_to(root): p.read_bytes() for p in root.rglob("*") if p.is_file()}:
            raise AssertionError("install check changed the game directory")
        return text

    root.mkdir()
    run(2, "RA2MD.MIX")
    fixtures(root)
    for name in ("SOUNDMD", "EVAMD", "THEMEMD"):
        (root / f"{name}.ini").write_bytes(b"[General]\r\nData=1\r\n")
    # Do not require the test harness's sentinel values or fixed campaign name.
    (root / "RULESMD.INI").write_bytes(b"[General]\r\nName=Test\r\n[Unit]\r\nCost=1\r\n")
    (root / "AIMD.INI").write_bytes(b"[General]\r\nName=Computer\r\n")
    (root / "BATTLEMD.INI").write_bytes(b"[Battles]\r\n0=Relay\r\n[Relay]\r\n"
                                        b"Scenario=signal.map\r\nCD=0\r\nDescription=HELLO\r\n")
    (root / "LangMD.mix").write_bytes(archive({"RA2MD.CSF": csf()}))
    (root / "Language.mix").write_bytes(archive({"RA2MD.CSF": b"bad"}))
    ai = root / "AIMD.INI"
    valid = ai.read_bytes()
    for broken in (b"; [General]\r\nName=Computer\r\n", b"[General\nName=Computer]\n"):
        ai.write_bytes(broken)
        run(1, "AIMD.INI: missing INI section", action="--check-data")
    ai.write_bytes(valid)
    run(0, "0 errors", action="--check-data")

    packet = root / "arena.pkt"
    signal = b"[MultiMaps]\r\n0=Signal\r\n[Signal]\r\nDescriptionText=Field\r\nGameMode=standard\r\n"
    packet.write_bytes(signal)
    run(1, "SIGNAL.MAP (not found locally)", "skirmish maps locally available: 0/1")
    empty = root / "SiGnAl.MaP"
    empty.touch()
    run(1, "SIGNAL.MAP (empty or unreadable)", "skirmish maps locally available: 0/1")
    empty.unlink()
    folder = root / "MixFiles"
    folder.mkdir()
    (root / "mapsmd00.mix").unlink()
    (folder / "mapsmd03.mix").write_bytes(archive({"SIGNAL.MAP": b"[Basic]\r\nName=Custom\r\n"}))
    (root / "movmd00.mix").rename(folder / "MoVmd03.mix")
    (root / "thememd.mix").rename(folder / "ThemeMD.mix")
    (root / "MOVMD01.MIX").write_bytes(archive({"OTHER.TXT": b"unused"}))
    run(0, "1 maps, 2 movies", "rules=2", "campaign Relay: SIGNAL.MAP (local)",
        "skirmish maps locally available: 1/1", "0 errors")

    # Collect the extra MIX owner and any animation type made before play.
    extra = root / "Staging.yro"
    extra.write_bytes(archive({"STAGING.PKT": b"[MultiMaps]\r\n"}))
    rules = root / "RULESMD.INI"
    original = rules.read_bytes()
    rules.write_bytes(original + b"[AudioVisual]\r\nSmoke=LocalSmoke\r\n")
    run(0, "rules=3", "skirmish maps locally available: 1/1", "0 errors")
    rules.write_bytes(original)
    extra.unlink()

    # The campaign still has its first map. Only a populated index with
    # no readable entries should fail the skirmish check.
    packet.unlink()
    run(0, "skirmish maps locally available: 0/0", "0 errors")
    packet.write_bytes(signal.replace(b"Signal", b"Absent"))
    run(1, "SIGNAL.MAP (local)", "skirmish maps locally available: 0/1",
        "no registered skirmish maps are readable locally", "1 errors")
    packet.write_bytes(signal.replace(b"0=Signal", b"0=Signal\r\n1=Absent") +
                       b"[Absent]\r\nDescriptionText=Optional\r\nGameMode=standard\r\n")
    run(0, "skirmish maps locally available: 1/2", "0 errors")
    packet.write_bytes(signal)

    # Missing archives stop the original loader. A broken one may instead
    # leave an empty object and let the loader try all the other archives.
    def render_error(name):
        text = run(8, f"missing or invalid {name}")
        assert text.count("missing or invalid ") == 1, text[-1000:]

    for name in ("CONQMD.MIX", "CONQUER.MIX", "CAMEOMD.MIX", "CAMEO.MIX"):
        path = root / name.lower()
        data = path.read_bytes()
        path.write_bytes(data[:3])
        render_error(name)
        path.write_bytes(data)

    # Read the nested copy if the loose file is absent. Either copy may be
    # truncated; only the one selected by CCFileClass should count.
    loose = root / "cameomd.mix"
    good = loose.read_bytes()
    loose.unlink()
    render_error("CAMEOMD.MIX")
    nested = root / "ExPaNdMd42.MiX"
    nested.write_bytes(archive({"CAMEOMD.MIX": good}))
    run(0, "0 errors")
    override = root / "CaMeOmD.MiX"
    override.write_bytes(good[:-1])
    render_error("CAMEOMD.MIX")
    nested.write_bytes(archive({"CAMEOMD.MIX": good[:-1]}))
    override.write_bytes(good)
    run(0, "0 errors")
    override.unlink()
    render_error("CAMEOMD.MIX")
    nested.unlink()
    loose.write_bytes(good)

    alternate = root / "RuLeMdLocal.InI"
    alternate.write_bytes(b"[General]\r\nName=Alternative\r\n")
    run(0, "rules=2", "0 errors")
    alternate.unlink()

    for name, broken, status, message in (
        ("ARTMD.INI", b"", 4, "ARTMD.INI"),
        ("AIMD.INI", b"bad", 4, "AIMD.INI"),
        ("RA2MD.CSF", b"bad", 4, "truncated CSF"),
        ("BATTLEMD.INI", b"bad", 1, "no campaigns"),
        ("MPMODESMD.INI", b"bad", 1, "no multiplayer modes"),
        ("SOUNDMD.ini", b"", 1, "SOUNDMD.INI"),
        ("genermd.mix", None, 1, "GENERMD.MIX"),
        ("dpod.vxl", None, 9, "DPOD.VXL"),
    ):
        file = root / name
        original = file.read_bytes() if file.exists() else None
        if broken is None:
            file.unlink()
        else:
            file.write_bytes(broken)
        run(status, message)
        if original is not None:
            file.write_bytes(original)
        else:
            file.unlink()


if __name__ == "__main__":
    with TemporaryDirectory() as temp:
        check(Path(sys.argv[1]).resolve(), Path(temp) / "安装 数据")
