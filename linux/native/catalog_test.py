#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Check that each original catalog entry resolves to the requested directory or package."""
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory
from zipfile import ZIP_DEFLATED, ZipFile

sys.dont_write_bytecode = True
sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "movie"))
from landscape_test import terrain  # noqa: E402
from movie_test import sample  # noqa: E402
from startup_test import archive, csf  # noqa: E402


def classic(root, run, data):
    # Exercise the archive-only catalogs. A loose .PKT would already be
    # discovered by the original session reader's wildcard search.
    (root / "Language.mix").write_bytes(archive({"RA2.CSF": csf()}))
    (root / "Ra2.mix").write_bytes(archive({
        "LOCAL.MIX": archive({
            "BATTLE.INI": (b"[Battles]\r\n0=Story\r\n[Story]\r\n"
                           b"Scenario=Start.map\r\nDescription=HELLO\r\n"),
            "MPMODES.INI": b"[Battle]\r\n0=HELLO,HELLO,BASE.INI,standard,true\r\n",
            "ART.INI": b"[Movies]\r\n0=Intro\r\n1=Final.vqa\r\n2=NotFound\r\n",
            "MISSIONS.PKT": b"[MultiMaps]\r\n0=Arena\r\n[Arena]\r\nDescription=HELLO\r\n",
        })
    }))
    (root / "Maps01.mix").write_bytes(archive({"Start.map": data, "Next.map": data}))
    (root / "Multi.mix").write_bytes(archive({"Arena.map": data, "Match.map": data}))
    (root / "Movies01.mix").write_bytes(archive({
        "INTRO.BIK": sample(), "FINAL.VQA": b"legacy", "EXTRA.BIK": sample(),
    }))
    (root / "Local.MpR").write_bytes(data + b"\r\n[Basic]\r\nName=Local Field\r\n")
    (root / "Bonus.yro").write_bytes(archive({
        "MISSIONS.PKT": b"[MultiMaps]\r\n1=Hidden\r\n", "Hidden.map": data,
    }))
    report = run("--list-content", directory=root)
    for entry in ("Game modes (1)", "BASE.INI  Hello / AI allowed", "Maps (4)",
                  "START.MAP  Campaign / Hello", "Arena.MAP  Hello", "Local.MpR  Local Field",
                  "Bonus.yro:Hidden.MAP", "Movies (2)", "Intro.BIK", "Final.VQA"):
        assert entry in report, (entry, report)
    assert "NotFound" not in report and "Extra.BIK" not in report, report
    for path in ("START.MAP", "Arena.MAP", "Local.MpR", "Bonus.yro:Hidden.MAP"):
        assert "940 cells" in run("--check-map", path, directory=root)

    # A second chapter inside Maps01.mix has no BATTLE.INI entry. Its
    # missing UIName must fall back to the hexadecimal Unicode Name.
    legacy = (b"[START.MAP]\r\nUIName=HELLO\r\nBriefing=GUI:ExitGame\r\n"
              b"[NEXT.MAP]\r\nUIName=Unknown\r\nName=4e2d,6587\r\nBriefing=HELLO\r\n"
              b"[ABSENT.MAP]\r\nUIName=HELLO\r\n[./NEXT.MAP]\r\nUIName=HELLO\r\n")
    (root / "mission.ini").write_bytes(legacy)
    chapters = run("--list-content", directory=root)
    assert "Maps (5)" in chapters and chapters.count("START.MAP") == 1, chapters
    assert "START.MAP  Campaign / Hello  Briefing / 退出" in chapters, chapters
    assert "NEXT.MAP  Mission / 中文  Briefing / Hello" in chapters, chapters
    assert "MISSING:" not in chapters and "ABSENT.MAP" not in chapters and "./NEXT.MAP" not in chapters, chapters
    assert "940 cells" in run("--check-map", "NEXT.MAP", directory=root)

    for value, expected in ((b"Cafe", "Cafe"), (b"4e2d,6587,", "中文"), (b"6d4b,8bd5,d83d,dcc1", "测试📁"),
                            (b"41," * 167, "A" * 167), (b"99,,20", "NEXT.MAP")):
        (root / "mission.ini").write_bytes(legacy.replace(b"4e2d,6587", value))
        result = run("--list-content", directory=root)
        assert f"NEXT.MAP  Mission / {expected}  Briefing / Hello" in result, result
    (root / "mission.ini").write_bytes(legacy)

    # Expansion catalogs win independently of the language pack. With no
    # RA2MD.CSF available, both the new mission and mode still get titles.
    (root / "LangMD.mix").write_bytes(archive({"Other.txt": b"no string table here"}))
    (root / "BattleMD.ini").write_bytes(
        b"[Battles]\r\n0=ExtraStory\r\n[ExtraStory]\r\nScenario=Next.map\r\nDescription=HELLO\r\n")
    (root / "MPModesMD.ini").write_bytes(
        b"[Battle]\r\n0=HELLO,HELLO,EXP.INI,standard,false\r\n"
        b"[Cooperative]\r\n1=HELLO,HELLO,COOP.INI,coop,false\r\n")
    # A real cooperative entry chooses a map as soon as its mode is constructed.
    (root / "CoopCampMD.ini").write_bytes(
        b"[Campaigns]\r\n0=Pair\r\n[Pair]\r\nCampaignName=HELLO\r\n"
        b"NumberOfCampaignMaps=1\r\nMap1=Team1,Team2,Team3\r\n"
        b"CampaignPlayer1=Red,Blue\r\nCampaignEnemy1=Green\r\n")
    (root / "MissionsMD.pkt").write_bytes(b"[MultiMaps]\r\n0=Match\r\n[Match]\r\nDescription=HELLO\r\n")
    (root / "ArtMD.ini").write_bytes(b"[Movies]\r\n0=Extra\r\n")
    (root / "MissionMD.ini").write_bytes(b"[NEXT.MAP]\nUIName=GUI:ExitGame\nBriefing=Unknown\n")
    mixed = run("--list-content", directory=root)
    assert "NEXT.MAP  Campaign / Hello / 退出" in mixed and "Briefing /" not in mixed, mixed
    for entry in ("Game modes (2)", "COOP.INI  Hello / Human players", "EXP.INI  Hello / Human players", "Maps (4)",
                  "NEXT.MAP  Campaign / Hello", "Match.MAP  Hello", "Movies (1)", "Extra.BIK"):
        assert entry in mixed, (entry, mixed)
    for entry in ("BASE.INI", "START.MAP", "Arena.MAP", "Intro.BIK", "Final.VQA"):
        assert entry not in mixed, (entry, mixed)


def standalone_campaigns(root, run, data):
    def index(*stories):
        lines = ["[Battles]"] + [f"{i}={name}" for i, (name, _) in enumerate(stories)]
        for name, scenario in stories:
            lines.extend([f"[{name}]", f"Scenario={scenario}.map", "Description=HELLO"])
        return ("\r\n".join(lines) + "\r\n").encode("ascii")

    # Only the campaign index makes these archive members visible.
    (root / "Language.mix").write_bytes(archive({"RA2.CSF": csf()}))
    (root / "Maps01.mix").write_bytes(archive({
        name + ".map": data for name in ("Old", "Coast", "Hill", "Classic", "Expansion")
    }))
    (root / "BattleMD_folder.ini").mkdir()
    (root / "Battle_extra.ini").write_bytes(index(("Ignored", "Old")))
    assert run("--list-content", directory=root) == "Maps (0)\nMovies (0)\nSaves (0)\n"

    # Create B before A. The engine updates a repeated campaign name in
    # case-insensitive file order. A second campaign may share its first map.
    (root / "BATTLEMD_b.InI").write_bytes(index(("Route", "Coast"), ("Alias", "Hill")))
    (root / "battlemd_a.ini").write_bytes(index(("Route", "Old"), ("Trail", "Hill"), ("Missing", "Absent")))

    def listed(*names):
        report = run("--list-content", directory=root)
        assert f"Maps ({len(names)})" in report, report
        for name in names:
            assert report.count(f"{name}.MAP  Campaign / Hello") == 1, report

    listed("COAST", "HILL")
    assert "940 cells" in run("--check-map", "COAST.MAP", directory=root)

    # A main index inside MIX still loads alongside the loose entries.
    # When both main indexes exist, only the expansion's is selected.
    (root / "Local.mix").write_bytes(archive({"BATTLE.INI": index(("Base", "Classic"))}))
    listed("COAST", "HILL", "CLASSIC")
    (root / "LocalMD.mix").write_bytes(archive({"BATTLEMD.INI": index(("Main", "Expansion"))}))
    listed("COAST", "HILL", "EXPANSION")


def untranslated_maps(root, run, data):
    packet = (b"[MultiMaps]\n0=Common\n1=Island\n2=Other\n"
              b"[Common]\nDescription=UNTRANSLATED\nMinPlayers=2\nMaxPlayers=4\n"
              b"[Island]\nDescriptionText=Island\nMinPlayers=4\nMaxPlayers=4\n"
              b"[Other]\nMinPlayers=3\nMaxPlayers=6\n")
    for pack in ("East", "West"):
        (root / f"{pack}.yro").write_bytes(archive({
            f"{pack}.pkt": packet, "Common.map": data, "Island.map": data, "Other.map": data}))
    (root / "Single.pkt").write_bytes(packet.replace(b"Common", b"Solo"))
    (root / "Solo.map").write_bytes(data)
    for strings in (False, True):
        if strings:
            (root / "Langmd.mix").write_bytes(archive({"RA2MD.CSF": csf()}))
        report = run("--list-content", directory=root)
        for pack in ("East.yro", "West.yro"):
            assert f"{pack}:Common.MAP  {pack} / Common.MAP (2-4)" in report, report
            assert f"{pack}:Other.MAP  {pack} / Other.MAP (3-6)" in report, report
            assert f"{pack}:Island.MAP  Island (4) [{pack} / Island.MAP]" in report, report
        assert "  Solo.MAP" in report.splitlines(), report


def map_titles(root, run, data):
    # The original engine stores 43 usable UTF-16 units. Leave room for a
    # space and the five characters in "(2-4)" on packet entries.
    long = "雪" * 36
    pack = ("[MultiMaps]\n1=Wind\n2=Hill\n3=River\n4=Old\n"
            "[Wind]\nDescriptionText=风𠀀叶\n"
            f"[Hill]\nDescriptionText={long}𠀀山\n"
            f"[River]\nDescriptionText={long[:-1]}𠀀水\n"
            "[Old]\nDescriptionText=Caf").encode() + b"\xe9\n"
    (root / "Fields.yro").write_bytes(archive({
        "Fields.pkt": pack, **{base + ".map": data for base in ("Wind", "Hill", "River", "Old")}}))
    (root / "Loose.mpr").write_bytes(data + "\n[Basic]\nName=黄河𠀀\n".encode())
    (root / "Close.yrm").write_bytes(data + ("\n[Basic]\nName=" + "云" * 42 + "𠀀\n").encode())
    (root / "Test.pkt").write_bytes("[MultiMaps]\n1=Plain\n[Plain]\nDescriptionText=田野𠀀\n".encode())
    (root / "Plain.map").write_bytes(data)
    report = run("--list-content", directory=root)
    for entry in ("Wind.MAP  风𠀀叶 (2-4)", f"Hill.MAP  {long} (2-4)",
                  f"River.MAP  {long[:-1]}𠀀 (2-4)", "Old.MAP  Café (2-4)",
                  "Loose.mpr  黄河𠀀", "Close.yrm  " + "云" * 42, "Plain.MAP  田野𠀀"):
        assert entry in report, (entry, report)


def overlapping_yro(root, run, data):
    def field(x):
        return data.replace(b"1=20022", f"1=200{x}".encode()).replace(
            b"Waypoint2=22,20", f"Waypoint2={x},20".encode())

    (root / "Langmd.mix").write_bytes(archive({"RA2MD.CSF": csf()}))
    for pack, own, other, x in (("A", "Hill", "Port", 22), ("B", "Port", "Hill", 21)):
        # The same member has distinct titles and coordinates. A duplicate
        # line, a missing field and a field in the other packet must not leak.
        packet = (f"[MultiMaps]\n0=Common\n1={own}\n2=Common\n3={other}\n4=Missing\n"
                  f"[Common]\nDescriptionText=Field {pack}\nMinPlayers=2\nMaxPlayers=6\n"
                  f"[{own}]\nDescription=HELLO\nMinPlayers=3\nMaxPlayers=3\n").encode()
        (root / f"{pack}.yro").write_bytes(archive({
            f"{pack}.pkt": packet, "Common.map": field(x), f"{own}.map": data}))
    report = run("--list-content", directory=root)
    assert "Maps (4)" in report and "Missing.MAP" not in report, report
    # A loose PKT shadows B.PKT for global lookups. The loose map is a
    # separate choice even though both YROs contain its filename.
    (root / "B.pKt").write_bytes(b"[MultiMaps]\n0=Common\n[Common]\nDescriptionText=Loose\n")
    (root / "Common.MAP").write_bytes(field(20))
    (root / "Missing.MAP").write_bytes(data)  # Advertised, but in neither archive.
    mixed = run("--list-content", directory=root)
    assert "Maps (6)" in mixed and "  Missing.MAP" in mixed and "  Common.MAP" in mixed, mixed
    for listing in (report, mixed):
        for pack, own, other in (("A", "Hill", "Port"), ("B", "Port", "Hill")):
            assert listing.count(f"{pack}.yro:Common.MAP  Field {pack} (2-6)") == 1, listing
            assert f"{pack}.yro:{own}.MAP  Hello (3)" in listing, listing
            assert f"{pack}.yro:{other}.MAP" not in listing and ":Missing.MAP" not in listing, listing
    for name, x in (("A.yro:Common.MAP", 22), ("B.yro:Common.MAP", 21), ("Common.MAP", 20)):
        assert f"(13,18) ({x},20)" in run("--check-map", name, directory=root), name
    for missing in ("A.yro:Port.MAP", "A.yro:Missing.MAP"):
        run("--check-map", missing, directory=root, expected=1)


def check(exe, root):
    env = dict(os.environ, SDL_VIDEO_DRIVER="dummy", SDL_RENDER_DRIVER="software",
               SDL_AUDIO_DRIVER="dummy", RA2_CONFIG_READONLY="1", XDG_DATA_HOME=str(root/"profile"))

    def run(*args, directory=root, expected=0):
        p = subprocess.run([exe, "--game-dir", directory, *args], capture_output=True, text=True, timeout=15, env=env)
        if p.returncode != expected or "Sanitizer" in p.stderr or "runtime error:" in p.stderr:
            raise AssertionError(f"{args} returned {p.returncode}\n{p.stdout}{p.stderr}")
        return p.stdout

    assert run("--list-content") == "Maps (0)\nMovies (0)\nSaves (0)\n"
    with TemporaryDirectory(dir=root) as data:
        env["XDG_DATA_HOME"] = data
        folder = Path(data) / "ra2-decomp" / "replays"
        folder.mkdir(parents=True)
        magic = b"RA2 Linux trial replay 1\n"
        meta = {"bytes": 4, "kind": "base", "starts": [1, 2], "teams": [1, 2]}
        def sample_recording(**fields):
            header = json.dumps(dict(meta, **fields), sort_keys=True, separators=(",", ":")).encode()
            return magic + header + b"\nDATA"
        for name, options in (("plain.rec", {}), ("电脑难度.rec", {"ai_levels": ["hard"]}),
                              ("allied.REC", {"build_off_ally": True}),
                              ("both.rec", {"ai_levels": ["easy"], "build_off_ally": True})):
            (folder / name).write_bytes(sample_recording(**options))
        (folder / "broken.rec").write_bytes(sample_recording(bytes=5))
        (folder / "cut.rec").write_bytes(sample_recording()[:-1])
        (folder / "duplicate.rec").write_bytes(sample_recording().replace(b'{"bytes":4', b'{"bytes":4,"bytes":4'))
        (folder / "link.rec").symlink_to("both.rec")
        report = run("--list-content")
        assert "Replays (4)" in report
        for name in ("plain.rec", "电脑难度.rec", "allied.REC", "both.rec"):
            assert name + "  Base vs. AI" in report
        env["XDG_DATA_HOME"] = str(root / "profile")
    meta, record, grid, objects, details = terrain()
    data = meta + grid + objects + details
    with TemporaryDirectory() as folder:
        classic(Path(folder), run, data)
    with TemporaryDirectory() as folder:
        standalone_campaigns(Path(folder), run, data)
    with TemporaryDirectory() as folder:
        overlapping_yro(Path(folder), run, data)
    with TemporaryDirectory() as folder:
        untranslated_maps(Path(folder), run, data)
    with TemporaryDirectory() as folder:
        map_titles(Path(folder), run, data)
    packet = (b"[MultiMaps]\r\n1=Example\r\n2=Next\r\n[Example]\r\n"
              b"DescriptionText=A long map title spanning the entire field 12345\r\n"
              b"MinPlayers=2\r\nMaxPlayers=8\r\n[Next]\r\nDescriptionText=Next\r\n")
    (root / "Bonus.yro").write_bytes(archive({"Bonus.pkt": packet, "Example.map": data, "Next.map": data}))
    (root / "Other.mmx").write_bytes(archive({"Other.pkt": b"[MultiMaps]\r\n1=Else\r\n", "Else.map": data}))
    (root / "LangMD.MIX").write_bytes(archive({"RA2MD.CSF": csf()}))
    (root / "RA2MD.MIX").write_bytes(archive({
        "LOCALMD.MIX": archive({
            "BATTLEMD.INI": (b"[Battles]\r\n0=TestMission\r\n1=ALT_2\r\n2=Missing\r\n3=Bad.ID\r\n"
                             b"[TestMission]\r\nScenario=First.map\r\nCD=0\r\nDescription=HELLO\r\n"
                             b"[ALT_2]\r\nScenario=First.map\r\nDescription=HELLO\r\n"
                             b"[Missing]\r\nScenario=Absent.map\r\nDescription=HELLO\r\n"
                             b"[Bad.ID]\r\nScenario=First.map\r\nDescription=HELLO\r\n"),
            "MPMODESMD.INI": (b"[FreeForAll]\r\n9=HELLO,HELLO,LAST.INI,ffa,false\r\n"
                              b"[Battle]\r\n2=HELLO,HELLO,FIRST.INI,standard,true\r\n"),
            "FIRST.INI": b"[MultiplayerDialogSettings]\r\nAlliesAllowed=no\r\n",
            "ARTMD.INI": (b"[Movies]\n1=First\n2=Invisible\n3=Last.bik\n4=Old\n5=Extra.vqa\n"
                          b"[BoxArt]\nVoxel=yes\nImage=BOX\n[Box]\nVoxel=yes\n"
                          b"[Plane]\nVoxel=yes\n[Sprite]\nVoxel=no\n"),
            "RULESMD.INI": (b"[VehicleTypes]\n1=Test\n2=Sprite\n3=Duplicate\n[AircraftTypes]\n1=Plane\n"
                            b"[Test]\nImage=BoxArt\nTurret=yes\n[Duplicate]\nImage=Box\n"),
            "BOXART.VXL": b"unused section name",
            "BOX.VXL": b"box", "BOXTUR.VXL": b"turret", "SPRITE.VXL": b"not a voxel unit",
            "PLANE.VXL": b"plane",
            "MISSIONMD.INI": (b"[FIRST.MAP]\nUIName=HELLO\nBriefing=GUI:ExitGame\n"
                              b"[EXAMPLE.MAP]\nUIName=HELLO\nBriefing=HELLO\n"),
            "MISSIONSMD.PKT": b"[MultiMaps]\n0=Match\n[Match]\nDescription=HELLO\n",
        })
    }))
    (root / "MaPsmd00.mix").write_bytes(archive({"first.map": data, "match.map": data}))
    (root / "MoVmD00.MIX").write_bytes(archive({
        "FIRST.BIK": sample(), "FIRST.VQA": b"old", "OLD.VQA": b"old",
        "EXTRA.BIK": sample(), "EXTRA.VQA": b"legacy",
    }))
    (root / "intro.VqA").write_bytes(b"sample")
    (root / "last.bik").write_bytes(sample())
    (root / "local.yrm").write_bytes(data + b"\r\n[basic]\r\nName=Custom Map\r\nMinPlayers=2\r\nMaxPlayers=4\r\n")
    (root / "sample.sav").write_bytes(b"test")
    (root / "Other.Vxl").write_bytes(b"model")
    # A general game folder can contain unrelated ZIPs. Browse this one
    # explicitly, then test automatic discovery in the dedicated maps folder.
    bundle = root / "地图 包.ZiP"
    with ZipFile(bundle, "w", ZIP_DEFLATED) as output:
        output.writestr("Fields/水面 2.MpR", data)
        # Distinguish the selected map from both the first entry and the
        # identically named package already mounted from the game directory.
        other = data.replace(b"1=20022", b"1=20021").replace(b"Waypoint2=22,20", b"Waypoint2=21,20")
        output.writestr("Fields/Bonus.YRO", archive({"Bonus.pkt": packet, "Example.map": data, "Next.map": other}))
        output.writestr("readme.txt", "two entries")
    before = {p.name: p.read_bytes() for p in root.iterdir()}
    report = run("--list-content")
    for value in ["Maps (6)", "FIRST.MAP  Campaign / Hello", "Bonus.yro:Example.MAP",
                  "Bonus.yro:Next.MAP", "Other.mmx", "Match.MAP", "local.yrm", "Movies (5)",
                  "First.BIK", "Old.VQA", "Extra.VQA", "intro.VqA", "Saves (1)", "sample.sav", "(2-8)"]:
        if value not in report:
            raise AssertionError(f"{value} not found\n{report}")
    assert "Game modes (2)" in report and "local.yrm  Custom Map" in report, report
    assert report.index("FIRST.INI  Hello / AI allowed") < report.index("LAST.INI  Hello / Human players")
    assert "First.VQA" not in report and "Extra.BIK" not in report, report
    assert "Invisible" not in report and "FATAL" not in report and "MISSING" not in report
    for file in ("FIRST.MAP", "Match.MAP", "Bonus.yro:Example.MAP", "Bonus.yro:Next.MAP", "Other.mmx", "local.yrm"):
        assert "940 cells" in run("--check-map", file)
    assert report.count("Briefing /") == 1 and "FIRST.MAP  Campaign / Hello  Briefing / 退出" in report, report
    assert bundle.name not in report, report
    env["RA2_TEST_MAP_ZIP"] = str(bundle)
    env["RA2_TEST_MAP_BRIEFING"] = "退出"
    env["RA2_TEST_INSTALLED_CAMPAIGN"] = "ALT_2"
    assert "ToolTips OK" in run("--self-test", "--menu")
    del env["RA2_TEST_MAP_ZIP"]
    del env["RA2_TEST_MAP_BRIEFING"]
    del env["RA2_TEST_INSTALLED_CAMPAIGN"]
    assert before == {p.name: p.read_bytes() for p in root.iterdir()}

    # Resolve the outer filename before asking the ZIP reader for a member.
    # Distinct waypoints prove that exact matches open the intended archive.
    with TemporaryDirectory() as folder:
        maps = Path(folder) / "Карты"
        maps.mkdir()
        first = maps / "Été.ZiP"
        first.write_bytes(bundle.read_bytes())
        second = maps / "été.zip"
        folded = Path(folder) / "карты" / "ÉTÉ.zip"
        assert "(13,18) (22,20)" in run("--check-map", f"{folded}:水面 2.mpr")
        with ZipFile(second, "w", ZIP_DEFLATED) as output:
            output.writestr("水面 2.MpR", other)
        assert "(13,18) (22,20)" in run("--check-map", f"{first}:水面 2.mpr")
        assert "(13,18) (21,20)" in run("--check-map", f"{second}:水面 2.mpr")
        run("--check-map", f"{folded}:水面 2.mpr", expected=1)

    fields = root / "profile" / "ra2-decomp" / "maps"
    fields.mkdir(parents=True)
    for name in ("Distant.YRO", "Extra.MMX"):
        package = fields / name
        package.write_bytes(archive({package.stem + ".pkt": packet, "Example.map": data, "Next.map": data}))
    (fields / "Single.MPR").write_bytes(data)
    listed = fields / bundle.name
    listed.write_bytes(bundle.read_bytes())
    (fields / "broken.zip").write_bytes(b"unreadable")
    with ZipFile(fields / "empty.ZIP", "w") as output:
        output.writestr("notes.txt", "no maps")
    (root / "Both.mmx").write_bytes(archive({"Both.pkt": packet, "Example.map": data, "Next.map": data}))
    report = run("--list-content")
    assert "Maps (15)" in report and "Single.MPR" in report, report
    for entry in ("Models (4)", "BOX.VXL", "BOXTUR.VXL", "Plane.VXL", "Other.Vxl"):
        assert entry in report, report
    assert "BOXART.VXL" not in report.upper(), report
    assert "BOXBARL.VXL" not in report and "SPRITE.VXL" not in report.upper(), report
    assert "broken.zip" not in report and "empty.ZIP" not in report and f"{listed}:Bonus.YRO:" not in report, report
    for name in ("水面 2.MpR", "Bonus.YRO"):
        path = f"{listed}:{name}"
        assert f"{path}  {listed.name} / {name}" in report and "(13,18) (22,20)" in run("--check-map", path), report
    assert "(13,18) (21,20)" in run("--check-map", f"{listed}:Bonus.YRO:Next.MAP")
    for name in (fields / "Distant.YRO", fields / "Extra.MMX", Path("Both.mmx")):
        for member in ("Example.MAP", "Next.MAP"):
            path = f"{name}:{member}"
            assert path in report and "940 cells" in run("--check-map", path), report


if __name__ == "__main__":
    with TemporaryDirectory() as directory:
        check(Path(sys.argv[1]).resolve(), Path(directory))
