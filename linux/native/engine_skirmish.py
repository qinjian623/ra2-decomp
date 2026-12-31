# SPDX-License-Identifier: GPL-3.0-or-later
"""Generate the original skirmish dialog's data in a temporary base battle."""
from copy import copy
import os
from pathlib import Path
import shutil
import subprocess
import sys
from tempfile import TemporaryDirectory, mkdtemp

from base_mission_test import configure_opponents, ore
from battle_fields import layout
from skirmish_preview import pack_preview
from mission_test import briefings, to_ini


def labels(title, air=False):
    sides = ("Hill Guard", "山地队"), ("River Guard", "河岸队")
    text = {
        "TRIAL:SideA": sides[0], "TRIAL:SideB": sides[1],
        "TRIAL:Battle": ("Air & ground", "陆空对战") if air else ("Base battle", "基地对战"),
        "TRIAL:BattleTip": ("Build a base and defeat the opposing forces.", "建设基地，击败敌军。"),
        "TRIAL:MapOne": (title, title) if title else ("Crossroads", "公路"),
        "TRIAL:MapTwo": ("Ore fields", "矿区"),
        "GUI:Back": ("Back", "返回"),
        "GUI:SkirmishGame": ("Skirmish", "遭遇战"),
        "GUI:StartGame": ("Start", "开始游戏"),
        "GUI:ChooseMap": ("Choose map", "选择地图"),
        "GUI:CratesAppear": ("Crates", "补给箱"),
        "GUI:MCVRepacks": ("Redeploy base", "基地可收起"),
        "GUI:ShortGame": ("Short game", "快速对战"),
        "GUI:GameSpeed": ("Game speed", "游戏速度"),
        "GUI:Credits": ("Credits", "初始资金"),
        "GUI:UnitCount": ("Starting units", "开局部队"),
        "GUI:None": ("Empty", "空位"),
        "GUI:NoneAsSymbols": ("-", "-"),
        **{f"LETTER_{letter}": (letter, letter) for letter in "ABCD"},
        "GUI:Blank": (" ", " "),
        "GUI:SuperWeaponsAllowed": ("Building shields", "建筑护盾"),
        "GUI:BuildOffAlly": ("Build near allies", "可在盟友旁建造"),
        "GUI:Players": ("Players", "玩家"),
        "GUI:Side": ("Side", "阵营"),
        "GUI:Color": ("Color", "颜色"),
        "GUI:StartPosition": ("Start", "起点"),
        "GUI:Team": ("Team", "队伍"),
        "GUI:Cancel": ("Cancel", "取消"),
        "GUI:UseMap": ("Use map", "使用地图"),
        "GUI:CreateRandomMap": ("Random map", "随机地图"),
        "GUI:SelectEngagement": ("Select map", "选择战场"),
        "GUI:GameType": ("Mode", "对战模式"),
        "GUI:GameMap": ("Map", "地图"),
        "GUI:AIEasy": ("Easy AI", "简单电脑"),
        "GUI:AINormal": ("Normal AI", "普通电脑"),
        "GUI:AIHard": ("Hard AI", "困难电脑"),
        "GUI:RandomEx": ("Random", "随机"),
        "GUI:RandomAsSymbols": ("?", "?"),
        "GUI:Observer": ("Observer", "观察者"),
        "GUI:EjectPlayers": ("Remove extra players?", "移除多余的玩家吗？"),
        "GUI:EjectAIPlayers": ("Remove extra computer players?", "移除多余的电脑吗？"),
        "GUI:Ok": ("OK", "确定"),
        "TXT_OK": ("OK", "确定"),
        "TXT_NONAME": ("Player", "玩家"),
        "TXT_COMPUTER": ("Computer", "电脑"),
        "TXT_NAT_NO_PREVIEW": ("No preview", "没有预览图"),
        "TXT_SCENARIO_TOO_SMALL": ("This map has only %d starts.", "这张地图只有 %d 个起点。"),
        "TXT_NEED_AT_LEAST_TWO_PLAYERS": ("Add at least one opponent.", "请至少加入一个对手。"),
        "TXT_CANNOT_ALLY": ("All players cannot be on one team.", "至少要有一名对手。"),
        "TXT_UNABLE_READ_SCENARIO": ("Cannot read the map.", "无法读取地图。"),
        "STT:SkirmishEditPlayer": ("Enter your name.", "输入玩家名。"),
        "STT:SkirmishComboAIPlayer": ("Set the computer level or leave the seat empty.", "选择电脑难度，或留出空位。"),
        "STT:SkirmishPictureFlag": ("Player side", "玩家阵营"),
        "STT:SkirmishComboCountry": ("Choose a side.", "选择阵营。"),
        "STT:SkirmishComboColor": ("Choose a color.", "选择颜色。"),
        "STT:HostComboTeam": ("Players on the same team are allies.", "相同字母表示同一队，横线表示独立作战。"),
        "STT:HostComboStart": ("Choose a numbered start or ? for random.", "选择地图上的起点编号，问号表示随机。"),
        "STT:SkirmishSliderSpeed": ("Drag right for faster play.", "向右拖动可加快游戏速度。"),
        "STT:SkirmishSliderCredits": ("The computer receives twice the starting credits.", "电脑获得双倍初始资金。"),
        "STT:SkirmishSliderUnit": ("Starting army size, excluding your base vehicle.", "开局部队数量，不含基地车。"),
        "STT:SkirmishButtonChooseMap": ("Choose a map.", "选择对战地图。"),
        "STT:SkirmishCBoxRedeploys": ("Move your base by packing it into a vehicle.", "允许收起基地，移动后再展开。"),
        "STT:SkirmishCBoxShortGame": ("Defeat a player by destroying all their buildings.", "摧毁对方全部建筑即可淘汰该玩家。"),
        "STT:SkirmishCBoxSWAllowed": ("Power plants charge a building shield. Press F to aim.",
                                      "建发电厂为护盾充能。按 F 选择要保护的建筑。"),
        "STT:SkirmishCBoxBuildOffAlly": ("Build near allied bases.", "允许在盟友的基地旁建造。"),
        "STT:SkirmishCBoxCrates": ("Allow supply crates to appear.", "允许地图上出现补给箱。"),
        "STT:SkirmishMapThumbnail": ("Map and starting positions", "地图和起点编号"),
        "STT:SkirmishLabelGameType": ("Game mode", "对战模式"),
        "STT:SkirmishLabelScenario": ("Current map", "当前地图"),
        "STT:SkirmishButtonStartGame": ("Start the match.", "按当前设置开局。"),
        "STT:SkirmishButtonBack": ("Return without starting a match.", "返回上一级菜单。"),
        "STT:ScenarioListGameType": ("Choose a game mode.", "选择对战模式。"),
        "STT:ScenarioListMaps": ("Select a map to preview its starting positions.", "点击地图名称可预览起点。"),
        "STT:ScenarioMapThumbnail": ("Map and starting positions", "地图和起点编号"),
        "STT:ScenarioButtonRandom": ("Generate a new map.", "生成新的对战地图。"),
        "STT:ScenarioButtonUseMap": ("Play on the highlighted map.", "使用已选中的地图。"),
        "STT:ScenarioButtonCancel": ("Keep the current map.", "取消选图，保留原地图。"),
        "STT:PlayerNone": ("Leave this slot empty.", "保留空位。"),
        "STT:PlayerDumbAI": ("Easy opponent", "简单电脑"),
        "STT:PlayerSmartAI": ("Normal opponent", "普通电脑"),
        "STT:PlayerGeniusAI": ("Hard opponent", "困难电脑"),
        "STT:PlayerSideRandom": ("Random side", "随机阵营"),
        "STT:PlayerSideObserver": ("Observer", "观察者"),
        # GDlgSupp looks these up by country index, independently of UIName.
        "STT:PlayerSideAmerica": sides[0], "STT:PlayerSideKorea": sides[1],
        "STT:PlayerColorRandom": ("Random color", "随机颜色"),
        "STT:PlayerColorObserver": ("Gray", "灰色"),
    }
    for key, short, color in (
        ("Gold", "Au", "金"), ("Red", "Rd", "红"), ("Blue", "Bl", "蓝"),
        ("Green", "Gr", "绿"), ("Orange", "Or", "橙"), ("SkyBlue", "Cy", "青"),
        ("Purple", "Pu", "紫"), ("Pink", "Pk", "粉"), ("Gray", "Gy", "灰"),
    ):
        text[f"GUI:{key}Abbrev"] = short, color
        text[f"STT:PlayerColor{key}"] = ("Cyan" if key == "SkyBlue" else key), color + "色"
    return text


def colors_for_dialog(rules):
    # Session's player colour LUT uses scheme numbers 3,11,21,29,13,25,17,15.
    # Two schemes are made per entry, even in a two-seat game.
    colors = """[Colors]
Grey=0,0,140
Gold=40,210,230
Brown=50,100,170
LightGrey=0,0,220
DarkRed=10,255,160
Red=0,255,255
Orange=18,255,255
Pink=220,135,245
Purple=193,175,200
AlliedLoad=100,100,240
Blue=160,255,255
SovietLoad=120,180,240
Cyan=130,200,255
Yellow=43,255,255
Green=88,255,225
"""
    rules = rules[:rules.index("[Colors]")] + colors + rules[rules.index("[AI]"):]
    return rules


def setup_rules(root, players):
    # Make the options selectable without requiring the user to pick them
    # before the dialog. Reuse the base generator's starting unit whitelist,
    # two AI handicaps and Hub capabilities. Set the initial values below.
    configure_opponents(root, 10000, "hard", starting_units=1, redeploy=True, build_off_ally=True)
    path = root / "rulesmd.ini"
    rules = path.read_text(encoding="ascii")
    for token, key in (("TeamA", "SideA"), ("TeamB", "SideB")):
        rules = rules.replace(f"[{token}]\n", f"[{token}]\nMultiplay=yes\nUIName=TRIAL:{key}\n", 1)
    rules = colors_for_dialog(rules)
    defaults = """[MultiplayerDialogSettings]
Shroud=no
MinMoney=2500
Money=10000
MaxMoney=20000
MoneyIncrement=100
MinUnitCount=0
UnitCount=0
MaxUnitCount=10
AIDifficulty=1
Bases=yes
ShortGame=yes
Crates=no
SuperWeaponsAllowed=no
MCVRedeploys=no
BuildOffAlly=no
AlliesAllowed=yes
"""
    first = rules.index("[MultiplayerDialogSettings]")
    rules = rules[:first] + defaults + rules[rules.index("[", first + 1):]
    path.write_bytes(to_ini(rules + f"\n[Trial]\nSkirmishDialog=yes\nSlotLimit={players}\n"))


def preview(board, deposits):
    # One RGB pixel per projected cell. MapPreview draws the start markers.
    w, h = board.width, board.height
    rgb = bytearray(b"\x49\x62\x40" * (w * h))

    def mark(x, y, color):
        col, row = (x - y + w) // 2, (x + y - w) // 2
        if 0 <= col < w and 0 <= row < h:
            offset = 3 * (row * w + col)
            rgb[offset:offset + 3] = color

    for x, y in board.road():
        mark(x, y, b"\x9d\x9b\x8d")
    for x, y in deposits:
        for i in range(3):
            for j in range(2):
                mark(x + i, y + j, b"\xf5\xc1\x42")
    return pack_preview(w, h, rgb)


def ore_fields(map_data, limit):
    # Move the central deposit off the road and include the spare mines
    # even if there are fewer active seats than starting locations.
    count = len(layout(limit).starts)
    before = map_data[:map_data.index(b"[OverlayPack]")]
    return (before.replace(b"Name=Base battle", b"Name=Ore fields", 1)
            + b"[OverlayPack]\r\n1=" + ore(255, 27, count, True) + b"\r\n"
            + b"[OverlayDataPack]\r\n1=" + ore(0, 8, count, True) + b"\r\n")


def maps(root, players, external):
    board = layout(players)
    # Only the first 'players' starts are written by base_fixtures. Do not
    # advertise spare coordinates in the layout as available starting slots.
    entries = [("Mission", "TRIAL:MapOne")]
    if not external:
        path = root / "mission.map"
        original = path.read_bytes()
        basic = original[:original.index(b"[PREVIEW]")]
        field = original[original.index(b"[Map]"):original.index(b"[Header]")]
        # Preview markers use the projected rectangle. The engine places
        # units using the separate, unchanged [Waypoints] cell coordinates.
        field += to_ini(f"[Header]\nStartX=0\nStartY=0\nWidth={board.width}\nHeight={board.height}\n"
                        f"NumberStartingPoints={players}\n")
        for i, (x, y) in enumerate(board.starts[:players], 1):
            field += to_ini(f"Waypoint{i}={(x-y+board.width)//2},{(x+y-board.width)//2}\n")
        field += original[original.index(b"[Waypoints]"):]
        path.write_bytes(basic + preview(board, board.deposits(players, False)) + field)
        second = basic + preview(board, board.deposits(len(board.starts), True)) + field
        (root / "second.map").write_bytes(ore_fields(second, players))
        entries.append(("Second", "TRIAL:MapTwo"))
    pkt = "[MultiMaps]\n" + "".join(f"{i}={key}\n" for i, (key, _) in enumerate(entries, 1))
    for key, label in entries:
        pkt += f"[{key}]\nDescription={label}\nMinPlayers=2\nMaxPlayers={players}\nGameMode=standard\n"
    (root / "FIELD.PKT").write_bytes(to_ini(pkt))


def install(root, players=2, *, title="", air=False):
    """Run once after base_fixtures in a new, temporary offline game folder.

    Use the same player limit as base_fixtures. Pass a map title after
    importing a map to keep its terrain, starts, ore and preview untouched.
    This replaces configure_opponents for the interactive skirmish dialog.
    """
    from skirmish_widgets import widgets
    widgets(root)
    setup_rules(root, players)
    maps(root, players, bool(title))
    # Mode 1 is the engine's preferred Battle ID. Only offer a mode with
    # playable maps: the picker lists FreeForAll even with RandomMapsAllowed=false.
    (root / "MPMODESMD.INI").write_bytes(to_ini(
        "[Battle]\n1=TRIAL:Battle,TRIAL:BattleTip,trialmp.ini,standard,true\n"))
    (root / "trialmp.ini").write_bytes(to_ini("[MultiplayerDialogSettings]\nAlliesAllowed=yes\nMustAlly=no\n"))
    orders = ("Deploy your construction vehicle. Build a base and defeat the enemy.",
              "展开基地车，建设基地，击败敌军。")
    missions = [("MISSION", *orders)]
    if not title:
        missions.append(("SECOND", *orders))
    briefings(root, *missions, messages=labels(title, air))


def prepare_dialog(root, work, reader, args):
    from base_mission_test import base_fixtures

    if not args.battlefield:
        base_fixtures(work, args.players)
        install(work, args.players, air=args.air_support)
        return args.players

    from base_map import build_field
    from skirmish_map import read_field
    name = str(args.game_dir / args.battlefield) if args.game_dir else args.battlefield
    # Keep the parsed terrain and its graphics bindings through setup.
    # A file replaced while the window is open must not change the match.
    args.dialog_field = field = read_field(root, reader, name, tile_root=work)
    # Map files can include unused starts, out-of-bounds points and
    # duplicate coordinates. Keep the source indices for saves and replays.
    starts, used = [], set()
    for index, (x, y, valid) in enumerate(field[1][:8], 1):
        if valid and (x, y) not in used:
            used.add((x, y))
            starts.append(index)
            if len(starts) == args.players:
                break
    if len(starts) < 2:
        raise ValueError("the map needs at least two different playable starts")
    limit = len(starts)
    args.starts = starts
    base_fixtures(work, limit)
    regions, _ = build_field(work, field, starts, air=True, tech_sites=args.tech_sites, dialog=True)
    if regions > 1:
        args.air_support = True
    # The template has room for a short title. Keep paths out of the CSF.
    title = Path(name.rsplit(":", 1)[-1]).stem.strip()
    title = title.encode("utf-8")[:19].decode("utf-8", errors="ignore") or "Map"
    install(work, limit, title=title, air=args.air_support)
    return limit


def generated_map(request, runner, scratch):
    """Read a numeric request from the dialog, never a path or command."""
    import map_seed
    import random_map
    import trial_store

    players, seed, terrain, size, ore = map(int, request.read_text(encoding="ascii").split())
    filename = map_seed.generated_name(players, seed, terrain, size, ore)
    if os.environ.get("RA2_CONFIG_READONLY") == "1":
        raise OSError("cannot write maps with read-only settings")
    # Use the same personal folder and names as the main menu. Generating
    # into a temporary directory would break subsequent loads and replays.
    directory = trial_store.directory().parent / "maps"
    directory.mkdir(parents=True, exist_ok=True)
    path = directory / filename
    if path.is_symlink() or (path.exists() and not path.is_file()):
        raise ValueError(f"map not a regular file: {path}")
    if not path.is_file():
        with TemporaryDirectory(dir=scratch) as folder:
            random_map.export(Path(folder), runner, path, players, seed,
                              (None, "lake", "islands")[terrain], size=size, ore=ore)
    print(f"ra2: selected generated map {path}", flush=True)
    return str(path), players


def choose(root, runner, args, reader):
    import trial_record

    original_air = args.air_support
    work = root / "skirmish"
    work.mkdir()
    limit = prepare_dialog(root, work, reader, args)
    env = os.environ.copy()
    env.pop("RA2_TRIAL_SETUP_SHIELDS", None)
    if args.shields:
        env["RA2_TRIAL_SETUP_SHIELDS"] = "1"
    if args.language:
        env["RA2_LANGUAGE"] = args.language
    # The setup dialog always uses its original 800x600 template. The match
    # still inherits the user's resolution, fullscreen and input settings.
    env.pop("RA2_TRIAL_WIDTH", None)
    env.pop("RA2_TRIAL_HEIGHT", None)
    option = "--test-engine-skirmish" if args.self_test else "--engine-skirmish"
    # A generated map opens another instance of the same dialog. Keep the
    # previous preview, layout and settings until the new map has loaded.
    env.pop("RA2_TRIAL_MAP_FAILED", None)
    while True:
        if subprocess.run([*runner, option], cwd=work, env=env, timeout=65 if args.self_test else None).returncode:
            raise ValueError("could not open the engine skirmish dialog")
        request = work / "SkirmishMap.txt"
        if not request.is_file():
            break
        draft = next((p for p in work.iterdir() if p.name.casefold() == "skirmishdraft.ini"), None)
        if not draft:
            raise ValueError("missing setup choices after map generation")
        previous = reader.graphics.pop(0, None)
        new = Path(mkdtemp(prefix="skirmish-", dir=root))
        try:
            choice = copy(args)
            choice.battlefield, choice.players = generated_map(request, runner, root)
            choice.air_support = original_air
            capacity = prepare_dialog(root, new, reader, choice)
            if capacity != choice.players:
                raise ValueError("generated map has fewer starting positions than requested")
            shutil.copyfile(draft, new / "SkirmishDraft.ini")
        except (OSError, ValueError, subprocess.TimeoutExpired) as error:
            print(f"ra2: keeping previous map: {error}", file=sys.stderr, flush=True)
            shutil.rmtree(new)
            reader.graphics.pop(0, None)
            if previous is not None:
                reader.graphics[0] = previous
            request.unlink()
            env["RA2_TRIAL_MAP_FAILED"] = "write" if isinstance(error, OSError) else "map"
            continue
        env.pop("RA2_TRIAL_MAP_FAILED", None)
        args.battlefield, args.players = choice.battlefield, choice.players
        args.dialog_field, args.starts = choice.dialog_field, choice.starts
        args.air_support = choice.air_support
        shutil.rmtree(work)
        work, limit = new, capacity
    result = work / "Skirmish.txt"
    if not result.is_file():
        return False
    tiles = work / "trial-tiles.txt"
    if tiles.is_file():
        tiles.rename(root / tiles.name)
    # Only the local setup process writes this temporary file. Never take a
    # map path or a command from it. The name is for this screen session only.
    lines = result.read_text(encoding="utf-8").removesuffix("\n").split("\n")
    if len(lines) < 4:
        raise ValueError("missing skirmish settings")
    field, speed, money, units, short, crates, deploy, build, shields, cpus = map(int, lines[0].split())
    if any(flag not in (0, 1) for flag in (short, crates, deploy, build, shields)):
        raise ValueError("invalid skirmish option")
    if not 1 <= cpus < limit or len(lines) != cpus + 3:
        raise ValueError("incomplete skirmish seats")
    seats, levels, teams = [], [], []
    for i, line in enumerate(lines[1:-1]):
        country, color, start, team, level = map(int, line.split())
        seats.append([country, color, start])
        if i:
            if level not in range(3):
                raise ValueError("invalid skirmish difficulty")
            levels.append(trial_record.DIFFICULTY[2 - level])
        teams.append(team + 1 if team >= 0 else 0)
    args.shields = bool(shields)
    args.solo_name = lines[-1]
    args.base_battle = True
    args.formation = dict(field=field, limit=limit, speed=speed, seats=seats)
    args.players, args.ai_levels = len(seats), levels
    args.teams = teams if any(teams) else None
    args.credits, args.starting_units = money, units
    args.destroy_all, args.crates, args.redeploy, args.build_off_ally = not short, bool(crates), bool(deploy), bool(build)
    trial_record.check_rules(trial_record.rules(args))
    return True


def apply_choices(root, choice):
    # Keep the selected arena size even when the user left some slots empty.
    # Use the existing generated terrain and change just the deposits on map 2.
    if choice["field"] == 1:
        path = root / "mission.map"
        path.write_bytes(ore_fields(path.read_bytes(), choice["limit"]))
    # Configuration, saves and recordings all rely on the same numeric seats.
    path = root / "rulesmd.ini"
    rules = colors_for_dialog(path.read_text(encoding="ascii"))
    rules += (f"\n[TrialSkirmish]\nLimit={choice['limit']}\nMap={choice['field']}\nSpeed={choice['speed']}\n")
    for index, (country, color, start) in enumerate(choice["seats"]):
        rules += f"Slot{index}={country},{color},{start}\n"
    path.write_bytes(to_ini(rules))
