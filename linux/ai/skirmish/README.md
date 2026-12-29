# 用 Python 对战原版“疯狂的敌人”

脚本在 Linux 上单独开一局《尤里的复仇》遭遇战，控制苏俄玩家。美国一方由游戏自带的最高难度电脑控制。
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
./ra2 --bot-skirmish --game-dir "$game" --map DunePatr.MAP --seed 12345 \
    --record battle.jsonl --video battle.mp4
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

- `--record` 记录玩家的观察与指令，每行一个 JSON 对象。`state.orders` 按顺序对应上一行的 `actions`。值为 `null` 表示指令已入队，是否执行要看下一次观察。
- `--video` 录制玩家画面。镜头从基地移向进攻部队，每个游戏帧对应一帧视频。视频无声，800 × 600，按每秒 30 帧播放。日志和视频都不会覆盖已有文件。
- `--ticks` 指定两次决策之间的游戏帧数，默认 12。`--limit` 默认 36000 帧。到达上限时若双方仍在作战，结果为 `timeout`，退出码为 2。
- 胜负由游戏自己的 `PlayerWins` 和 `PlayerLoses` 决定。某方被淘汰后，脚本停止下令，引擎继续到宣布胜负。战报中的 `elimination_frame` 和最终 `frame` 因此可能不同。
- `victory` 和 `defeat` 都表示比赛正常完成，退出码为 0。运行失败返回非零退出码。统计中的单位与建筑分开计算，来自游戏结算使用的计数器。

## 修改策略

[commander.py](commander.py) 是手写策略，可直接修改。步兵先行，犀牛坦克稍后跟上。
`--tank-delay` 可以调整坦克出发时间。脚本会展开基地车、建电厂和兵营、采矿、造坦克，根据敌军类型、距离和血条颜色选目标。
初次进攻失败后，新造的坦克会等援军。从第 10800 帧起，如果看得到敌方建筑，脚本会造雷达和 V3 火箭车，远距离攻击基地和兵营。
策略面向小型陆地图，没有实现渡海或完整的空军战术。

要替换决策部分，可以保留下面的启动和推进代码。每个 `Battle` 实例使用独立的本地进程。

~~~python
from linux.ai.skirmish import Battle
from linux.ai.skirmish.commander import Commander

with Battle("/path/to/your/game", map_name="DunePatr.MAP", seed=12345) as game:
    policy = Commander(game.match)
    while game.state["result"] == "running" and game.state["frame"] < 36000:
        actions = policy.decide(game.state)
        game.step(actions, ticks=12)
    print(game.state["result"], game.state.get("report"))
~~~

`game.match` 含地图名称、公开出生点、国家、开局选项及种子。`state["obs"]` 包含己方资金、电力、单位和建筑，以及当前可见且能识别的敌人。
`input_locked` 为真时游戏还不允许玩家操作，传空列表推进。敌方目标一旦丢失，旧编号就失效。
脚本看不到对手的命令、生产队列、资金或未发现的单位。敌军血量仅分红、黄、绿三档。
`state["production"]` 给出可造项目 `available`、各工厂在造的项目 `busy` 和待放置的建筑 `ready`。
终局只返回结果和统计，不会把战败后的全图观察交给策略。

| Python 指令 | 游戏操作 |
| --- | --- |
| `("deploy", unit)` | 展开可部署的己方单位 |
| `("produce", "NAPOWR")` | 按游戏内的类型名生产。每批每条生产线受理一次 |
| `("place",)` 或 `("place", x, y)` | 从可见地块自动选址或指定建筑左上角 |
| `("move", unit, x, y)` | 移动，按游戏规则处理黑幕和桥梁 |
| `("attack_move", unit, x, y)` | 攻击前进，单位需要支持该操作 |
| `("attack", unit, contact)` | 进攻当前可见的目标 |
| `("stop", unit)` | 停止当前任务 |

每步可提交 0 到 64 条指令，推进 1 到 4096 帧。发生淘汰时，最后一步会继续到游戏给出结果。
日志只包含玩家当时能用的观察和结束后的战报。需要自制地面演练、双脚本对战或全图训练标签时，见[演练说明](../README.md)。
