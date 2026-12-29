# 用 Python 对战原版“疯狂的敌人”

脚本在 Linux 上单独开一局《尤里的复仇》遭遇战，控制玩家一方。对手是游戏自带的最高难度电脑。
双方各有十个国家可选，可以同国对战。默认由脚本控制苏俄，电脑控制美国。
默认地图是 Dune Patrol（`DunePatr.MAP`）。游戏读取你安装目录里的地图、规则、兵种和 AI 脚本。
本程序用临时的玩家设置和存档目录运行，不会接管已经打开的游戏。电脑的资源和难度加成沿用游戏规则。

需要 Linux x86-64、Python 3.10 或更高版本，以及已安装的《尤里的复仇》。在 Steam 版 1.001 上测试。
要录制 MP4，另装带 libx264 的 FFmpeg。运行时不需要显示器或网络。

## 运行一局

解压 Linux 便携包，进入 `ra2-linux` 目录。把下面的目录换成你的游戏安装目录。

~~~sh
game="/path/to/your/game"
./ra2 --bot-skirmish --game-dir "$game"
./ra2 --bot-skirmish --game-dir "$game" --list-maps
./ra2 --bot-skirmish --game-dir "$game" --list-countries
./ra2 --bot-skirmish --game-dir "$game" --player Germans --enemy YuriCountry --map DunePatr.MAP --seed 12345 \
    --record battle.jsonl --video battle.mp4
./ra2 --bot-skirmish --game-dir "$game" --strategy covert --player British --enemy Americans --map XMP06T2.MAP --swap
./ra2 --bot-skirmish --game-dir "$game" --strategy combined --player Alliance --enemy Americans --map XGrinder.MAP
~~~

从源码运行时，在仓库根目录执行以下命令。

~~~sh
linux/build.sh --desktop --build-only --jobs 4
python3 -B -m linux.ai.skirmish --game-dir "$game" --map BldFeud.MAP --swap --seed 42
python3 -B linux/ai/test_skirmish.py --game-dir "$game" -v
~~~

`--list-maps` 只列出安装目录中被引擎标为官方、支持普通作战模式且有两个出生点的地图。使用列表第一列的文件名选图。
`--swap` 交换两个出生点。AI 在引擎内部使用难度值 0，和原版遭遇战菜单的 `GUI:AIHard` 一致。
初始资金是菜单设置，电脑还会按游戏规则获得额外资金。默认不重新遮盖已探索区域。

- `--record` 记录玩家的观察与指令，每行一个 JSON 对象。`state.orders` 按顺序对应上一行的 `actions`。`null` 表示点击已受理，不保证执行成功。对黑幕内的侦察移动，回执不会告诉你当地是否可达。
- `--video` 录制玩家画面。镜头从基地移向进攻部队，每个游戏帧对应一帧视频。视频无声，800 × 600，按每秒 30 帧播放。日志和视频都不会覆盖已有文件。
- `--ticks` 指定两次决策之间的游戏帧数，默认 12。`--limit` 默认 36000 帧。到达上限时若双方仍在作战，结果为 `timeout`，退出码为 2。
- 胜负由游戏自己的 `PlayerWins` 和 `PlayerLoses` 决定。某方被淘汰后，脚本停止下令，引擎继续到宣布胜负。战报中的 `elimination_frame` 和最终 `frame` 因此可能不同。
- `victory` 和 `defeat` 都表示比赛正常完成，退出码为 0。运行失败返回非零退出码。统计中的单位与建筑分开计算，来自游戏结算使用的计数器。

## 让十国轮流对战

`--player` 选择脚本的国家，`--enemy` 选择电脑的国家。可以使用 `--list-countries` 第一列的名字，也可以任意一边或两边写 `all`。

| 阵营 | 国家及命令行名称 |
| --- | --- |
| 盟军 | 美国 `Americans`、韩国 `Alliance`、法国 `French`、德国 `Germans`、英国 `British` |
| 苏军 | 利比亚 `Africans`、伊拉克 `Arabs`、古巴 `Confederation`、苏俄 `Russians` |
| 尤里 | `YuriCountry` |

~~~sh
./ra2 --bot-skirmish --game-dir "$game" --player all --enemy all --both-starts \
    --map DunePatr.MAP --seed 314159 --jobs 4 --series dune.jsonl
~~~

这条命令按 10 × 10 种配对各打两个出生点，共 200 局。每局使用独立进程，`--jobs` 指定同时开几局，默认 1。
`--series` 逐行保存各局的地图、种子、国家、出生点、策略、决策参数、结果和战报，文件必须是新文件。终端另打印胜负和超时总数。
多局测试不带 `--series` 时，所有结果随汇总一起打印。想复查某局，用相同的地图、种子、国家和决策参数单独重跑，
`swap` 为真时加 `--swap`。只有单局模式允许 `--record` 和 `--video`。

## Python SDK

从源码或 Linux 便携包的根目录直接使用 `from linux.ai.skirmish import Battle, Commander, play`。如果想在自己的项目里导入，
用 `python3 -m pip install ./linux/ai/skirmish` 安装。也可以下载同一提交的 GitHub Actions 产物 `ra2skirmish-python-…`，
解压后用 `python3 -m pip install --no-index ./ra2skirmish-*.whl` 离线安装。
安装包只含 Python 代码。独立安装后，传入同一版本 Linux 便携包内的 `ra2` 或源码树的 `linux/toolchain/run.sh` 作为 `engine`。

~~~python
from ra2skirmish import list_countries, play

game_dir = "/path/to/your/game"
engine = "/path/to/ra2-linux/ra2"
print(list_countries(game_dir, engine=engine))
score = play(game_dir, engine=engine, player="British", enemy="Americans",
             map_name="XMP06T2.MAP", seed=12345, swap=True, strategy="covert")
print(score["result"], score["frame"], score["report"])
~~~

`play()` 负责开局、反复调用策略、等候胜负和关闭进程。`strategy` 选择内置策略，也可以去掉这个参数，传 `policy=MyBot`。
每局先调用一次 `MyBot(match, arsenal=...)`，再通过实例的 `decide(state)` 取下一批指令。返回空列表表示暂不操作。
也可以继承 `Commander`，只改一种兵的作战方式。[example.py](example.py) 让狙击手优先攻击射程内能控制己方单位的敌军步兵。

~~~sh
python3 -m ra2skirmish.example --engine /path/to/ra2-linux/ra2 --game-dir "$game"
~~~

## 三种打法

默认的 `--strategy auto` 会尽早出动步兵和坦克，工程师随后出发，优先分头占领建造厂、兵营或战车工厂。
发现敌军飞机会补防空车。德国遇到重甲部队会补坦克杀手，英国遇到步兵会造狙击手。尤里复制人控制敌军后会后撤，避免换目标放走俘虏。

`--strategy covert` 会给一名工程师留车。盟军用多功能步兵车，苏军用防空履带车。脚本等乘客名单里出现工程师再发车，
靠近建筑、被堵住或重伤时尝试卸车。下车后仍要等游戏确认占领。盟军会为作战实验室和间谍预留资金。
间谍模仿可见敌兵，缺钱时优先去矿石精炼厂。对面有耗电防御时会考虑电厂，也会考虑进入兵营、战车工厂或实验室。
发现警犬等识破伪装的单位后，间谍尝试换目标、绕路或撤退，附近能打到它的步兵可以掩护。各阵营按可造兵种和资金选用谭雅、海豹突击队、鲍里斯、疯狂伊文或尤里改。

工程师搭车的思路参考[玩家攻略《偷与防别人偷》](https://www.gamersky.com/handbook/200803/99732.shtml)。
潜入建筑的效果见[《尤里的复仇》说明书第 14 页](https://gamepedia.cursecdn.com/cnc_gamepedia_en/8/8e/Red_Alert_2_-_Yuri%27s_Revenge_-_English.pdf#page=14)。

`--strategy combined` 会朝已探明的海岸扩建，找到合法位置才造船厂。军舰在已知连通水域里寻找能打到岸上目标的位置。
盟军先出一架战机，留钱给第二座矿厂。飞机按可见防空武器射程估算航线风险，避开重叠火力。军舰、坦克和火炮优先打挡路的防空单位，合适时集中攻击同一目标。
投弹后由引擎自动返航，补弹前不会派去下一次攻击。苏军和尤里也会在科技和资金允许时尝试造基洛夫或镭射幽浮。

三种打法都按本局游戏规则下令。拿到建造许可、下达进攻或潜入命令，都不能证明行动已经成功。比较胜率时应固定地图、种子和国家，交换出生点，把超时局计入总局数。
脚本仍可能在桥头受阻、被围歼或耗尽资金。尚未实现用登陆艇跨海运送地面主力，也没有使用每个国家的全部特色兵种。

## 修改策略

[commander.py](commander.py) 决定部队何时出发和集结。`--tank-delay` 可以调整步兵和坦克出发的间隔。
[economy.py](economy.py) 决定建造和生产顺序。[mining.py](mining.py) 给第二辆及后续空矿车选矿区，把相邻矿格合在一起，避开已知威胁。尤里的奴隶矿场按原版规则运作。

[tactics.py](tactics.py) 按武器槽位、装甲伤害倍率、射速、射程、血条颜色和反击威胁选目标。
[maneuvers.py](maneuvers.py) 在苏军或联合进攻开局让约三分之一的步兵和车辆走侧翼。受伤或遭近战单位逼近的坦克、狙击手等在有友军掩护时利用装填间隔后撤。
[operations.py](operations.py) 管理运输、工程师换目标和间谍，[support.py](support.py) 控制舰艇、飞机及防空压制。

## 逐步控制

如果要自己决定每步推进的帧数，可直接用 `Battle`。下面的示例从源码或便携包根目录运行。
每个实例使用独立进程，退出 `with` 时关闭。独立安装的 SDK 用 `from ra2skirmish import Battle, Commander`，并给 `Battle` 传 `engine`。

~~~python
from linux.ai.skirmish import Battle, Commander

with Battle("/path/to/your/game", map_name="DunePatr.MAP", seed=12345,
            player="British", enemy="Russians") as game:
    policy = Commander(game.match, arsenal=game.arsenal)
    while game.state["result"] == "running" and game.state["frame"] < 36000:
        actions = policy.decide(game.state)
        game.step(actions, ticks=12)
    print(game.state["result"], game.state.get("report"))
~~~

`game.match` 含地图名称、公开出生点、国家、开局选项及种子。`game.arsenal` 从本局公开规则读取各兵种的属性和武器，不表示双方实际拥有这些兵种。
`state["obs"]` 包含己方资金、电力、单位和建筑，以及当前可见且能识别的敌人。己方单位的 `targets` 是一组 `[可见敌军编号, 武器槽位]`，
表示玩家能下达攻击指令，单位可能还需要接近目标或装填。`target` 仅在当前瞄准对象仍可见时给出敌军编号。它可能在射击后改变。
`last_shot` 是引擎记下的最近发射弹丸帧，未知为 -1，不能用来统计命中、击杀或发射子机的次数。
`reload` 是己方武器剩余装填帧数，`burst_index` 是连发进度，`ammo` 是当前弹药数。
`input_locked` 为真时游戏还不允许玩家操作，传空列表推进。敌方目标一旦丢失，旧编号就失效。
脚本看不到对手的命令、生产队列、资金或未发现的单位。敌军血量仅分红、黄、绿三档。
`state["production"]` 给出可造项目 `available`、各工厂在造的项目 `busy` 和待放置的建筑 `ready`。
终局只返回结果和统计，不会把战败后的全图观察交给策略。

`game.survey()` 不推进时间，返回当前帧玩家能看到的地形、矿藏和候选船厂位置，结果同时写入 `state["survey"]`。
默认约每 180 帧刷新一次，出现新矿车、可建船厂或建筑待放置时也刷新。想按需查询可设 `survey_ticks=0`。
`runs` 的每项是 `[y, 左端x, 右端x, 地表]`，包含两端。地表为 `land`、`water`、`bridge` 或 `blocked`，不保证单位能到达。
`ore` 的每项是 `[x, y, 剩余层数, 矿物种类]`，`sites` 按船厂类型给出可选位置。未探索的格子不出现在查询中。

`obs["infiltrated"]` 是游戏当前雷达提示中能匹配到的可见建筑编号，同一提示可能持续多帧。
`obs["training"]` 中的 `infantry` 和 `vehicles` 表示渗透带来的训练加成，`allied`、`soviet` 和 `yuri` 表示窃取的科技。
`passengers` 列出己方车上乘客，`disguise` 只报告从其他阵营复制的伪装。

| Python 指令 | 游戏操作 |
| --- | --- |
| `("deploy", unit)` | 按单位类型展开、收起或卸客 |
| `("produce", "NAPOWR")` | 按游戏内的类型名生产。每批每条生产线受理一次 |
| `("place",)` 或 `("place", x, y)` | 从可见地块自动选址或指定建筑左上角 |
| `("place_near", x, y)` | 在允许建造的地点中优先选靠近指定可见格的位置 |
| `("cancel_ready",)` | 已完工且自动选址找不到合适位置时取消建筑 |
| `("harvest", miner, x, y)` | 指挥普通矿车采集可见矿格。观察 `load` 和 `capacity` 判断装载情况 |
| `("move", unit, x, y)` | 移动，按游戏规则处理黑幕和桥梁 |
| `("attack_move", unit, x, y)` | 攻击前进，单位需要支持该操作 |
| `("attack", unit, contact)` | 进攻当前可见的目标 |
| `("capture", engineer, contact)` | 让工程师进入当前可见的敌方建筑，目标必须来自该工程师的 `captures` 列表。进入后由原版规则判定结果 |
| `("enter", soldier, vehicle)` | 登上 `transports` 中的己方载具 |
| `("disguise", spy, contact)` | 模仿 `disguises` 中的可见敌兵 |
| `("infiltrate", spy, contact)` | 进入 `infiltrates` 中的可见建筑 |
| `("stop", unit)` | 停止当前任务 |

每步可提交 0 到 64 条指令，推进 1 到 4096 帧。发生淘汰时，最后一步会继续到游戏给出结果。
日志只包含玩家当时能用的观察和结束后的战报。需要自制地面演练、双脚本对战或全图训练标签时，见[演练说明](../README.md)。
