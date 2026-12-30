# 用 Python 控制原版遭遇战

脚本在 Linux 或 Apple 芯片的 Mac 上单独开一局《尤里的复仇》遭遇战，控制玩家一方。对手是游戏自带的最高难度电脑。
双方各有十个国家可选，可以同国对战。默认由脚本控制苏俄，电脑控制美国。
默认地图是 Dune Patrol（`DunePatr.MAP`）。游戏读取你安装目录里的地图、规则、兵种和 AI 脚本。
本程序用临时的玩家设置和存档目录运行，不会接管已经打开的游戏。电脑的资源和难度加成沿用游戏规则。

需要 Python 3.10 或更高版本和已安装的《尤里的复仇》。支持 Linux x86-64 和 macOS 13 以上的 Apple 芯片 Mac，在 Steam 版 1.001 上测试。
要录制 MP4，另装带 libx264 的 FFmpeg。运行时不需要显示器或网络。

[记录和观战](#记录和观战) · [强化学习与双人对战](#强化学习与双人对战) · [逐步控制](#逐步控制) · [测量速度](#测量速度)

## 在 Linux 上运行一局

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

## 在 Mac 上运行一局

使用原生版 `RA2.app`（构建号 6 或更新）和对应的 `ra2skirmish` 安装包。解开 GitHub Actions 的
`ra2skirmish-python-…` 压缩包，进入含有 `.whl` 文件的目录。把应用和游戏文件目录换成实际位置。

~~~sh
python3 -m venv .venv
.venv/bin/python -m pip install --no-index ./ra2skirmish-*.whl
app="/Applications/RA2.app"
game="/path/to/your/game"
.venv/bin/python -m ra2skirmish --engine "$app" --game-dir "$game" --list-countries
.venv/bin/python -m ra2skirmish --engine "$app" --game-dir "$game" --strategy covert \
    --player Russians --enemy Americans --map XMP06T2.MAP --seed 12345 --record engineer.jsonl
~~~

自带个人安装文件的应用可以指定 `game="$app/Contents/Resources/GameData"`。脚本不弹出选目录窗口，也不读取你上次在菜单里选择的位置。
离线对战使用 ARM64 引擎，在内存里绘图。常规双击启动仍用 Metal。要用 `--video`，请另装带 libx264 的命令行 `ffmpeg`，应用内的解码器不负责编码录像。

## 对局参数

在 Mac 上，把下文的 `./ra2 --bot-skirmish` 换成 `.venv/bin/python -m ra2skirmish --engine "$app"`。
两种平台使用相同的指令格式。即使地图和种子相同，不同架构下的单位移动和战果也可能不同。复查一局时请保留平台、构建版本、游戏版本和指令日志。

`--list-maps` 只列出安装目录中被引擎标为官方、支持普通作战模式且有两个出生点的地图。使用列表第一列的文件名选图。
`--swap` 交换两个出生点。AI 在引擎内部使用难度值 0，和原版遭遇战菜单的 `GUI:AIHard` 一致。
初始资金是菜单设置，电脑还会按游戏规则获得额外资金。默认不重新遮盖已探索区域。

- `--record` 记录玩家的观察与指令，每行一个 JSON 对象。`state.orders` 按顺序对应上一行的 `actions`。`null` 表示点击已受理，不保证执行成功。对黑幕内的侦察移动，回执不会告诉你当地是否可达。
- `--video` 录制玩家画面。镜头从基地移向进攻部队，每个游戏帧对应一帧视频。视频无声，800 × 600，按每秒 30 帧播放。日志和视频都不会覆盖已有文件。
- `--follow BORIS` 让镜头跟拍一名己方鲍里斯，也可以指定 `TANY`、`SPY`、`SENGINEER` 等单位代号。目标登车后跟随载具，场上没有该单位时恢复全队视角。
  镜头位置可能影响游戏发现飞机的时机。对照实验即使不录像也要保留相同的 `--follow` 参数。Python 里用 `play(..., follow="BORIS")` 或 `Battle(..., follow="BORIS")`。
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
安装包包含 Python 代码和观战页面。`engine` 可以传同一版本的 `RA2.app`、Linux 便携包里的 `ra2` 或 Linux 源码树的 `linux/toolchain/run.sh`。

~~~python
from ra2skirmish import list_countries, play

game_dir = "/path/to/your/game"
engine = "/path/to/ra2-linux/ra2"  # On macOS, use "/Applications/RA2.app"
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

## 记录和观战

在脚本里写 `record="battle.jsonl"`，或者给命令行加 `--record battle.jsonl`。每次决策写一行，文件必须是新文件。
开始记录后，另开终端运行下面第一条命令。结束后也可以用同一条命令回看，或用第二条导出一个能离线打开的 HTML 文件。

~~~sh
ra2-watch battle.jsonl --open
ra2-watch battle.jsonl --export battle.html
~~~

安装 SDK 后也可运行 `python3 -m ra2skirmish.watch`。Linux 便携包用 `./ra2 --watch-skirmish`，
源码目录用 `python3 -m linux.ai.skirmish.watch`，后面的参数相同。观战服务只监听本机 `127.0.0.1`，按 Ctrl+C 结束。
浏览器只能读取这一个文件。暂停、拖动进度条、点选单位、放大地图或切换视角都不会改变游戏进度。点击“跟随最新”回到实时画面。

| 记录内容 | SDK 参数 | 命令行参数 |
| --- | --- | --- |
| 玩家视野、指令、回执、战报和战术图 | `record="battle.jsonl"` | `--record battle.jsonl` |
| 追加每次决策时的 800×600 玩家画面 | `record_screen=True` | `--record-screen` |
| 追加全地图、隐藏单位和双方经济 | `labels=True, record_world=True` | `--record-world` |

后两项需指定记录文件。`play()` 和命令行均以 `record_world` 开启全图记录。其他接口还要求显式开启 `labels`。
默认不存截图或全图。双人记录自带两份独立视野，切换“玩家 1”和“玩家 2”即可查看。
只有记录了全图才能选择“全图”。导出会带上日志中已写完的全部记录，分享文件时也会分享其中的隐藏信息。

截图需要 Pillow，选装 `[rl]` 时会一起安装。打开“游戏画面”后按播放，第一步之后才有图。
截图按决策间隔采样，每次都会增加日志体积。要连续录制每个游戏帧，请单独用 `--video`，它和 `--record-screen` 共用同一个输出管道，不能同时使用。

`Battle`、`BattlePair`、`BattleEnv`、`BattleDuel` 写入 `ra2.battle.v1` 格式。每局开头有一条第 0 帧记录。
`episode` 标识局次，`frame` 是游戏帧号。`players` 按席位保存执行后的状态、刚才下达的指令、同一步的回执和奖励。
CLI 与 `play()` 保留原有格式，回执在指令的下一行。观战页会把它们配在一起，并标明上一次地形查询的帧号。
`--series` 只有汇总结果，无法用来回放。

## 强化学习与双人对战

使用 SDK 0.3.0 和同一提交的引擎。Mac 需要构建号 7 或更新的原生版应用。使用自己安装的游戏目录。
在解开的 SDK 目录里运行以下命令，或从源码用 `python3 -m pip install './linux/ai/skirmish[rl]'`。

~~~sh
python3 -m venv .venv
. .venv/bin/activate
python3 -m pip install './ra2skirmish-0.3.0-py3-none-any.whl[rl]'
~~~

`BattleEnv` 实现 Gymnasium 单人接口，对手为原版最高难度电脑。下面的例子只等待，最多推进 137 帧。

~~~python
from ra2skirmish import BattleEnv

game = "/path/to/your/game"
engine = "/path/to/ra2-linux/ra2"  # macOS 用 "/Applications/RA2.app"
with BattleEnv(game, engine=engine, ticks=12, max_frames=137,
               record="battle.jsonl", record_screen=True) as env:
    obs, info = env.reset(seed=12345)
    while True:
        assert obs["action_mask"][0]
        obs, reward, terminated, truncated, info = env.step(0)
        if terminated or truncated:
            print(info["frame"], info["result"], reward)
            break
~~~

- `reset(seed=...)` 在当前进程重新载入同一张地图，清空上一局的编号、动作和视野。种子取 0 到 2147483647。换地图或国家要新建环境。并行采样用 Gymnasium 的 `SyncVectorEnv` 或 `AsyncVectorEnv`，每个实例用独立日志文件。
- 默认每步 12 帧，最多 24000 帧。胜、负、平分别给 +1、−1、0，其他步为 0。`terminated` 表示自然结算，终局观察清空，结算统计在 `info["report"]`。`truncated` 表示达到帧数上限，此时保留最后的观察。淘汰到结算之间可能多走几帧，实际推进量看 `info["advanced"]`。
- 自定义奖励用 `reward_bonus(previous_state, commands, state, terminated, truncated)`。它接收本方的原始观察与指令，返回有限浮点数。单人直接加到原奖励，双人按本方额外奖励减对方额外奖励计算，双方总和为零。
- 需要像素输入可传 `render_mode="rgb_array"`。`env.render()` 返回 `uint8[600,800,3]` 的 RGB 图。第 0 帧和自然结算后返回黑图。训练不看图时可关闭渲染输出和录图。直接用 `Battle(screens=True)` 时，`screen()` 返回 RGB565LE 字节，无画面时返回 `None`。

### 玩家能看到什么

| 观察键 | 默认形状 | 含义 |
| --- | --- | --- |
| `stats` | 30 | 帧号、资金、电力、出生点、国家、生产和截断计数 |
| `own` | 128 × 25 | 己方单位与建筑，包括血量、装填、任务与可操作标志 |
| `contacts` | 128 × 13 | 当前可见敌军、位置和血条颜色 |
| `map` | 11 × 64 × 64 | 黑幕、迷雾、可见区、地表、矿藏、双方可见对象 |
| `candidates` | 512 × 11 | 动作种类、己方和目标槽位、目的坐标、生产项目和成本 |
| `action_mask` | 512 | 当前可选动作为 1，其余为 0 |

列名与枚举见 [features.py](features.py) 的 `STATS`、`OWN`、`CONTACTS`、`MAP`、`CANDIDATES` 和 `VERBS`。
`features={"max_own": 256, "max_contacts": 256, "max_actions": 1024, "map_size": 128}` 可以改大小。
`own_dropped`、`contacts_dropped` 和 `actions_truncated` 提示哪些列表没放下全部内容。类型编号查 `env.features.type_names`。
跨规则训练时可用 `features={"vocabulary": names}` 指定覆盖各局兵种表的统一顺序。

`BattleEnv`、`BattleDuel` 和 `BattlePair` 默认开启回雾。`Battle` 和单局命令行默认关闭，可用 `fog=True` 或 `--fog` 开启。
原始 `survey()["sight"]` 按 `[y, 左端x, 右端x, 状态]` 记录，0 为未探索，1 为已探索但当前有雾，2 为当前可见。
启用回雾或进程重用后才有这个字段。`match["fog_interval"]` 是本局规则规定的回雾检查间隔。
缩小的地图按格子是否出现过该类内容编码，同一个像素可能兼有黑幕和可见区。要保留逐格信息可用 `map_size=512`。

### 指令和全图标签

`env.action_space` 是 `Discrete(512)`。动作 0 始终为等待。其他编号对应本次观察中的候选，`env.features.decode(i)` 可查看具体指令。
己方和目标槽位从 1 开始，0 代表缺失。`env.action_masks()` 返回布尔掩码。选中被屏蔽的编号时等待一步，并报告 `info["invalid_action"]`。
编号越界会直接报错。每次提交一条候选指令，实际是否受理由 `info["orders"]` 给出。
候选是可操作指令的一个子集。任意合法坐标和多单位同时下令可用下面的原始接口。

`BattleDuel` 开两个本机进程，每边用自己的玩家视野和兵种表。双方每帧交换命令，进度或世界状态不一致时停止并报错。
这是联合步进接口，两个观察、两个奖励和两份 `info` 都按玩家 1、玩家 2 排列，两边共用一组结束标志。

~~~python
from ra2skirmish import BattleDuel, BattlePair

with BattleDuel(game, engine=engine, labels=True, record="pair.jsonl",
                record_world=True, record_screen=True) as env:
    (red, blue), infos = env.reset(seed=7)
    (red, blue), rewards, done, cutoff, infos = env.step(0, 0)
    labels = env.world(terrain=True)

with BattlePair(game, engine=engine) as pair:
    red, blue = pair.step(ticks=12)
    unit = next(u["id"] for u in red["obs"]["own"] if u["kind"] == "mcv")
    commands = [("deploy", unit)]
    if pair.validate(commands, seat=0)[0]:
        red, blue = pair.step(red=commands, blue=[], ticks=12)
    red, blue = pair.reset(seed=7)
~~~

`Battle.step` 和 `BattlePair.step` 每步每席可提交 0 到 64 条指令。`validate` 自动分批，每批最多预检 512 条。预检逐条判断，不推进游戏，也不保证多条命令一起下达时都能执行。

`BattleFeatures.encode` 可能多次调用自定义的 `validate` 回调，每次最多传入 512 条候选指令。回调须按原顺序为每条指令返回一个布尔值。默认 512 个动作槽中，等待占 1 个，首批最多预检 511 条。

`Battle(..., reusable=True)` 允许同进程 `reset(seed=...)`。`Battle` 开日志时自动启用进程重用并记录每步地形。

`labels=True` 时才能调用 `world()`。全图数据单独返回，不出现在策略观察或 `info` 里。
返回双方资金、电力、对象、真实血量、驻军和矿量。`terrain=True` 还返回地表、高度与本席视野。双人可指定 `seat=0` 或 `seat=1`。
`owner` 为 0、1 或 −1（中立）。全图对象使用负编号，不能作为下令目标。败方转为观察者后，`vision_valid=False` 且 `sight` 为空。
全图标签适合训练价值网络，不含完整的内部状态，不能用来恢复存档。

## 测量速度

~~~sh
python3 -m ra2skirmish.benchmark --engine "$engine" --game-dir "$game" --rounds 4 --steps 200 --ticks 12
~~~

默认依次测 `raw`、`raw-duel`、`gym`、`duel`。每步都等待，不启动策略或训练，不写日志或视频。
原始接口不额外查询地形，Gymnasium 和双人训练接口在每步编码观察并预检候选。
每种模式输出一行 JSON。`cold_s` 是第一次启动用时，`warm_s` 是后续重开耗时的中位数，
`steps_per_s` 和 `frames_per_s` 是后续各局排除开局时间的中位数。`including_setup_steps_per_s` 将全部开局时间计入。
双人一次联合步只计一次。程序会比较各轮的首末观察，发现相同种子结果不一致会报错。

## 选择打法

默认的 `--strategy auto` 会尽早出动步兵和坦克，工程师随后出发，优先分头占领建造厂、兵营或战车工厂。
发现敌军飞机会补防空车。德国遇到重甲部队会补坦克杀手，英国遇到步兵会造狙击手。尤里复制人控制敌军后会后撤，避免换目标放走俘虏。

`--strategy covert` 会给一名工程师留车。盟军用多功能步兵车，苏军用防空履带车。脚本等乘客名单里出现工程师再发车，
靠近建筑、被堵住或重伤时尝试卸车。下车后仍要等游戏确认占领。盟军会为作战实验室和间谍预留资金。
间谍模仿可见敌兵，缺钱时优先去矿石精炼厂。对面有耗电防御时会考虑电厂，也会考虑进入兵营、战车工厂或实验室。
发现警犬等识破伪装的单位后，间谍尝试换目标、绕路或撤退，附近能打到它的步兵可以掩护。各阵营按可造兵种和资金选用谭雅、海豹突击队、鲍里斯、疯狂伊文或尤里改。

谭雅、海豹突击队和鲍里斯遇到射程内的警犬会优先开火。谭雅和海豹已经在执行爆破任务时，脚本不再切换目标。
发现目标周围有多名守军、前方又缺少掩护时，仍在己方基地的爆破手会等援军，最多等 7200 帧。
鲍里斯在照射范围内对建筑使用副武器时，脚本会保留这个目标。要核对空袭，可以查看己方 `BPLN` 飞机是否出现、`last_shot` 是否更新。
工程师或突击队连续尝试同一建筑，原地警戒 180 帧后会暂时放弃，720 帧后才重新考虑它。

工程师搭车的思路参考[玩家攻略《偷与防别人偷》](https://www.gamersky.com/handbook/200803/99732.shtml)。
潜入建筑的效果见[《尤里的复仇》说明书第 14 页](https://gamepedia.cursecdn.com/cnc_gamepedia_en/8/8e/Red_Alert_2_-_Yuri%27s_Revenge_-_English.pdf#page=14)。

`--strategy commando` 在突袭开局中为第一名英雄留钱。盟军优先造谭雅，苏军优先造鲍里斯，尤里阵营优先造尤里改。
矿车、首批工程师和运兵车仍可生产。英雄出场或到第 14400 帧后恢复 `covert` 的生产顺序。这个打法会推迟坦克增援，容易被快攻压制。

~~~sh
./ra2 --bot-skirmish --game-dir "$game" --strategy commando --player Russians \
    --enemy Russians --map DunePatr.MAP --seed 12345 --swap --follow BORIS \
    --record commando.jsonl --video commando.mp4
~~~

`--strategy combined` 会朝已探明的海岸扩建，找到合法位置才造船厂。军舰在已知连通水域里寻找能打到岸上目标的位置。
盟军先出一架战机，留钱给第二座矿厂。飞机按可见防空武器射程估算航线风险，避开重叠火力。军舰、坦克和火炮优先打挡路的防空单位，合适时集中攻击同一目标。
落单坦克受地面火力威胁时，会先按自身情况选目标。驱逐舰或海蝎反复到达同一段海岸后会守位，遇敌照常交火。
投弹后由引擎自动返航，补弹前不会派去下一次攻击。苏军和尤里也会在科技和资金允许时尝试造基洛夫或镭射幽浮。

`--strategy rally` 只改变尤里开局那批狂风坦克的行军路线。坦克出发时，从新兵聚集处选一个已探明的陆地格作路点。
各车到达附近、接敌或等待 420 帧后恢复正常进攻。没有合适的路点或使用其他阵营时按 `auto` 行动。

~~~sh
./ra2 --bot-skirmish --game-dir "$game" --strategy rally --player YuriCountry \
    --enemy Russians --map XMP06T2.MAP --seed 223606 --swap --record rally.jsonl
~~~

`--strategy volley` 试着减少地面部队对同一目标的过量射击。先安排装填快、可选目标少的单位，
按武器对装甲的伤害、弹药、连发进度和敌人的血条颜色估算这一轮需要几发。火力够了就让后面的单位打另一个目标。
每轮重新估算，不假定上一轮一定命中。这个估计忽略地形高差、转向耗时和弹丸飞行时间。

这两种行军和射击试验也可用 `play(..., strategy="rally")` 或 `play(..., strategy="volley")` 运行。
要自己修改规则，直接继承 [Rendezvous](rendezvous.py) 或 [Volley](volley.py)，并通过 `policy` 传入子类。

拿到建造许可、下达进攻或潜入命令，都不能证明行动已经成功。比较胜率时应固定地图、种子和国家，交换出生点，把超时局计入总局数。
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
`ore` 的每项是 `[x, y, 剩余层数, 矿物种类]`，`sites` 按船厂类型给出可选位置。未探索的格子不会返回地表和矿量。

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
不需要商业游戏文件的简化地面任务和侦察训练见[演练说明](../README.md)。
