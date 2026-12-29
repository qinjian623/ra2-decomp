# 用 Python 控制地面演练

已安装的《尤里的复仇》可以对战“疯狂的敌人”，也可以在原版地图上运行 [Gymnasium 和双人对战](skirmish/README.md#强化学习与双人对战)，
并用浏览器[观战和回放](skirmish/README.md#记录和观战)。
Linux 便携包的命令是 `./ra2 --bot-skirmish --game-dir DIR`。下文介绍单独的演练模式。

程序在 Linux 上启动原引擎，生成一张两人地面地图。脚本可以建基地、造兵、采矿、侦察和作战。
每个玩家只有自己的视野。无需图形桌面、商业游戏文件或网络连接，不读写日常游戏的存档。

目前只有这张地图，双方基地位置固定。种子会影响开局部队分布和引擎随机过程。
演练模式不能接管正在运行的游戏，也不使用原版遭遇战地图、海空军或 macOS 应用。

## 运行一局

在 Linux 便携包的解压目录执行以下命令。对战、记录和回放只需要 Python 3 标准库。

~~~sh
./ra2 --bot --seeds 12345 7 42
./ra2 --bot --self-play --record duel --labels
./ra2 --bot-replay duel/player-12345-red.jsonl duel/labels-12345-red.jsonl -o red.html
~~~

源代码版本先从仓库根目录运行 Linux 构建脚本，再执行模块。可用 `--exe` 指定其他编译目录下的 `ra2_bootstrap_test`。

~~~sh
linux/build.sh --desktop --build-only --jobs 4
python3 -B -m linux.ai.demo --seeds 12345 7 42
python3 -B -m linux.ai.demo --self-play --record duel --labels
python3 -B -m linux.ai.replay duel/player-12345-red.jsonl duel/labels-12345-red.jsonl -o red.html
~~~

默认用 `demo.py` 里的手写脚本 `Commander` 对困难电脑。`--self-play` 让两个脚本各自指挥一方。
两种模式使用相同的游戏规则。电脑按引擎规则获得额外初始资金。自对战双方初始资金相同。
程序每局输出一行 JSON，包含结束帧、结果、首次观察到敌人的帧号、成功入队数和被拒原因。

## 写自己的脚本

从仓库或解压目录运行。以下示例在地图上侦察，发现敌人后让战车攻击。

~~~python
from linux.ai import Arena

with Arena(max_frames=600) as env:
    obs, info = env.reset(seed=12345)
    while True:
        orders = []
        if obs["frame"] == 0:
            orders.append(("deploy",))
        for unit in obs["own"]:
            if unit["kind"] != "vehicle" or not unit["can_command"]:
                continue
            if obs["contacts"]:
                orders.append(("attack", unit["uid"], obs["contacts"][0]["uid"]))
            elif obs["frame"] == 0:
                orders.append(("move", unit["uid"], 36, 38))
        obs, reward, ended, limited, info = env.step(orders, ticks=16)
        if ended or limited:
            print(obs["frame"], info["result"], reward)
            break
~~~

`Arena()` 默认 5,000 资金、4 名初始作战单位和 2,400 帧上限。`difficulty` 可取 `easy`、`normal`、`hard`。
`credits` 可取 5000、10000、15000、20000、30000、50000，`starting_units` 可取 0 到 10。
种子是 0 到 2147483647 的整数。同一进程内再次 `reset()` 会重新加载地图并丢弃上局命令。
`observe()` 读取当前观测，不推进游戏。`step()` 默认推进 8 帧，允许 1 到 4096 帧，最多同时提交 64 条指令。

| 指令 | 行为 |
| --- | --- |
| `("deploy",)` | 展开可用的基地车 |
| `("order", item)` | 生产、追加或恢复生产 |
| `("suspend", item)`、`("cancel", item)` | 暂停生产或取消一项 |
| `("place", x, y)` | 放置已经造好的建筑，地基和出口须在视野内 |
| `("harvest",)` | 向可接令的矿车下达采矿指令 |
| `("move", uid, x, y)`、`("attack_move", uid, x, y)` | 移动或攻击前进，允许前往未探索的格子 |
| `("attack", uid, contact_uid)` | 攻击当前可见的敌方目标 |
| `("guard", uid)`、`("stop", uid)` | 就地警戒或停止 |

可生产 `barracks`、`workshop`、`infantry`、`vehicle`、`refinery`、`power` 和 `harvester`。
`obs["production"]["offers"][item]` 给出数量、进度、费用、建筑尺寸和已部署数量。
`obs["production"]["ready"]` 表示待放置的建筑。刚出厂的单位可能暂时无法接令，检查 `can_command`。

每条命令都对应一条 `info["orders"]` 回执。`queued=True` 表示已进入引擎队列，执行结果要看后续观测。
同一批命令按当前帧检查，例如取消生产后需要推进游戏才能确认空位。
语法错误在提交前抛出 `ValueError`。游戏规则拒绝一条指令时，其他指令仍可入队，时间仍会前进。
实际推进帧数是 `info["advanced"]`。胜、负、平分别给 +1、−1、0，并设置 `ended`。
达到帧数上限给 0 和 `limited=True`，结果为 `time_limit`。对局结束后须重开。

## 地图和视野

- `env.geometry` 含 `width=24` 和 `height=72`。按行展开的 `cells[i]` 给出引擎坐标 `[x,y]` 或空值，不能直接把行列号当作引擎坐标。`playable[i]=="1"` 表示允许向该格发移动指令，实际能否到达还取决于寻路。
- `obs["sight"][i]` 的 `.` 表示地图外，`0` 表示未探索，`1` 表示探索过但当前有雾，`2` 表示当前可见。
- `terrain` 每项为 `[i, 高度, 基础地表编号]`，只含已探索地形。`ore` 每项为 `[i, 矿种, 剩余量]`，只含当前可见的矿。
- `own` 给出己方单位和建筑的 `uid`、`kind`、`x`、`y`、`hp`、`mission` 和 `can_command`。
  `contacts` 只给可见敌军的 `uid`、`x` 和 `y`。敌军一旦离开视野，旧编号失效。即使两次采样之间消失再出现，也会分配新编号。
  编号只在当前局、当前玩家视角内有效。玩家被淘汰时立即判负，终局不返回观战地图。

启动时传入 `labels=True` 才能调用 `world(terrain=True)` 读取全图地形、各方资金、地面单位和建筑的类型、位置、血量、任务以及所有矿区。
后续可用 `world()` 略去静态地形。它是训练标签，未包含全部内部状态，不能用来恢复存档。
`reset()`、`observe()`、`step()` 和 `info` 均不附带全图数据。

## 双脚本对战

~~~python
from linux.ai import Duel
from linux.ai.demo import Commander

with Duel() as game:
    obs, infos = game.reset(seed=12345)
    red, blue = [Commander(o, game.geometry) for o in obs]
    while True:
        a, n = red.decide(obs[0])
        b, m = blue.decide(obs[1])
        assert n == m
        obs, rewards, ended, limited, infos = game.step(a, b, ticks=n)
        red.acknowledge(a, infos[0]["orders"])
        blue.acknowledge(b, infos[1]["orders"])
        if ended or limited:
            print([i["result"] for i in infos], rewards)
            break
~~~

`Duel()` 默认上限为 4,800 帧。`step(red, blue, ticks=8)` 同帧提交两边的指令，观测、奖励和回执按红、蓝排列。
只有结束标记和时间限制两边共用。双方各有一个本机进程，每帧通过匿名 Unix 套接字交换引擎命令。
每个决策点用校验和比较双方的单位、资金、资源、生产进度、目标和随机数采样。发现差异或通信中断会抛出异常并关闭双方。
两个脚本由同一 Python 程序调用，只应把各自的观测交给它们。这里没有为不受信任的脚本提供安全沙箱。

## 记录与回放

`--record` 需要一个新目录。`player-种子.jsonl` 首行记录种子、对战模式、玩家编号和地图几何。每次决策先记录玩家观测与命令，再附上该步请求帧数、回执、奖励和结束标记。
末行只有最终观测与决策号。`--labels` 会另存 `labels-种子.jsonl`，按相同的决策号和帧号配对。
自对战文件名在种子后加 `-red` 或 `-blue`。打标签时只需首行保存完整地形。

回放工具会核对种子、模式、阵营，以及每步的帧号、资金、单位和可见地图数据，输出一个可以直接用浏览器打开的 HTML 文件。
它默认只显示玩家地图，可以切换全图、跳到首次接敌或结局。页面内嵌双方数据，只用于人工检查，不要作为玩家输入。

## Gymnasium 侦察任务

在有 `gymnasium` 和 `numpy` 的 Python 环境运行。便携包可直接用 `./ra2 --train-scout --output scout-run`。
在仓库根目录也可以执行以下命令。

~~~sh
python3 -m venv .venv
.venv/bin/python -m pip install gymnasium numpy
.venv/bin/python -B -m linux.ai.train_scout --episodes 512 --tests 64 --output scout-run
~~~

`linux.ai.scout.ScoutEnv` 让模型控制一辆初始战车。每步从八个方向中选一个，推进 40 帧，最多 12 步。
以决策帧的己方观测首次出现敌军为成功。战车被毁且没发现敌军则失败。步间短暂出现的敌军不计入成功。
观测含位置、生命值、接触数、帧号和 `72×24` 的视野数组。数组用 0、1、2、3 对应 `.`、`0`、`1`、`2`。
每步扣 0.02，无法下令再扣 0.05。每个首次探索的格子加 0.001，成功加 1，失败减 1。

例子使用表格 Q 学习，只按战车所在的 10×10 格区域选方向。训练和评测均不开启全图标签。
训练写入新目录中的 `model.json` 和 `train.jsonl`。重新读取模型后，使用同一组未参与训练的种子评测模型、随机方向和固定对角线三种策略，结果在 `eval.jsonl` 和 `summary.json`。
这项任务测试侦察。完整对战示例中的造兵、集结和攻击仍由手写脚本决定。

源码测试可运行 `python3 -B linux/ai/test_arena.py` 和 `.venv/bin/python -B -m linux.ai.test_scout`。
