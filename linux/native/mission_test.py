#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Compare continuous play and two full game loads with a generated mission."""
import argparse
import os
import subprocess
import sys
from pathlib import Path
from tempfile import TemporaryDirectory

sys.dont_write_bytecode = True
from bootstrap_test import archive, fixtures as bootstrap, sprite  # noqa: E402
from landscape_test import make_data, terrain  # noqa: E402
from trial_sounds import sound_bank  # noqa: E402
from mission_art import field, shapes  # noqa: E402
from font_test import match_labels, strings  # noqa: E402

# The first event fires after three seconds and sets local variable 10.
# The second observes it and sets global variable 12.
mission = """[Basic]
Name=Signal test
NewINIFormat=4
Player=Home
MultiplayerOnly=no
[VariableNames]
10=Signal,0
[Triggers]
00000001=TeamA,<none>,Timer,0,1,1,1,0
00000002=TeamA,<none>,Receipt,0,1,1,1,0
[Tags]
00000003=0,Timer,00000001
00000004=0,Receipt,00000002
[Events]
00000001=1,47,0,3
00000002=1,36,0,10
[Actions]
00000001=1,56,0,10,0,0,0,0,A
00000002=1,28,0,12,0,0,0,0,A
[Units]
0=Home,Probe,256,19,20,128,Guard,None,0,-1,0,-1,1,0,0
1=Away,Probe,256,22,21,0,Guard,None,0,-1,0,-1,1,0,0
[Houses]
0=Home
1=Away
2=Neutral
3=Special
[Home]
Country=TeamA
Color=Red
Credits=150
[Away]
Country=TeamB
Color=Blue
Credits=100
[Neutral]
Country=Neutral
Color=Brown
[Special]
Country=Special
Color=Grey
"""

rules = """[MultiplayerDialogSettings]
Shroud=no
[General]
Sample=42
TeamDelays=180,180,180
AIHateDelays=100,100,100
MultiplayerAICM=100,100,100
AISlaveMinerNumber=0,0,0
HarvestersPerRefinery=1,1,1
AIExtraRefineries=0,0,0
AIVirtualPurifiers=0,0,0
FillEarliestTeamProbability=50,50,50
MinimumAIDefensiveTeams=0,0,0
MaximumAIDefensiveTeams=0,0,0
TotalAITeamCap=5,5,5
AlliedBaseDefenseCounts=0,0,0
SovietBaseDefenseCounts=0,0,0
ThirdBaseDefenseCounts=0,0,0
[AudioVisual]
GenericBeep=Signal
GenericClick=Click
ScoldSound=Deny
Construction=Construct
BuildingDieSound=Break
[ParticleSystems]
0=GasCloudSys
[GasCloudSys]
BehavesLike=Gas
[Tiberiums]
0=Ore
[Ore]
Value=40
Growth=0
Spread=0
[Easy]
FirePower=1.0
[Normal]
FirePower=1.0
[Difficult]
FirePower=1.0
[Clear]
Foot=100%
Wheel=100%
Track=100%
Buildable=yes
[VehicleTypes]
0=Probe
[Probe]
Name=Probe
Image=PROBE
Strength=120
Owner=TeamA,TeamB
Prerequisite=
Locomotor={4A582741-9839-11D1-B709-00A024DDAFD1}
SpeedType=Track
MovementZone=Normal
Speed=6
ROT=8
Sight=6
Cost=1000
Armor=light
Category=AFV
Primary=ProbeBeam
VoiceSelect=Signal
VoiceMove=Move
VoiceAttack=Target
DieSound=Break
[ProbeBeam]
Report=Pulse
Damage=16
ROF=24
Range=8
Speed=60
Projectile=TestBolt
Warhead=TestImpact
OmniFire=yes
[Warheads]
0=TestImpact
[TestImpact]
Verses=100%,100%,100%,100%,100%,100%,100%,100%,100%,100%,100%
Wall=no
Wood=no
[TestBolt]
Image=none
Inviso=yes
Arcing=no
AG=yes
AA=no
[Countries]
0=TeamA
1=TeamB
2=Neutral
3=Special
[Sides]
SideA=TeamA
SideB=TeamB
Civilian=Neutral
Special=Special
[TeamA]
Side=SideA
Color=Red
[TeamB]
Side=SideB
Color=Blue
[Neutral]
Side=Civilian
MultiplayPassive=yes
Color=Brown
[Special]
Side=Special
MultiplayPassive=yes
Color=Grey
[Colors]
Red=0,255,255
Blue=160,255,255
Brown=50,100,170
Grey=0,0,140
"""

art = """[General]
Sample=43
[PROBE]
Voxel=no
Facings=8
Remapable=yes
StartStandFrame=0
StandingFrames=1
StartWalkFrame=0
WalkFrames=1
"""


def raw_shape(width=8, height=6, count=1, color=67):
    return shapes(width, height, [bytes([color]) * (width * height)] * count)


def to_ini(text):
    return text.replace("\n", "\r\n").encode("ascii")


def register_animation(rules, name):
    # The engine enumerates keys in one [Animations] section. A second
    # section with another key 0 can mask the previous animation.
    before, section, tail = rules.partition("[Animations]\n")
    if not section:
        return rules + f"[Animations]\n0={name}\n"
    entries, start, rest = tail.partition("[")
    index = sum("=" in line for line in entries.splitlines())
    return f"{before}{section}{entries}{index}={name}\n{start}{rest}"


def fixtures(root, engine_sidebar=False):
    bootstrap(root)
    make_data(root)
    sound_bank(root)
    (root / "RA2MD.CSF").write_bytes(trial_text())
    (root / "TRIALZH.CSF").write_bytes(trial_text(chinese=True))
    meta, *_ = terrain()
    grid = field(root)
    (root / "rulesmd.ini").write_bytes(to_ini(rules))
    (root / "artmd.ini").write_bytes(to_ini(art))
    (root / "mission.map").write_bytes(to_ini(mission) + meta[meta.index(b"[Map]"):] + grid)
    ui = archive({"UIMD.INI": to_ini("[General]\nExample=yes\n")})
    (root / "sidec01.mix").write_bytes(ui)
    (root / "sidenc01.mix").write_bytes(ui)
    names = ("SIDEBTTN BKGDSM BKGDMD BKGDLG CREDITS TOP RADAR SIDE1 SIDE2 SIDE2B SIDE3 ADDON "
             "LSPACER LENDCAP BTTNBKGD RENDCAP DIPLOBTN OPTBTN POWERP GCLOCK2 SELL REPAIR R-DN R-UP "
             "OBSALLI OBSSOVI OBSYURI RANI OBSI USAI JAPI FRAI ARBI DARKEN DJBI GBRI GERI LATI RUSI YRII")
    side = {name + ".SHP": sprite() for name in names.split()}
    side.update({name + ".PAL": bytes(range(64)) * 12 for name in ("SIDEBAR", "UIBKGD", "OBSERVER", "YRII")})
    side.update({f"BUTTON{n:02}.SHP": sprite() for n in range(25)})
    side.update({f"TAB{n:02}.SHP": sprite() for n in range(4)})
    if engine_sidebar:
        from trial_sidebar import controls
        controls(side)
    (root / "sidec01md.mix").write_bytes(archive(side))
    common = {name: raw_shape() for name in ("BUILDNGZ.SHA", "WRENCH.SHP", "POWEROFF.SHP")}
    (root / "conqmd.mix").write_bytes(archive(common))


def check(exe, game, root):
    fixtures(root)

    def run(command, expected, program=exe):
        env = dict(os.environ, RA2_TEST_CHOICES="1") if command == ["--mission"] else None
        result = subprocess.run([program, *command], cwd=root, env=env, capture_output=True, text=True, timeout=65)
        text = result.stdout + result.stderr
        if result.returncode or expected not in text or "Sanitizer" in text or "runtime error:" in text:
            raise AssertionError(f"{command} returned {result.returncode}, expected {expected}\n{text}")

        return [line for line in result.stdout.splitlines() if line.startswith("tick ")]

    (root / "mapselmd.ini").write_bytes(to_ini("""[SideA]
1=First
2=Second
[First]
Scenario=MISSION.MAP
MapVQ=Start
0=Missing
1=Second
[Second]
Scenario=NEXT.MAP
"""))
    frames = run(["--mission"], "Rejected missing campaign destinations")
    (root / "mapselmd.ini").unlink()
    saved = root / "turn.sav"
    data = saved.read_bytes()
    run(["--check-save", "mission.sav"], "matches the current Linux save version", game)
    run(["--check-save", "turn.sav"], "Moving vehicle", game)
    restored = run(["--resume-mission"], "Main_Loop and Load_Game OK")
    assert saved.read_bytes() == data, "loading modified the save"
    assert len(restored) == 265 and len(frames) == 1 + 2 * len(restored)
    assert frames[0].startswith("tick 35 ")
    for normal, same_process, fresh_process in zip(frames[1:], frames[266:], restored):
        if normal != same_process or normal != fresh_process:
            raise AssertionError(f"Mission diverged after save at 35\n{normal}\n{same_process}\n{fresh_process}")
    menu_save, = root.glob("SAVE*.SAV")
    menu_save.rename(root / "menu.sav")
    run(["--check-save", "menu.sav"], "霜桥突围", game)
    menu_restore = run(["--resume-menu-save"], "Main_Loop and Load_Game OK")
    if menu_restore != restored[76 - 35:]:
        raise AssertionError("save from pause dialog does not match continuous play")
    (root / "MOUSE.SHA").unlink()
    if run(["--resume-mission"], "Main_Loop and Load_Game OK") != restored:
        raise AssertionError("reloading without cursor art changed simulation results")
    print("265 frames match continuous play after in-process and fresh-process Load_Game, including without cursor art")

    for name, data, message in [
        ("rulesmd.ini", to_ini(rules.replace("TeamDelays=", "Missing=")), "TeamDelays"),
        ("sidec01md.mix", archive({"sample": b"no shapes"}), "incomplete sidebar"),
        ("OPTBTN.SHP", b"", "OPTBTN.SHP"),
        ("BUILDNGZ.SHA", b"short", "BUILDNGZ.SHA"),
        ("TemperatMD.ini", b"[General]\nClearTile=77\n", "ClearTile"),
    ]:
        path = root / name
        original = path.read_bytes() if path.exists() else None
        path.write_bytes(data)
        run(["--reject-mission"], message)
        if original is None:
            path.unlink()
        else:
            path.write_bytes(original)


def trial_text(chinese=False, extra=None):
    # OwnerDraw::Show_Dialog uses the dialog template for static labels. The
    # command handlers still ask StringTable for messages at run time.
    labels = {
        **match_labels,
        # Reused training engines keep missing strings until the table is unloaded.
        # Supply both player slots on the practice board, including its loading screen.
        "GUI:LoadingEx": "正在加载" if chinese else "Loading",
        "GUI:SkirmishGame": "遭遇战" if chinese else "Skirmish",
        "Name:Americans": "美国" if chinese else "United States",
        "Name:Alliance": "韩国" if chinese else "Korea",
        "Name:Para": "伞兵" if chinese else "Paratroopers",
        "Name:BEAGLE": "黑鹰战机" if chinese else "Black Eagle",
        "LoadBrief:USA": "地面演练，红方" if chinese else "Ground exercise, red team",
        "LoadBrief:Korea": "地面演练，蓝方" if chinese else "Ground exercise, blue team",
        "Name:Watch": "哨塔" if chinese else "Sentry",
        "Name:Revenue": "收入站" if chinese else "Revenue office",
        "Name:Clinic": "救护站" if chinese else "Clinic",
        "Name:Garage": "维修站" if chinese else "Garage",
        "Name:RepairHut": "桥头维修屋" if chinese else "Bridge repair hut",
        "TXT_DEPLOY_OBJECT": "Deploy or unload",
        "TXT_DEPLOY_OBJECT_DESC": "Deploy a selected base vehicle, unload a hovercraft or evacuate a building.",
        "MSG:AttackMoveUnsupported": "This unit cannot attack while moving.",
        "MSG:Critical": "Critical",
        "MSG:Elite": "Elite",
        "MSG:Healthy": "Healthy",
        "MSG:HeavilyDamaged": "Damaged",
        "MSG:LittleExperience": "Rookie",
        "MSG:Mixed": "Mixed",
        "MSG:NavEmpty": "Select units first.",
        "MSG:NoUnitsSel": "No units in group %s",
        "MSG:NothingSelected": "No units selected.",
        "MSG:SelAcrossMap": "Selected across the map.",
        "MSG:SelAcrossScreen": "Selected on this screen.",
        "MSG:UnitsWorth": "%d selected (%s), value $%d",
        "MSG:Veteran": "Veteran",
        "MSG:PlanningModeIntro1Key": "Click the map to plot a route. Release the key to move.",
        "MSG:PlanningModeIntro1Button": "Click the map to plot a route.",
        "MSG:PlanningModeIntro3": "The selected units will follow the route.",
        "MSG:PlanningModeLoopHelp": "Click an earlier stop to repeat a route.",
        "MSG:PlanningModeDeleteHelp": "Delete removes the selected stop.",
        "MSG:PlanningModeNoDeploy": "Cannot deploy while planning a route.",
        "MSG:PlanningModeNoStop": "Cannot stop while planning a route.",
        "MSG:PlanningModeNoScatter": "Cannot scatter while planning a route.",
        "MSG:PlanningModeNoGuardArea": "Cannot guard while planning a route.",
        "MSG:PlanningModeNoAircraft": "Aircraft cannot use this route.",
        "MSG:PlanningModeNoBuildings": "Buildings cannot follow a route.",
        "MSG:PlanningModeNoUnknowns": "Cannot plan a route for this selection.",
        "MSG:PlanningModeHeteroSel": "Select units of the same kind to plan a route.",
        "MSG:PlanningModeInvalidNodeX": "Cannot place a stop here.",
        "Tip:ScrollUp": "Scroll up", "Tip:ScrollDown": "Scroll down", "Tip:Disabled": "Unavailable",
        "Tip:Tab1": "Buildings", "Tip:Tab2": "Defenses", "Tip:Tab3": "Infantry", "Tip:Tab4": "Vehicles",
        "Tip:BriefingButton": "Briefing", "Tip:DiplomacyButton": "Alliances", "Tip:OptionsButton": "Options",
        "Tip:HomeBase": "Your base (Home)", "Tip:NextBase": "Next base (Tab)",
        "Tip:PauseGame": "Pause", "Tip:ResumeGame": "Resume", "Tip:ExitGame": "Exit",
        "Tip:NextMission": "Next mission", "Tip:ReplayFinished": "Replay finished",
        "TXT_POWER_DRAIN": "Power %d / used %d",
        "TXT_LOW_POWER": "Low power", "MSG:BlackoutTimer": "Power outage",
        "TXT_POWER_DRAIN2": "Power %d / used %d", "TXT_PRIMARY": "Primary", "TXT_PRI": "Main",
        "TXT_READY": "Ready", "TXT_CHARGING": "Charging", "TXT_HOLD": "On hold",
        "TXT_MONEY_FORMAT_1": "$%d", "TXT_MONEY_FORMAT_2": "%s $%d",
        "TXT_REPAIR_MODE": "Repair", "TXT_SELL_MODE": "Sell", "TXT_SHADOW": "Unexplored",
        "TXT_PLAYER_CHANGED_SPEED": "%s changed the game speed",
        "TXT_HAS_ALLIED": "%s agrees to ally with %s", "TXT_AT_WAR": "%s is at war with %s",
        "TXT_BEACON_HELP1": "Click a beacon and press Enter to label it.",
        "TXT_BEACON_HELP2": "Delete removes the selected beacon.",
        "TXT_BEACON_MESSAGE": "Beacon",
        "TXT_SURRENDER": "Surrender this game?",
        "TXT_SCENARIO_WON": "Mission complete", "TXT_SCENARIO_LOST": "Mission failed",
        "TXT_FROM": "%s: ",
        "HELLO": "Scout trial", "GUI:Leave": "Exit trial", "GUI:Restart": "Restart trial",
        "GUI:SaveMissionMenu": "Save mission", "GUI:LoadMissionMenu": "Load mission",
        "GUI:DeleteMissionMenu": "Delete save", "TXT_OK": "OK", "TXT_YES": "Yes", "TXT_NO": "No",
        "TXT_EMPTY_SLOT": "Empty slot", "TXT_SAVING_GAME": "Saving", "TXT_LOADING": "Loading",
        "TXT_GAME_WAS_SAVED": "Mission saved", "TXT_CONFIRM_SAVE": "Replace this save?",
        "TXT_DELETE_FILE_QUERY": "Delete this save?", "TXT_DISKFULL": "No space left",
        "TXT_ERROR_LOADING_GAME": "Load failed", "TXT_ERROR_SAVING_GAME": "Save failed",
        "TXT_UNABLE_READ_SCENARIO": "Could not read the mission files.",
        "TXT_MUSTENTER_DESCRIPTION": "Enter a save name", "TXT_CANCEL": "Cancel",
        "TXT_SLOWEST": "Slowest", "TXT_SLOWER": "Slower", "TXT_SLOW": "Slow",
        "TXT_MEDIUM": "Medium", "TXT_FAST": "Fast", "TXT_FASTER": "Faster", "TXT_FASTEST": "Fastest",
        "TXT_LOW": "Low", "TXT_HIGH": "High",
        "TXT_INSERT_CD_DIALOG": "Insert the game disc to load this mission.",
    }
    if chinese:
        # Keep game identifiers and multiplayer player names unchanged.
        labels.update({
            "TXT_DEPLOY_OBJECT": "展开或卸载",
            "TXT_DEPLOY_OBJECT_DESC": "展开基地车、卸载气垫船或从建筑中撤出部队。",
            "MSG:AttackMoveUnsupported": "此单位无法在移动时攻击。",
            "MSG:Critical": "濒危",
            "MSG:Elite": "精英",
            "MSG:Healthy": "良好",
            "MSG:HeavilyDamaged": "受损",
            "MSG:LittleExperience": "新兵",
            "MSG:Mixed": "混合",
            "MSG:NavEmpty": "请先选择部队。",
            "MSG:NoUnitsSel": "没有符合条件的单位（%s）",
            "MSG:NothingSelected": "未选中部队。",
            "MSG:SelAcrossMap": "已选择全图的同类部队。",
            "MSG:SelAcrossScreen": "已选择屏幕内的同类部队。",
            "MSG:UnitsWorth": "选中 %d 个单位（%s），价值 $%d",
            "MSG:Veteran": "老兵",
            "MSG:PlanningModeIntro1Key": "依次点击地图设置路线，松开按键后出发。",
            "MSG:PlanningModeIntro1Button": "依次点击地图设置路线。",
            "MSG:PlanningModeIntro3": "选中的部队将按路线前进。",
            "MSG:PlanningModeLoopHelp": "点击之前的路点，循环行进。",
            "MSG:PlanningModeDeleteHelp": "按 Delete 删除选中的路点。",
            "MSG:PlanningModeNoDeploy": "规划路线时无法展开。",
            "MSG:PlanningModeNoStop": "规划路线时不能下达停止命令。",
            "MSG:PlanningModeNoScatter": "规划路线时无法分散。",
            "MSG:PlanningModeNoGuardArea": "规划路线时无法警戒。",
            "MSG:PlanningModeNoAircraft": "飞机无法使用这条路线。",
            "MSG:PlanningModeNoBuildings": "建筑无法按路线移动。",
            "MSG:PlanningModeNoUnknowns": "无法为当前选择规划路线。",
            "MSG:PlanningModeHeteroSel": "请选择同类单位再规划路线。",
            "MSG:PlanningModeInvalidNodeX": "这里无法设置路点。",
            "Tip:ScrollUp": "向上滚动", "Tip:ScrollDown": "向下滚动", "Tip:Disabled": "暂不可用",
            "Tip:Tab1": "建筑", "Tip:Tab2": "防御", "Tip:Tab3": "步兵", "Tip:Tab4": "车辆",
            "Tip:BriefingButton": "简报", "Tip:DiplomacyButton": "结盟", "Tip:OptionsButton": "选项",
            "Tip:HomeBase": "本方基地 (Home)", "Tip:NextBase": "下一基地 (Tab)",
            "Tip:PauseGame": "暂停", "Tip:ResumeGame": "继续", "Tip:ExitGame": "退出",
            "Tip:NextMission": "下一关", "Tip:ReplayFinished": "回放结束",
            "TXT_POWER_DRAIN": "发电 %d / 用电 %d",
            "TXT_LOW_POWER": "电力不足", "MSG:BlackoutTimer": "停电剩余",
            "TXT_POWER_DRAIN2": "发电 %d / 用电 %d", "TXT_PRIMARY": "主工厂", "TXT_PRI": "主厂",
            "TXT_READY": "就绪", "TXT_CHARGING": "充能中", "TXT_HOLD": "暂停",
            "TXT_MONEY_FORMAT_2": "%s $%d", "TXT_REPAIR_MODE": "维修", "TXT_SELL_MODE": "出售",
            "TXT_SHADOW": "尚未探索", "TXT_SURRENDER": "要投降吗？",
            "TXT_SCENARIO_WON": "任务完成", "TXT_SCENARIO_LOST": "任务失败",
            "TXT_VICTORIOUS": "胜利", "TXT_LOST": "战败",
            "TXT_PLAYER_CHANGED_SPEED": "%s 调整了游戏速度",
            "TXT_HAS_ALLIED": "%s 同意与 %s 结盟", "TXT_AT_WAR": "%s 与 %s 开战",
            "TXT_PLAYER_DEFEATED": "%s 已战败", "TXT_LEFT_GAME": "%s 离开了游戏",
            "TXT_CONNECTION_LOST": "与 %s 的连接中断",
        })
    if extra:
        labels.update(extra)
    return strings([(key.encode("ascii"), text, None) for key, text in labels.items()])


def briefings(root, *entries, messages=None):
    # Read_Scenario and Restate_Mission both use MISSIONMD.INI. Keep the CSF
    # IDs constant across languages so a save can be resumed in either one.
    ini, english, chinese = [], {}, {}
    for key, texts in (messages or {}).items():
        english[key], chinese[key] = texts
    for name, en, zh in entries:
        key = "TRIAL:" + name
        ini.append(f"[{name}.MAP]\nBriefing={key}\n")
        english[key] = en
        chinese[key] = zh
    (root / "MISSIONMD.INI").write_bytes(to_ini("".join(ini)))
    (root / "RA2MD.CSF").write_bytes(trial_text(extra=english))
    (root / "TRIALZH.CSF").write_bytes(trial_text(chinese=True, extra=chinese))


def interactive(root):
    import trial_record
    import trial_saves
    parser = argparse.ArgumentParser(
        prog="linux/toolchain/run.sh --mission-test",
        description="Play a trial with generated data and the original game loop.",
        epilog="Offline: F5/F9 for temporary saves, F6/F10 for disk saves, F7/F8 for named saves. F12 exits.")
    parser.add_argument("exe", type=Path, help=argparse.SUPPRESS)
    parser.add_argument("--library-path", type=Path, help=argparse.SUPPRESS)
    parser.add_argument("--game-dir", type=Path, help="resolve the battlefield file in this directory")
    parser.add_argument("--art-config", type=Path, metavar="INI",
                        help="select local art for this run, using images and models in --game-dir")
    parser.add_argument("--self-test", action="store_true", help="play automatically and check the result")
    parser.add_argument("--resolution", choices=trial_record.RESOLUTIONS, metavar="WxH",
                        help="match resolution, e.g. 1280x720 (default 800x600)")
    parser.add_argument("--language", choices=("zh", "en"), help="select Chinese or English")
    parser.add_argument("--resume", action="store_true", help="load the F6 save for this trial or LAN seat")
    saves = parser.add_mutually_exclusive_group()
    saves.add_argument("--list-network-saves", action="store_true", help="list local network F6 saves and seat IDs")
    saves.add_argument("--load-network-save", metavar="ID", help="restore this network seat with its saved rules")
    saves.add_argument("--list-saves", action="store_true", help="list offline saves with their IDs")
    saves.add_argument("--load-save", metavar="ID", help="restore settings and load a listed save")
    role = parser.add_mutually_exclusive_group()
    role.add_argument("--host", action="store_true", help="start a red vs. blue match")
    role.add_argument("--join", action="store_true", help="join a match as blue")
    parser.add_argument("--player-name", metavar="NAME",
                        help="optional LAN chat and results name (1-19 UTF-8 bytes, not saved)")
    parser.add_argument("--use-host-rules", action="store_true",
                        help="join a UDP base battle with the host's rules, keeping your local map and seat")
    role.add_argument("--engine-skirmish", action="store_true",
                      help="set sides, colors and opponents for a generated map or --battlefield in the engine dialog")
    role.add_argument("--skirmish", action="store_true", help="play against the computer")
    role.add_argument("--example", choices=trial_record.EXAMPLES, help="play a mission included with the Linux port")
    role.add_argument("--scenario", nargs="?", const="", metavar="FILE",
                      help="play an editable scenario, or the built-in example if FILE is omitted")
    role.add_argument("--export-scenario", type=Path, metavar="FILE",
                      help="write an editable .map file, optionally referencing --battlefield in the same directory")
    role.add_argument("--campaign", nargs="?", const="", metavar="FILE",
                      help="play a .campaign file, or the built-in two-mission campaign")
    role.add_argument("--sample-campaign", action="store_true", help="play the editable three-mission example")
    role.add_argument("--export-campaign", type=Path, metavar="DIR",
                      help="write a three-mission example in a new directory")
    role.add_argument("--export-map", type=Path, metavar="FILE", help="generate a new multiplayer battlefield")
    parser.add_argument("--seed", type=int, help="map generation seed, 0 to 65535")
    sizes = ("small", "medium", "large", "huge")
    parser.add_argument("--map-size", choices=sizes, help="random map size, default small")
    parser.add_argument("--ore-density", type=int, metavar="N", help="random map ore setting, 0 to 100 (default 40)")
    parser.add_argument("--seed-file", type=Path, metavar="FILE.sed", help="generate a map from compatible .SED settings")
    parser.add_argument("--save-seed", type=Path, metavar="FILE.sed", help="save the successful generator settings")
    water = parser.add_mutually_exclusive_group()
    water.add_argument("--lake", dest="map_water", action="store_const", const="lake",
                       help="generate a lake and beaches with --export-map")
    water.add_argument("--islands", dest="map_water", action="store_const", const="islands",
                       help="generate a separate island per player with --export-map")
    role.add_argument("--naval", action="store_true", help="launch patrol boats and carry infantry and vehicles ashore")
    role.add_argument("--flight", action="store_true", help="fly a scout, attack targets and build a landing pad")
    role.add_argument("--production", action="store_true", help="build a base, train units and mine ore")
    parser.add_argument("--base-battle", action="store_true", help="deploy, build and fight computer opponents or LAN peers")
    parser.add_argument("--crates", action="store_true", help="place bonus crates on land and water in a base battle")
    parser.add_argument("--redeploy", action="store_true", help="allow construction yards to pack up and move")
    parser.add_argument("--build-off-ally", action="store_true", help="allow building near an allied construction yard")
    parser.add_argument("--destroy-all", action="store_true", help="eliminate remaining forces after destroying a base")
    parser.add_argument("--naval-support", action="store_true",
                        help="enable ships in base battles and ferry crossings on suitable fields for 2 to 8 players")
    parser.add_argument("--river", action="store_true",
                        help="two-player base battle on Alder Crossing, with a scout, engineers and repair huts")
    parser.add_argument("--strait", action="store_true",
                        help="play across a built-in strait against the computer or one UDP/serial peer")
    parser.add_argument("--air-support", action="store_true", help="enable aircraft in a base battle")
    parser.add_argument("--defenses", action="store_true", help="build powered sentries in their own defense queue")
    parser.add_argument("--shields", action="store_true", help="enable rechargeable building shields in production or base battles")
    parser.add_argument("--engineers", action="store_true", help="train engineers to repair and capture buildings in production or base battles")
    parser.add_argument("--tech-sites", action="store_true",
                        help="use capturable sites from --battlefield with --base-battle and --engineers")
    parser.add_argument("--engine-sidebar", action="store_true", help="use the engine's production tabs and building cursor")
    sight = parser.add_mutually_exclusive_group()
    sight.add_argument("--shroud", action="store_true", help="explore a hidden map in a base battle")
    sight.add_argument("--fog", action="store_true", help="also dim explored areas outside current sight")
    parser.add_argument("--credits", type=int, choices=trial_record.CREDITS,
                        help="starting credits per player (default 10000, each computer gets double)")
    parser.add_argument("--starting-units", type=int, choices=trial_record.STARTING_UNITS,
                        help="base battle starting force budget in average unit costs (default 0)")
    parser.add_argument("--difficulty", choices=trial_record.DIFFICULTY,
                        help="difficulty for an offline mission or a base battle with computer opponents")
    parser.add_argument("--ai-levels", nargs="+", choices=trial_record.AI_LEVELS, metavar="LEVEL",
                        help="one level per computer in seat order: default (use --difficulty), easy, normal or hard")
    parser.add_argument("--side", choices=("red", "blue"),
                        help="your side in an offline skirmish or base battle (default red)")
    parser.add_argument("--teams", type=int, nargs="+", choices=range(5), metavar="T",
                        help="one team per seat for 3 to 8 bases (0 independent, teams 1 through 4)")
    parser.add_argument("--players", type=int, choices=range(2, 9), help="total players in a base battle, including all computers")
    parser.add_argument("--computers", type=int, choices=range(7),
                        help="computer seats at the end of a LAN base battle (at least two human seats)")
    parser.add_argument("--seat", type=int, choices=range(1, 9), help="LAN seat, 1 hosts and 2-8 join")
    connection = parser.add_mutually_exclusive_group()
    connection.add_argument("--port", type=int, help="UDP port for a LAN match (default 43317)")
    connection.add_argument("--serial", type=str.upper, choices=("COM1", "COM2", "COM3", "COM4"),
                            help="two players over a direct cable, e.g. RA2_COM1=/dev/ttyUSB0 and --serial COM1")
    parser.add_argument("--battlefield", metavar="FILE", help="use map heights, terrain properties, deposits and player starts")
    parser.add_argument("--starts", nargs="+", type=int, metavar="N",
                        help="one start per player in seat order, or one starting point for --export-scenario")
    trial_record.options(parser)
    args = parser.parse_args(sys.argv[2:])
    if args.player_name is not None and (
            not (args.host or args.join or args.load_network_save) or args.replay_file
            or args.list_saves or args.list_network_saves or args.load_save):
        parser.error("--player-name needs a live LAN or cable game")
    args.shield_ai = False
    args.formation = None
    args.dialog_field = None
    if args.art_config is not None:
        if args.list_saves or args.list_network_saves or args.export_map or args.export_campaign or args.export_scenario:
            parser.error("--art-config requires an interactive match or a replay")
        try:
            ini = args.art_config.absolute()
            if (ini.suffix.casefold() != ".ini" or not ini.is_file() or
                    not 0 < ini.stat().st_size <= 65536):
                parser.error("--art-config requires a local INI file up to 64 KiB")
        except OSError as error:
            parser.error(str(error))
    if args.engine_skirmish and any((args.base_battle, args.replay_file, args.load_network_save, args.list_network_saves,
                                    args.load_save, args.list_saves, args.resume, args.seat, args.computers, args.port,
                                    args.serial, args.ai_levels, args.credits, args.starting_units is not None, args.difficulty,
                                    args.side, args.teams, args.battlefield == "", args.starts, args.naval_support,
                                    args.redeploy, args.build_off_ally, args.destroy_all, args.crates, args.strait)):
        parser.error("--engine-skirmish uses the dialog's map, seats and starting rules for a new offline game")
    if args.load_network_save is not None and (args.players is not None or args.computers is not None):
        parser.error("--load-network-save already supplies player and computer counts")
    for key in ("map_size", "ore_density", "seed_file", "save_seed"):
        if getattr(args, key) is not None and args.export_map is None:
            parser.error(f"--{key.replace('_', '-')} requires --export-map")
    if args.seed_file is not None and any(value is not None for value in (
            args.players, args.seed, args.map_water, args.map_size, args.ore_density)):
        parser.error("--seed-file already specifies players, seed, terrain, map size and ore density")
    if args.ore_density is not None and not 0 <= args.ore_density <= 100:
        parser.error("--ore-density must be between 0 and 100")
    if args.players is None:
        args.players = 8 if args.engine_skirmish else 2
    if args.computers is None:
        args.computers = 0
    requested_river = args.river
    if requested_river:
        if (args.players != 2 or args.computers or args.battlefield is not None or args.strait or
                args.engine_skirmish or args.list_saves or args.list_network_saves):
            parser.error("--river uses the built-in two-player river map")
        if not (args.replay_file or args.load_save or args.load_network_save or args.use_host_rules):
            args.base_battle = args.engineers = args.tech_sites = True
            if args.starting_units is None:
                args.starting_units = 1
    if args.strait:
        if not args.base_battle or args.players != 2 or args.computers or args.battlefield is not None:
            parser.error("--strait requires a two-player --base-battle on the built-in map without --computers")
        args.naval_support = True
    if args.use_host_rules and (not args.join or args.load_save or args.list_saves):
        parser.error("--use-host-rules requires --join for a UDP base battle")
    if args.map_water and args.export_map is None:
        parser.error(f"--{args.map_water} requires --export-map")
    if args.seed is not None and args.export_map is None:
        parser.error("--seed requires --export-map")
    if args.export_map and (args.load_save or args.list_saves or args.load_network_save or args.list_network_saves):
        parser.error("--export-map cannot be used with saves")
    if args.example:
        args.scenario = ""
    saved_name = None
    try:
        if args.list_network_saves or args.load_network_save is not None:
            import network_saves
            if args.list_network_saves:
                network_saves.list_saves()
                return 0
            network_saves.restore(args)
        if args.list_saves:
            trial_saves.list_saves()
            return 0
        if args.load_save is not None:
            saved_name = trial_saves.restore(args)
    except trial_saves.ERRORS as error:
        parser.error(str(error))
    if args.serial and not ((args.host or args.join) and args.players == 2 and not args.computers):
        parser.error("--serial needs --host or --join, two players and no computers")
    runner = [args.exe.resolve(strict=True)]
    if args.library_path:
        lib = args.library_path.resolve(strict=True)
        runner[:0] = [lib / "ld-linux.so.2", "--inhibit-rpath", "", "--library-path", lib]
    if args.player_name is not None:
        # Use the menu's UTF-8 and chat separator checks before waiting for peers.
        if subprocess.run([*runner, "--check-player-name", args.player_name]).returncode:
            parser.error("--player-name needs 1-19 visible UTF-8 bytes. Avoid outer spaces, colons, commas and brackets")
    if args.use_host_rules:
        from lan_rules import request
        if requested_river:
            # The local map choice stays on this computer. Only the game
            # settings are exchanged with the host.
            args.battlefield = "RIVER.MAP"
        try:
            code = request(args, runner, root)
        except ValueError as error:
            parser.error(str(error))
        if code:
            return code
        if requested_river:
            if not args.tech_sites or args.players != 2:
                parser.error("--river needs a two-player host with neutral sites")
            args.river = True
            args.battlefield = None
    from skirmish_map import MapReader
    maps = MapReader(runner, args.game_dir or Path())
    if args.export_map is not None:
        if any((args.resume, args.self_test, args.record_file, args.replay_file, args.base_battle,
                args.battlefield, args.starts, args.side, args.difficulty, args.ai_levels, args.credits, args.starting_units is not None, args.shroud,
                args.redeploy, args.build_off_ally, args.destroy_all, args.crates, args.fog, args.shields,
                args.defenses, args.engineers, args.tech_sites,
                args.engine_sidebar, args.air_support, args.naval_support, args.port is not None,
                args.serial, args.teams, args.seat is not None, args.computers)):
            parser.error("--export-map only writes a new battlefield")
        try:
            from random_map import export
            directory = args.game_dir or Path()
            if args.seed_file is not None:
                import map_seed
                settings = map_seed.load(directory / args.seed_file)
                players, seed, water, size, ore = settings
            else:
                players, seed, water = args.players, args.seed, args.map_water
                size = sizes.index(args.map_size or "small")
                ore = args.ore_density if args.ore_density is not None else 40
            export(root, runner, directory / args.export_map, players, seed, water, size=size, ore=ore,
                   save_seed=directory / args.save_seed if args.save_seed is not None else None)
        except (OSError, ValueError, subprocess.TimeoutExpired) as error:
            parser.error(str(error))
        return 0
    if args.export_scenario is not None or args.export_campaign is not None:
        option = "--export-campaign" if args.export_campaign is not None else "--export-scenario"
        if any((args.resume, args.self_test, args.record_file, args.replay_file, args.base_battle,
                args.starts and not args.battlefield, args.battlefield and args.export_campaign,
                args.side, args.difficulty, args.ai_levels, args.credits, args.starting_units is not None,
                args.shroud, args.redeploy, args.build_off_ally, args.destroy_all, args.crates,
                args.fog, args.shields, args.defenses, args.engineers, args.tech_sites, args.engine_sidebar,
                args.air_support, args.naval_support,
                args.port is not None, args.players != 2, args.teams, args.seat is not None, args.resolution)):
            parser.error(f"{option} only writes a new file or directory")
        output = (args.game_dir or Path()) / (args.export_campaign or args.export_scenario)
        try:
            if args.export_campaign is not None:
                from campaign_files import export
                output = export(root, output)
                print(f"ra2: wrote example campaign to {output}")
            else:
                from trial_scenario import prepare
                if args.starts and len(args.starts) != 1:
                    parser.error("--export-scenario takes one starting point")
                reference = str((args.game_dir or Path()) / args.battlefield) if args.battlefield else None
                prepare(root, output=output, command=maps, reference=reference,
                        start=args.starts[0] if args.starts else 1)
                print(f"ra2: wrote example scenario to {output}")
        except (OSError, ValueError) as error:
            parser.error(str(error))
        return 0
    if args.engine_skirmish:
        from engine_skirmish import choose
        try:
            if args.game_dir and not args.game_dir.is_dir():
                parser.error(f"game directory not found: {args.game_dir}")
            if args.tech_sites and not (args.battlefield and args.engineers):
                parser.error("--tech-sites needs --battlefield and --engineers")
            if not choose(root, runner, args, maps):
                return 0
        except (ValueError, OSError, subprocess.TimeoutExpired) as error:
            parser.error(str(error))
    if args.scenario is not None and args.base_battle:
        parser.error("--scenario is a single-player mission")
    if args.defenses and not (args.base_battle or args.production):
        parser.error("--defenses requires --production or --base-battle")
    if args.shields and not (args.base_battle or args.production):
        parser.error("--shields requires --production or --base-battle")
    if args.engineers and not (args.production or args.base_battle):
        parser.error("--engineers requires --production or --base-battle")
    if args.crates and not args.base_battle:
        parser.error("--crates requires --base-battle")
    if (args.redeploy or args.destroy_all) and not args.base_battle:
        parser.error("--redeploy and --destroy-all require --base-battle")
    if args.build_off_ally and not args.base_battle:
        parser.error("--build-off-ally requires --base-battle")
    if args.naval_support and not args.base_battle:
        parser.error("--naval-support requires --base-battle")
    if args.air_support and not args.base_battle:
        parser.error("--air-support requires --base-battle")
    if args.base_battle and (args.skirmish or args.production or args.flight or args.naval):
        parser.error("--base-battle cannot be combined with --skirmish, --production, --flight or --naval")
    if trial_record.campaign_type(args) and args.base_battle:
        parser.error("--campaign cannot be combined with --base-battle")
    # Only new offline battles get the new computer response. Loading an
    # older save or recording must preserve its original decisions.
    if not (args.host or args.join or args.load_save or args.load_network_save or args.replay_file):
        args.shield_ai = args.base_battle and args.shields
    try:
        recording = trial_record.TrialRecording(args, root)
        if requested_river and not args.river:
            raise ValueError("the selected save or replay does not use the river map")
        if args.river:
            import bridge_sample
            args.battlefield = bridge_sample.locate(root)
            if args.game_dir is None and not args.art_config and not any(
                    p.name.casefold() == "trialart.ini" for p in Path.cwd().iterdir()):
                args.game_dir = bridge_sample.artwork(root)
                maps = MapReader(runner, args.game_dir)
        if args.example:
            # The unpacked bundle keeps examples next to its top-level launcher.
            linux = Path(__file__).resolve().parents[1]
            samples = linux / "examples"
            if not samples.is_dir():
                samples = linux.parent / "examples"
            mission = samples / (args.example + ".map")
            if not mission.is_file():
                raise ValueError(f"missing example mission: {mission}")
            args.scenario = str(mission)
    except (ValueError, OSError) as error:
        parser.error(str(error))
    custom_campaign = args.sample_campaign or bool(args.campaign)
    is_campaign = args.sample_campaign or args.campaign is not None
    # The workshops share the production loop and controls. Save names
    # and replay metadata retain their own mode and exact rule set.
    if args.engine_sidebar and not (args.production or args.base_battle or args.flight or args.naval):
        parser.error("--engine-sidebar requires --production, --flight, --naval or --base-battle")
    factory = args.production or args.flight or args.naval or args.scenario is not None or custom_campaign
    network = args.host or args.join
    if args.tech_sites and not (args.base_battle and args.battlefield and args.engineers):
        parser.error("--tech-sites requires --base-battle, --battlefield and --engineers")
    if (args.shroud or args.fog) and not args.base_battle:
        parser.error("--shroud and --fog require --base-battle")
    if args.credits is not None and not args.base_battle:
        parser.error("--credits requires --base-battle")
    if args.starting_units is not None and not args.base_battle:
        parser.error("--starting-units requires --base-battle")
    if args.computers and not (network and args.base_battle):
        parser.error("--computers requires --base-battle and --host or --join")
    humans = args.players - args.computers
    if humans < 2:
        parser.error("--computers must leave at least two human players")
    if args.ai_levels is not None:
        count = args.computers if network else args.players - 1
        if not args.base_battle or not count:
            parser.error("--ai-levels requires --base-battle with computer players")
        if len(args.ai_levels) != count:
            parser.error(f"--ai-levels needs one level per computer in seat order ({count})")
    if args.difficulty and (args.skirmish or (network and not args.computers)):
        parser.error("--difficulty requires an offline mission or a base battle with computer players")
    if args.side and (network or not (args.skirmish or args.base_battle)):
        parser.error("--side requires an offline skirmish or base battle")
    if args.resume and args.self_test and not (network or args.load_save):
        parser.error("--resume needs an offline interactive trial or a network match")
    if args.players > 2 and not args.base_battle:
        parser.error("--players requires --base-battle")
    if args.teams is not None and not args.formation:
        if not args.base_battle or args.players < 3:
            parser.error("--teams requires --base-battle and --players 3 to 8")
        if not trial_record.valid_teams(args.teams, args.players):
            parser.error("--teams needs one number per seat with at least two allies and an opponent")
    if args.seat is not None:
        if not network or not args.base_battle:
            parser.error("--seat requires --base-battle with --host or --join")
        if args.host and args.seat not in (1, None):
            parser.error("the LAN host occupies seat 1")
        if args.join and not 2 <= (args.seat or 2) <= humans:
            parser.error(f"choose a joining seat numbered 2 to {humans}")
    seat = args.seat or (2 if args.join else 1)
    if args.port is not None and (not network or not 1024 <= args.port <= 65535):
        parser.error("--port requires --host or --join and a number from 1024 to 65535")
    if args.battlefield is not None and (not args.battlefield or not (network or args.skirmish or args.base_battle)):
        parser.error("--battlefield needs a file and --skirmish, --base-battle, --host or --join")
    if args.starts and not args.battlefield:
        parser.error("--starts requires --battlefield")
    expected_starts = args.formation["limit"] if args.formation else args.players
    if args.starts and len(args.starts) != expected_starts:
        parser.error(f"--starts needs {expected_starts} numbers, one per player")
    # A listed F6 save supplies its own player counts after the menu closes.
    # Check before generating the map. Automatic joins checked the reply in
    # lan_rules.request. Replays are offline and tests assign loopback IPs.
    if network and humans > 2 and not (args.replay_file or args.self_test or args.serial or args.use_host_rules):
        from lan_rules import ADDRESSES, enough_peers
        if not enough_peers(humans, os.environ):
            return ADDRESSES
    starts = args.starts or tuple(range(1, args.players + 1))
    command = runner.copy()
    if args.game_dir:
        if not args.game_dir.is_dir():
            parser.error(f"game directory not found: {args.game_dir}")
        if args.battlefield:
            args.battlefield = str(args.game_dir / args.battlefield)
        if args.scenario:
            # The save profile must see the same path as the scenario loader.
            args.scenario = str(args.game_dir / args.scenario)
    prefix = "--test-" if args.self_test else "--interactive-"
    if network:
        kind = "base-" if args.base_battle else ""
        command += [prefix + kind + ("host" if args.host else "join"), args.serial or str(args.port or 43317)]
    elif is_campaign and not custom_campaign:
        command.append(prefix + "campaign")
    elif args.skirmish:
        command.append(prefix + "skirmish")
    elif factory:
        command.append(prefix + "production")
    elif args.base_battle:
        command.append(prefix + "base")
    else:
        command.append("--test-controls" if args.self_test else "--interactive")
    env = os.environ.copy()
    env.pop("RA2_TRIAL_SHIELD_AI", None)
    if args.shield_ai:
        env["RA2_TRIAL_SHIELD_AI"] = "1"
    env.pop("RA2_PLAYER_NAME", None)
    if network and args.player_name is not None:
        env["RA2_PLAYER_NAME"] = args.player_name
    # The engine's cwd holds generated INIs. Keep the user's installation
    # separate, including when the map lives outside that directory.
    if args.self_test:
        env.pop("RA2_TRIAL_GAME_DIR", None)
        env.pop("RA2_TRIAL_MENU_SETTINGS", None)
    else:
        env["RA2_TRIAL_GAME_DIR"] = str(maps.game_dir)
    env.pop("RA2_TRIAL_SIDEBAR", None)
    env.pop("RA2_TRIAL_CHAPTERS", None)
    env.pop("RA2_TRIAL_ISLANDS", None)
    env.pop("RA2_TRIAL_HARBOR", None)
    env.pop("RA2_TRIAL_HOST_RULES", None)
    env.pop("RA2_TRIAL_LAN_PREVIOUS", None)
    if args.load_network_save and args.load_network_save.startswith("previous-"):
        env["RA2_TRIAL_LAN_PREVIOUS"] = "1"
    if args.host and args.base_battle and not args.serial:
        from lan_rules import encode
        try:
            env["RA2_TRIAL_HOST_RULES"] = encode(args)
        except ValueError as error:
            parser.error(str(error))
    env["RA2_TRIAL_WIDTH"], env["RA2_TRIAL_HEIGHT"] = (args.resolution or "800x600").split("x")
    env["RA2_TRIAL_SIDE"] = args.side or "red"
    env.pop("RA2_TRIAL_SOLO_NAME", None)
    if args.formation and getattr(args, "solo_name", None):
        env["RA2_TRIAL_SOLO_NAME"] = args.solo_name
    env.update(RA2_TRIAL_PLAYERS=str(args.players), RA2_TRIAL_SEAT=str(seat),
               RA2_TRIAL_COMPUTERS=str(args.computers))
    env["RA2_TRIAL_STORE"] = str(Path(__file__).resolve().with_name("trial_store.py"))
    env["RA2_TRIAL_PYTHON"] = sys.executable
    env["RA2_TRIAL_KIND"] = "campaign" if is_campaign else trial_record.kind(args)
    env["RA2_TRIAL_RESUME"] = "1" if args.resume else "0"
    if network:
        env["RA2_TRIAL_SERIAL"] = "1" if args.serial else "0"
        env.pop("RA2_TRIAL_PROFILE", None)
        env["RA2_TRIAL_NETWORK_PROFILE"] = trial_saves.encode(args)
    else:
        env["RA2_TRIAL_RESUME_NAME"] = saved_name or ""
        env["RA2_TRIAL_PROFILE"] = trial_saves.encode(args)
        if args.load_save and args.self_test:
            env["RA2_CONFIG_READONLY"] = "1"
        elif args.self_test and not (env.get("RA2_TEST_TRIAL_STORE") or env.get("RA2_TEST_SCREENSHOT")):
            env["XDG_DATA_HOME"] = str(root)
    if args.language:
        env["RA2_LANGUAGE"] = args.language
    technology = set()
    missing_intros = {} if args.resume else None
    if custom_campaign:
        from campaign_files import prepare
        try:
            source = (args.game_dir or Path()) / args.campaign if args.campaign else None
            count, technology = prepare(root, source, maps, replay=args.replay_file is not None,
                                        missing_intros=missing_intros)
        except (OSError, ValueError) as error:
            parser.error(str(error))
        env.update(RA2_TRIAL_SIDEBAR="1", RA2_TRIAL_CHAPTERS=str(count))
    elif args.scenario is not None:
        from trial_scenario import prepare
        source = Path(args.scenario) if args.scenario else None
        try:
            technology = prepare(root, source, command=maps, replay=args.replay_file is not None,
                                 missing_intros=missing_intros)
        except (OSError, ValueError) as error:
            parser.error(str(error))
        env["RA2_TRIAL_SIDEBAR"] = "1"
    elif args.base_battle:
        from base_mission_test import base_fixtures, configure_opponents
        lake = args.naval_support and not args.battlefield
        capacity = args.formation["limit"] if args.formation else args.players
        base_fixtures(root, capacity, engine_sidebar=args.engine_sidebar, lake=lake, strait=args.strait)
        if args.formation:
            from engine_skirmish import apply_choices
            apply_choices(root, args.formation)
        if args.air_support:
            from trial_flight import air_support
            air_support(root)
        if args.naval_support:
            from trial_naval import fleet_data
            fleet_data(root, battle=True, landing=args.strait)
        if args.engineers:
            from trial_engineer import engineer_fixtures
            engineer_fixtures(root, battle=True)
        if args.tech_sites:
            from trial_sites import install
            install(root)
        if args.engine_sidebar:
            from trial_sidebar import icons
            icons(root, args.engineers)
            env["RA2_TRIAL_SIDEBAR"] = "1"
        configure_opponents(root, args.credits or 10000, args.difficulty or "normal",
                            ai_levels=trial_record.ai_level_mask(args.ai_levels),
                            redeploy=args.redeploy, destroy_all=args.destroy_all,
                            starting_units=args.starting_units or 0, build_off_ally=args.build_off_ally)
        if args.teams:
            # Rules are part of the LAN handshake and the save and replay IDs.
            # Index by seat, never by local player index or by map waypoint.
            # Preserve the original rules byte-for-byte for teams 1 and 2.
            # A third bit per seat distinguishes team 4 from an independent.
            key = "TeamsExtended" if max(args.teams) > 2 else "Teams"
            mask = sum(((team & 3) << (seat * 2)) | ((team >> 2) << (16 + seat))
                       for seat, team in enumerate(args.teams))
            with (root / "rulesmd.ini").open("ab") as stream:
                stream.write(to_ini(f"\n[LinuxTrial]\n{key}={mask}\n"))
    elif args.naval:
        from trial_naval import naval_fixtures
        naval_fixtures(root, engine_sidebar=args.engine_sidebar)
    elif args.flight:
        from trial_flight import flight_fixtures
        flight_fixtures(root, engine_sidebar=args.engine_sidebar)
    elif args.production:
        from production_mission_test import production_fixtures
        production_fixtures(root, engine_sidebar=args.engine_sidebar)
        if args.engineers:
            from trial_engineer import engineer_fixtures
            engineer_fixtures(root)
        if args.engine_sidebar:
            from trial_sidebar import icons
            icons(root, args.engineers)
            orders = ("Train an engineer and send them into the enemy workshop to capture it.",
                      "训练工程师，派他进入敌方工厂，占领这座建筑。") if args.engineers else (
                      "Build a barracks and a workshop, then train infantry and build vehicles.",
                      "建造兵营和工厂，再训练步兵、生产车辆。")
            briefings(root, ("MISSION", orders[0] + "\nSelect a building, wait until it is ready, "
                             "then click a green tile to place it. Right-click to pause production.",
                             orders[1] + "\n选择建筑，等建造完成后再点击绿色地块放置。右键可以暂停生产。"))
            env["RA2_TRIAL_SIDEBAR"] = "1"
    elif network or args.skirmish:
        from lan_mission_test import multiplayer_fixtures
        multiplayer_fixtures(root, skirmish=args.skirmish)
    else:
        fixtures(root)
        if is_campaign:
            from trial_campaign import campaign
            campaign(root)
    if args.engine_sidebar and (args.flight or args.naval):
        from trial_sidebar import icons
        icons(root)
        briefing = ("Build a shipyard in the water. Train a patrol boat, then ferry troops to the island.",
                    "在水面建船坞，生产巡逻艇，再用气垫船把部队送上小岛。") if args.naval else (
                    "Build a landing pad. Produce an aircraft, attack a target and return to reload.",
                    "建造停机坪，生产飞机，攻击敌方目标后返航补充弹药。")
        briefings(root, ("MISSION", *briefing))
        env["RA2_TRIAL_SIDEBAR"] = "1"
    if args.shields:
        from trial_shields import shields
        shields(root)
    if args.defenses:
        from trial_defense import defenses
        defenses(root)
    if network:
        env["RA2_TRIAL_STARTS"] = ",".join(map(str, starts))
        # Message_Input sends to multiplayer countries with an active connection.
        path = root / "rulesmd.ini"
        game = path.read_bytes()
        if args.players > 2:
            game = game.replace(b"Shroud=no\r\n", b"Shroud=no\r\nAlliesAllowed=yes\r\n", 1)
        if args.computers:
            # Scenario normally increases AI difficulty when there is
            # more than one human. Keep the selected level and avoid
            # regrouping the AIs when humans ally during the match.
            game = game.replace(b"[AI]\r\n", b"[AI]\r\nCompEasyBonus=no\r\nParanoid=no\r\n", 1)
        for name in (b"[TeamA]", b"[TeamB]"):
            game = game.replace(name, name+b"\r\nMultiplay=yes")
        path.write_bytes(game)
    if args.battlefield:
        if args.base_battle:
            from base_map import build_field
            from skirmish_map import read_field
        else:
            from skirmish_map import skirmish_map as setup
        try:
            if args.base_battle:
                suggest = args.naval_support and not (args.shroud or args.fog)
                field = args.dialog_field or read_field(root, maps, args.battlefield)
                regions, coast = build_field(root, field, starts, air=args.air_support,
                                             naval=args.naval_support, suggest_coast=suggest, seat=seat,
                                             tech_sites=args.tech_sites)
                if regions > 1:
                    env["RA2_TRIAL_ISLANDS"] = "1"
                if coast:
                    yard, dock, sea = coast
                    env["RA2_TRIAL_HARBOR"] = ",".join(str(i) for i in yard + dock + sea)
                    print(f"ra2: F4 shows a coastal base at {yard} and shipyard at {dock}", flush=True)
            else:
                setup(root, maps, args.battlefield, starts)
        except (ValueError, OSError, subprocess.TimeoutExpired) as error:
            if args.load_save or args.load_network_save:
                parser.error(f"{error}. If the map moved, use --battlefield with its new location")
            parser.error(str(error))
        command.append("--field")
    if args.crates:
        from trial_crates import install
        install(root, args.players)
    if args.shroud or args.fog:
        from trial_visibility import visibility
        visibility(root, args.fog)
    if args.self_test:
        env.update(RA2_IPX_LOCAL="", RA2_IPX_PEERS="")
        # Each automatic match has its own UDP port. Keep it on the
        # loopback interface without occupying two of the eight virtual
        # adapters shared by interactive games and IPX discovery tests.
        if network and args.players > 2:
            peers = [f"127.82.66.{i+1}" for i in range(humans)]
            # Put the duplicate-seat test in a different loopback process.
            slot = seat % len(peers) if env.get("RA2_TEST_LAN_END") == "other-seat" else seat - 1
            local = peers.pop(slot)
            if humans == 3 and not args.host and env.get("RA2_TEST_LAN_END") == "partial-mesh":
                # Both guests know the host, but each has a wrong address
                # for the other guest. Keep the usual number of peers.
                peers[1] = "127.82.66.4"
            env.update(RA2_IPX_LOCAL=local, RA2_IPX_PEERS=",".join(peers))
        elif network and not args.serial:
            red, blue = "127.82.66.1", "127.82.66.2"
            # A duplicate-role test still needs two distinct local seats.
            if env.get("RA2_TEST_LAN_END") == "other-seat":
                red, blue = blue, red
            env.update(RA2_IPX_LOCAL=red if args.host else blue,
                       RA2_IPX_PEERS=blue if args.host else red)
    # Only this trial may defer a missing intro until the save's stage is known.
    for key in tuple(env):
        if key.startswith("RA2_TRIAL_MISSING_INTRO_"):
            del env[key]
    if missing_intros:
        for chapter, name in missing_intros.items():
            env[f"RA2_TRIAL_MISSING_INTRO_{chapter}"] = name
    env.pop("RA2_TRIAL_MUSIC_DIR", None)
    env.pop("RA2_TRIAL_SCORE_ACTION", None)
    scripted_music = "ScoreAction" in technology
    if scripted_music:
        env["RA2_TRIAL_SCORE_ACTION"] = "1"
    local_music = not args.self_test or scripted_music or env.get("RA2_TEST_SCORE")
    if local_music:
        env["RA2_TRIAL_MUSIC_DIR"] = str(maps.game_dir)
    if local_music or scripted_music or (network and env.get("RA2_TEST_LAN_END") == "music"):
        from trial_score import trial_score
        trial_score(root, args.exe.resolve().parent)
    # shortcuts.cpp supplies the basic commands for both the menu and the trial.
    keys = ["[Hotkey]"]
    if network and not args.serial:
        from mission_art import beacons
        beacons(root)
        keys.append("PlaceBeacon=66")
    if factory or args.base_battle:
        keys += ["ToggleRepair=75", "ToggleSell=76"]
    # Recall teams with Alt where the panel uses the plain number keys.
    orders = 0
    if factory or args.base_battle:
        orders = 7
        if args.flight or args.air_support or "Aircraft" in technology:
            orders += 2
        if args.engineers or "Engineers" in technology:
            orders += 1
        if args.naval or args.naval_support or "Navy" in technology:
            orders += 3
        if args.defenses or "Defenses" in technology:
            orders += 1
    for n in range(1, 11):
        code = ord(str(n % 10))
        select = code + 1024 if n <= orders else code
        keys += [f"TeamCreate_{n}={code + 512}", f"TeamSelect_{n}={select}"]
    (root / "KeyboardMD.ini").write_bytes(to_ini("\n".join(keys) + "\n"))
    # Allow the full 60-second lobby wait plus startup before stopping the test.
    timeout = 150 if args.battlefield or args.base_battle else 110 if factory else 90 if network else 60
    if args.players > 2 or custom_campaign or (network and args.battlefield and args.air_support):
        timeout = 220
    try:
        if args.load_save:
            trial_saves.check_map(args.load_save, root)
        if args.load_network_save:
            network_saves.check_map(args, root)
        maps.configure(env)
        env.pop("RA2_TRIAL_ART_INI", None)
        if args.art_config is not None:
            env["RA2_TRIAL_ART_INI"] = str(ini)
            env["RA2_TRIAL_MODEL_DIR"] = str(maps.game_dir)
        recording.prepare(env, args, root)
        if args.use_host_rules:
            # Wait until the local map and recording are ready. A failed
            # selection must not reserve the seat for the next five seconds.
            from lan_rules import reserve
            code = reserve(args, runner, root)
            if code:
                return code
        result = subprocess.run(command, env=env, cwd=root, timeout=timeout if args.self_test else None)
        if not result.returncode:
            recording.publish()
        return result.returncode
    except (ValueError, OSError) as error:
        parser.error(str(error))


if __name__ == "__main__":
    with TemporaryDirectory(prefix="ra2 mission ") as directory:
        if sys.argv[1:2] == ["--interactive"]:
            sys.exit(interactive(Path(directory)))
        check(Path(sys.argv[1]).resolve(), Path(sys.argv[2]).resolve(), Path(directory))
