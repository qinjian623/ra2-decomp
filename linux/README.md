# 在 Linux 上编译和运行

在 x86-64 Linux 上编译和运行 32 位 x86 程序。窗口支持 X11 和 Wayland，
运行时不需要 Wine。仓库不含商业游戏文件。

用 `./ra2 --bot-skirmish --game-dir DIR` 可以让 Python 脚本对战游戏自带的“疯狂”电脑。
将 `DIR` 换成自己的游戏安装目录。双方都能选国家，默认苏俄对美国。批量比赛、录像和兵种选择见[原版遭遇战说明](ai/skirmish/README.md)。

[Python 机器人和训练](ai/README.md)使用生成的双人地面地图，支持战争迷雾、单脚本对电脑和双脚本自对战。
便携包可运行 `./ra2 --bot` 或 `./ra2 --bot --self-play`，无需原版数据。

**自动查找需要《尤里的复仇》Steam 版 1.001。** 便携包解压后双击 `ra2`，或在解压目录运行 `./ra2`。
无参数启动和 `--menu` 依次检查已保存的目录、启动工作目录、启动器旁的 `GameData`、工作目录下的 `GameData`，再查本机 Steam 登记的安装目录。
支持 Linux 常规安装、Flatpak、Snap 和其他磁盘上的 Steam 库。找到通过检查的目录后直接打开原版菜单。界面和配音沿用安装文件中的语言。

没有找到时，选中安装目录或在窗口上方粘贴路径，点 `Use folder`（使用此目录）。检查通过后程序会记住这个目录并立即进入游戏。
点 `Back`（返回）可进入 Linux 工具页。`--find-game` 可列出 Steam 登记的目录，不检查版本或修改选择。
光盘版或仅为本次启动指定目录时使用 `--game-dir`。便携包用 `./ra2` 替换以下命令的 `linux/toolchain/run.sh`。

```sh
game="/path/to/game"
linux/toolchain/run.sh
linux/toolchain/run.sh --low-cpu --game-dir "$game"
linux/toolchain/run.sh --game-dir "$game" --check-install
linux/toolchain/run.sh --game-dir "$game" --original-menu --self-test
linux/toolchain/run.sh --low-cpu --game-dir "$game" --language zh --tools
```

`--original-menu` 明确请求原版界面。`--tools` 单独打开 Linux 的文件选择、资源检查和演练页。
`--language zh` 用于 Linux 工具。游戏目录可以只读，原版菜单的设置和按键文件写到
`$XDG_CONFIG_HOME/ra2-decomp/original/`，存档在 `$XDG_DATA_HOME/ra2-decomp/saves/`。
对应环境变量未设置时分别使用 `~/.config` 和 `~/.local/share`。

`--original-menu --self-test` 使用临时设置和存档目录，打开原版主菜单，点击“退出”并确认。
测试不播放音乐或影片，正常退出后打印 `ra2: original menu self-test OK`。
在有桌面的环境中沿用所选 SDL 显示驱动。无显示服务时可指定 `SDL_VIDEO_DRIVER=dummy`。
`--check-install` 单独检查本地资源，`--menu --self-test` 仍测试 Linux 工具菜单。

**Steam 版 1.001。** 请保留正版安装目录中的 `gamemd.exe`、游戏本体和资料片的 MIX 文件。
Linux 程序只读 `gamemd.exe`，通过 `/usr/bin/sha256sum` 核对[发行版本](../docs/MANIFEST.md)，不会运行 Windows 程序。
在终端看到 `verified Steam release 1.001, using local media` 时，引擎会从安装目录加载地图、音乐和影片。
仅有 MIX 文件、缺少必要的媒体文件或版本不匹配时，无法确认是这个发行版，开始战役时仍可能提示插入光盘。
`--` 单独调用原来的 `WinMain`，缺 Windows 启动器时返回 2。

从原版主菜单点 `Single Player`，用 `New Campaign` 选阵营和难度，或用 `Skirmish` 开遭遇战。
进入战场后按 Esc 打开原版暂停页，可在 `Save Game` 中给存档命名。
实测 Steam 英文版能从菜单载入盟军首关和遭遇战。用单关入口分别运行盟军和苏军共 14 个任务，每关都到达第 2600 帧并解除了开场操作限制。
另用 3840×2160 和 Wayland 上的 AMD OpenGL 运行这 14 个任务，逐关快速存档，读回后确认帧号相同且游戏继续运行。
尚未逐关验证通关和转关，也没有验证全部联机功能。

```sh
linux/toolchain/run.sh --low-cpu --game-dir "$game" --play-campaign ALL1
linux/toolchain/run.sh --low-cpu --game-dir "$game" --play-campaign SOV1
linux/toolchain/run.sh --low-cpu --game-dir "$game" --resume-campaign ALL1
```

`--check-install` 列出任务编号。在单关测试入口中，F6 快速保存，F10 读取，F12 退出。
快速存档位于 `$XDG_DATA_HOME/ra2-decomp/campaigns/编号/quick.sav`。
`--self-test --play-campaign ID` 用虚拟显示器和音频设备运行 120 帧，不替换玩家的自动存档。

**没有原版数据也可以玩演练。** 单人、生产、对电脑和局域网演练都会运行原引擎的
`Read_Scenario`、`Main_Loop`。地图、单位图像、规则和声音由本项目临时生成。
外部地图可以提供地形高度、开局位置、矿区和桥梁。若有配套的地形文件，还会读入坡度、道路和水面等信息，并显示本地的地形图块。

## 编译和试运行

在支持运行 32 位 ELF 的 x86-64 Linux 上，从仓库根目录执行。需要
Clang、llvm-rc、GNU binutils、CMake、Make、patch、Python 3.9+、uv、
curl 和能解压 zstd 的 bsdtar。配置 CMake 时若能找到 `ffmpeg`，还会启用 BIK 测试。
脚本在本地准备编译依赖，不需要 sudo、VC6 或原版 EXE。
编译时会用到 Wine 的头文件。

```sh
linux/build.sh
linux/toolchain/run.sh --language zh
linux/toolchain/run.sh --mission-test --base-battle --language zh
```

运行 `linux/toolchain/run.sh --version` 可核对版本，不需要图形界面。引擎版本来自本项目的 `version.h`，产品版本来自 `gamemd.rc` 的 `ProductVersion`。

第一条命令准备 32 位库，默认一次编译一个文件，再运行 CTest。已有
`build/game32/ra2` 和 `build/linux-deps` 时可直接执行第二条。
第三条跳过菜单，直接与电脑对战。

想边编译边用电脑，可以执行 `linux/build.sh --low-cpu`。编译和测试的所有子进程共用一个逻辑核，优先级也会降低。只想编译游戏和预览器可再加 `--build-only` 跳过测试。要限制游戏本身的 CPU 占用，用 `linux/toolchain/run.sh --low-cpu --language zh`。

桌面版支持 X11 和 Wayland，附带 PipeWire、PulseAudio 和 ALSA 客户端库。只用 X11 时可执行
`linux/build.sh --x11`。离线缓存、系统 multilib 和更换目录
见[编译环境说明](toolchain/README.md)。
在 Wayland 下需要纯软件显示时，可以执行 `SDL_RENDER_DRIVER=software linux/toolchain/run.sh --low-cpu --language zh`，详见[窗口和输入](window/README.md)。

### 将程序带到另一台电脑

也可以直接下载 [GitHub Actions 自动生成的 Linux 包](toolchain/README.md#github-actions-自动打包)。

编译完成后，可以把程序、32 位库、演练脚本和许可文件一起打包。以下命令不包含游戏数据、用户设置或存档。

```sh
python3 linux/toolchain/portable.py build/ra2-linux.tar.gz
tar -xzf build/ra2-linux.tar.gz -C build
python3 linux/toolchain/portable_test.py build/ra2-linux
build/ra2-linux/ra2 --language zh
```

将整个 `ra2-linux` 目录复制到支持运行 i386 ELF 的 x86-64 Linux 系统上，进入该目录执行 `./ra2`。
要从应用菜单启动，在解压后的目录执行 `./ra2 --install-desktop`。移动后再执行一次可以更新位置，`./ra2 --remove-desktop` 移除入口并保留存档。
目标电脑需要 Python 3.9 或更高版本。播放 BIK 还需要 FFmpeg，详见[迁移包说明](toolchain/portable.md)。

## 进入游戏演练

“单人游戏”左下方的“示例任务”可以直接进入训练场、守卫前哨、恢复供电、守住港口、护送密信和恢复补给。按 F1 看简报。“游戏演练”里可以练习建造或与电脑交战。“地图文件”可以载入自己的地图。
按 Alt+Enter 切换全屏。从全屏菜单启动的演练和录像也会全屏显示。中文需要在编译时找到 Noto Sans CJK SC 和
FreeType 开发文件。`--language en` 强制使用英文。游戏文件自带的 CSF 翻译优先。
`--font-license` 显示内置字形的许可。

也可以给 `linux/toolchain/run.sh` 或 `build/game32/ra2` 加下列参数。
演练由独立进程 `ra2_bootstrap_test` 运行，保留此程序和 `linux/` 下的 Python 文件。
退出后会清理临时数据并返回启动它的菜单或终端。

| 参数 | 玩法 |
| --- | --- |
| `--mission-test --example training` | 训练一名步兵。也可选 `outpost`、`sentry`、`harbour`、`escort` 或 `relief`。存档和录像会记住示例任务 |
| `--mission-test --scenario [FILE]` | [自制任务](native/scenarios.md)。省略文件名可玩内置示例，`--export-scenario FILE` 可导出编辑 |
| `--mission-test --campaign` | 两关自制战役“中继站”和“拦截” |
| `--mission-test --sample-campaign` | 自制战役“渡口”，共三关。`--campaign FILE` 可加载[自己的战役](native/scenarios.md#将多个任务排成战役) |
| `--mission-test` | 侦察车演练。观察任务触发器、双方血量和指令 |
| `--mission-test --skirmish` | 双方各有一辆侦察车，对手由电脑控制 |
| `--mission-test --production` | 从建造场开始，造建筑、训练部队、采矿和供电 |
| `--mission-test --production --engine-sidebar` | 使用原引擎的建造、防御、步兵和车辆页。可同时启用工程师和护盾 |
| `--mission-test --production --engineers` | 训练工程师，修理电厂并占领其他建筑 |
| `--mission-test --production --defenses` | 同时建造普通建筑和哨塔。基地对战也支持 `--defenses` |
| `--mission-test --production --shields` | 建电厂为护盾充能，保护附近建筑。可同时加 `--engineers` |
| `--mission-test --flight` | 从机场起飞，指挥飞机作战、返航和补充弹药 |
| `--mission-test --naval` | 在水面上建船坞，造巡逻艇作战，用气垫船运送步兵和车辆登岛 |
| `--mission-test --engine-skirmish` | 在原引擎的设置窗口选阵营、颜色、起点、分队和电脑难度。可用内置图或 `--battlefield FILE` 指定的本地地图 |
| `--mission-test --base-battle --strait` | 与电脑隔海开局，也可加 `--host` 或 `--join` 进行双人对战 |
| `--mission-test --base-battle --air-support` | 对电脑和联机基地战都能造飞机 |
| `--mission-test --base-battle --engineers` | 建兵营后训练工程师，修复己方建筑、占领敌方建筑。可同时启用空军 |
| `--mission-test --base-battle` | 与 1 至 7 个电脑各自从基地车开局。电脑能展开基地、采矿、生产和进攻。可以和电脑组队，摧毁所有敌方建筑获胜 |
| `--mission-test --host` 或 `--mission-test --join` | 两人各控制一辆侦察车。可加 [`--player-name 昵称`](net/README.md#设置联机昵称) 在聊天和结算时显示。侦察车或基地对战可加 `--serial COM1` 通过串口直连，需先[指定串口设备](net/README.md#双人串口直连) |
| `--mission-test --base-battle --host` 或 `--mission-test --base-battle --join` | 2 至 8 人各自展开基地、建造和作战。可以加电脑。默认两名真人，只在本机通信，详见[联机说明](net/README.md) |
| `--mission-test --join --use-host-rules --seat 2` | 按房主设置加入 UDP 基地战。使用同一张地图和端口，续局时还需双方加 `--resume` |

### 分辨率

原版主菜单保持 800×600。在 `Options → Set Game Resolution` 中选择对局尺寸，点 `Main Menu` 保存。
列表包含 1280×720、1920×1080、2560×1440 和 3840×2160 等尺寸。若已有配置明确设了 `AllowHiResModes=no`，会沿用该限制。
用 `--play-campaign` 启动单关或用 `--resume-campaign` 续玩时，也会读取原版选项中的分辨率。
分辨率越高，战场上能看到的范围越大。窗口超过桌面可用范围时会按比例缩小。
启动时终端会显示 `ra2: video`。看到 `opengl` 和显卡型号表示使用了该显卡显示画面。Linux 版仍在 CPU 上绘制地图和单位。
盟军首关恢复供电等任务的时空转换可用 OpenGL 4.3 计算着色器加速。显卡不支持时沿用原来的 CPU 绘图。
4K 下如果移动视角仍然卡顿，可选 2560×1440，再用 Alt+Enter 全屏。
对局时鼠标停在画面边缘可滚动地图。按 Esc 打开暂停页或切到其他窗口时释放鼠标。
宽屏暂停页使用安装文件中的阵营背景和边框，右侧按钮保留原尺寸。

Linux 演练的分辨率单独设置。在工具页的“选项 → 分辨率”里选好尺寸后点“应用”，下次从工具页启动演练就会生效。
支持 800×600 到 2560×1440 之间的 15 种尺寸，分辨率越高，能同时看到的地图范围越大。
拖动窗口边缘或按 Alt+Enter 切换全屏只会缩放画面。

缩小窗口时会平滑缩放以保留小字笔画，原尺寸或放大时保留像素边缘。
终端启动演练默认使用 800×600。可加 `--resolution 1280x720` 或其他受支持的尺寸。
联机时各方可以选不同的尺寸，存档也可以换分辨率继续玩。
录像按录制时的尺寸播放，旧录像按 800×600 播放。回放时不能另指定分辨率。

### 打开其他目录的文件

在“单人游戏 → 地图文件”、“自制战役”、“多媒体 → 播放影片”、“多媒体 → 图片”或“多媒体 → 体素模型”中点“浏览文件”。双击目录进入，或选中一项再点“打开”。
也可以在上方输入框中按 Ctrl+A、Ctrl+V 粘贴完整路径。路径可以包含空格和中文。
打开地图后可查看地形、开始对战，或点“自制任务”运行相应的任务文件。选择战役时打开 `.campaign` 文件，保留和各关地图的相对位置。

含多张地图的 MMX 或 YRO 包会按包内的 PKT 目录列出地图。若包改过名字，或者 MIX 包不带目录，可在文件名后加冒号和成员名，例如 `/home/me/maps/Fields.mmx:Ridge.map`。打开文件不会改变游戏目录。

两个 YRO 包中可以有同名地图，列表会分别列出包名和地图名。地图标题和人数从各自包里的 PKT 读取。没有对应翻译或两个标题和人数都相同时，选图列表会显示包名和地图文件名。YRM、MPR 的 `Name` 和 PKT 的 `DescriptionText` 可用 UTF-8，旧地图中的单字节标题仍按原方式显示。

在“地图文件”或“局域网”点“浏览文件”，可以直接打开 ZIP 合集，再选其中的地图或 MMX、YRO 包。ZIP 支持不压缩和 Deflate 两种格式，文件本身和单个成员均不能超过 64 MiB。程序只按文件名查找，子目录里有重名地图时需要先改名。选择地图不会在游戏目录解压文件。

```sh
linux/toolchain/run.sh --check-map '地图合集.zip:河口.yrm'
linux/toolchain/run.sh --mission-test --base-battle --battlefield '地图合集.zip:河谷.yro:South.map'
```

命令行只写 ZIP 文件名时选第一项，忽略目录和无关文件。地图专用目录中的 ZIP 会出现在游戏列表中。其他目录中的 ZIP 通过“浏览文件”打开。

### 生成随机地图

在“单人游戏 → 地图文件”里选陆地、湖泊或群岛，设置 2 至 8 人、地图大小和矿量，再点“生成地图”。种子可以留空，也可以填 0 至 65535。
大小可选小、中、大、超大，实际尺寸还随人数变化。矿量可以填 0 至 100，默认 40。填 0 时引擎仍可能放置少量矿石。
人数、种子、地形、大小和矿量都相同，生成的地图就相同。菜单会自动选中新地图，可以查看地形、对电脑或进行联机对战。
把生成的 `.map` 文件单独复制到另一台使用本程序的电脑，仍能识别水面和沙滩。

菜单把地图写到 `$XDG_DATA_HOME/ra2-decomp/maps`，通常是 `~/.local/share/ra2-decomp/maps`。
默认小地图、矿量 40。四人图用种子 123 时，陆地、湖泊和群岛的文件名分别是 `Field-4P-123.map`、`Field-4P-123-Lake.map` 和 `Field-4P-123-Islands.map`。
调整大小或矿量后，文件名会加上对应的设置，例如 `Field-4P-123-Large-Ore73.map`。同名文件已存在时菜单会选中它，不会覆盖。
也可以指定文件名从终端生成，命令行遇到已有文件会报错。

```sh
linux/toolchain/run.sh --low-cpu --mission-test --export-map "$PWD/Field-4P-123.map" --players 4 --seed 123
linux/toolchain/run.sh --low-cpu --mission-test --base-battle --battlefield "$PWD/Field-4P-123.map" --players 4 --language zh
```

终端用 `--map-size small|medium|large|huge` 选大小，用 `--ore-density 0..100` 设置矿量。
`--save-seed` 可以把本次设置写到新的 `.sed` 文件。若生成时换过种子，文件中保存的是最终采用的种子。下面两条命令会生成内容相同的地图。

```sh
linux/toolchain/run.sh --low-cpu --mission-test --export-map "$PWD/大地图.map" --players 4 --seed 0 --map-size huge --ore-density 73 --save-seed "$PWD/四人配置.sed"
linux/toolchain/run.sh --low-cpu --mission-test --export-map "$PWD/同一地图.yrm" --seed-file "$PWD/四人配置.sed"
```

`--seed-file` 读取本程序导出的设置，不能同时指定人数、种子、地形、大小或矿量。
只支持上述参数对应的 `[RandomMap]` 配置。遇到其他地形、长宽不等、未知字段或缺项时，程序会说明原因并停止。
相对文件名按 `--game-dir` 指定的目录解析。导出地图和设置都不会覆盖原文件。

终端用 `--lake` 生成带湖泊的地图。对战时还要勾选“启用海军”才能造船。生成时程序会检查各起点和湖岸，确认有地面能放基地、水面能建船坞和航行。首张地图不合适时，依次尝试后面的种子，最多生成 8 张。文件名保留输入的种子，终端会列出试过的种子。

湖泊可能离起点较远。勾选“启用海军”和“基地可搬迁”，关闭战争迷雾。外部地图上有合适的岸边时，按 F4 可以移到那里，金框标出基地位置，蓝框标出船坞位置，持续 12 秒。选中基地车，点金框里的小方块，到达后按 D 展开。生产好船坞后，点蓝框里的小方块放置。

```sh
linux/toolchain/run.sh --low-cpu --mission-test --export-map "$PWD/Field-4P-123-Lake.map" --players 4 --seed 123 --lake
linux/toolchain/run.sh --low-cpu --mission-test --base-battle --battlefield "$PWD/Field-4P-123-Lake.map" --players 4 --redeploy --naval-support --language zh
```

选“群岛”或用 `--islands`，每名玩家会在不同的岛上开局。2 至 8 人都可以在基地对战中只开海军，用气垫船运兵，电脑也会派兵登陆。
如果没有选过兵种，菜单会给双人群岛图勾选海军，给 3 至 8 人群岛图勾选空军。重新选图时会保留已有选择。
从文件列表打开群岛图时，请在对战设置里检查海军或空军是否开启。关闭迷雾后按 F4，可查看本方基地和船坞的位置。侦察车不能单独渡海。

生成时会检查每个岛的基地、工厂和矿区。各岛都要能靠同一片水面建船坞，岸上还要有平地供步兵上下船。
如果地形不合适，程序会接着试下一个种子，最多尝试 24 次。若都不合适就不写文件。终端会显示实际使用的种子。

```sh
linux/toolchain/run.sh --low-cpu --mission-test --export-map "$PWD/islands.map" --players 2 --seed 113 --islands
linux/toolchain/run.sh --low-cpu --mission-test --base-battle --battlefield "$PWD/islands.map" --naval-support --language zh
linux/toolchain/run.sh --low-cpu --mission-test --export-map "$PWD/five.map" --players 5 --seed 100 --islands
linux/toolchain/run.sh --low-cpu --mission-test --base-battle --battlefield "$PWD/five.map" --players 5 --air-support --language zh
linux/toolchain/run.sh --low-cpu --mission-test --base-battle --battlefield "$PWD/five.map" --players 5 --naval-support --language zh
```

### 自制任务

在“地图文件”选“内置测试地图”，点“自制任务”即可开始。按 F1 或点侧栏的“简报”可看目标。90 个游戏秒内消灭蓝方车辆，守住自己的建筑。可以导出示例，修改单位、建筑、资金、时间和胜负条件，再交给原引擎运行。详见[编辑和测试说明](native/scenarios.md)。

```sh
linux/toolchain/run.sh --mission-test --export-scenario "河口 1.map"
linux/toolchain/run.sh --mission-test --scenario "河口 1.map" --language zh
```

[守卫前哨](examples/outpost.map) 需要拦住南边的第二拨敌军。[守住港口](examples/harbour.map) 加入了飞机、舰船、工程师和建筑护盾。两关都要守到倒计时结束。
[恢复供电](examples/sentry.map) 要派工程师占领中立发电厂，让哨塔消灭侦察车。[训练场](examples/training.map) 要在 90 秒内训练一名步兵。
[护送密信](examples/escort.map) 要在 90 秒内把带信的侦察车送到矿区。护卫车单独到达只会触发提示。
[恢复补给](examples/relief.map) 要在 90 秒内用工程师占领收入站、救护站和维修站。选中工程师，再点目标建筑。

```sh
linux/toolchain/run.sh --mission-test --example training --language zh
linux/toolchain/run.sh --mission-test --example outpost --language zh
linux/toolchain/run.sh --mission-test --example sentry --language zh
linux/toolchain/run.sh --mission-test --example harbour --language zh
linux/toolchain/run.sh --mission-test --example escort --language zh
linux/toolchain/run.sh --mission-test --example relief --language zh
```

已有地图时，可在同目录导出一份引用该地图的任务。把下面的 `河流.yrm` 换成自己的地图名。

```sh
linux/toolchain/run.sh --mission-test --export-scenario 守桥.map --battlefield 河流.yrm
linux/toolchain/run.sh --mission-test --scenario 守桥.map --language zh
```

### 战役和基地设置

战役、自制任务以及单人侦察、生产、空军和海军演练会在开局时读取菜单里的难度，载入存档和回放时沿用当时的难度。读档后修改音量或快捷键，主菜单的默认难度不会改变。
从命令行启动也可以加 `--difficulty easy`、`--difficulty normal` 或 `--difficulty hard`。
例如 `linux/toolchain/run.sh --low-cpu --mission-test --sample-campaign --difficulty hard --language zh`。

“单人游戏 → 战役演练”从第一关开始。左键选中红车，点击金色区域，在 30 个游戏秒内驶入中继站。
到达后按回车进入第二关，选中红车并点击蓝车发动攻击。第二关会保留第一关的中继站状态和资金奖励。
超时或战败后按 R 重来。按 F6 存档后，下次选“继续战役”可读取该进度。

“单人游戏 → 自制战役”可以直接玩三关的“渡口”，也能选择游戏目录里的 `.campaign` 文件。[分支战役](native/scenarios.md#按任务结果选择下一关)可以根据额外目标是否达成，进入不同的后续关卡。
在[自制任务](native/scenarios.md#开场与胜负影片)的 `[Basic]` 中可为每关指定 BIK 或 VQA 开场和胜负影片。也可以[在战斗中触发全屏或侧栏影片](native/scenarios.md#任务途中播放影片)。按 F1 查看本关简报。过关后按回车，进入下一关。按 F6 后可以退出，回来选同一战役、点“读取 F6 存档”。
`--export-campaign DIR` 会在新目录里写入示例和三个可编辑的任务文件。
各关可以使用不同的[战场地图](native/scenarios.md)，也能在外部地图和内置场地之间切换。存档和录像需要保留各关用到的地图。

“单人游戏 → 游戏演练 → 遭遇战设置”会打开原引擎的设置窗口。点“选择地图”可切换“公路”和“矿区”，右上角会显示起点编号。
选“空位”可移除电脑，最多可以加 7 个电脑。队伍栏字母相同的是盟友，横线表示独立作战。起点选问号会自动分配。
可以调游戏速度、初始资金和开局部队，也可以开启补给箱、建筑护盾、收起基地、在盟友旁建造。取消“快速对战”后还要消灭敌方部队才能取胜。
设置窗口使用 800×600，对局使用所选分辨率。进入地图后按 D 展开基地车，按 Tab 在各基地间切换。

按 Tab 或 Shift+Tab 可以逐行切换控件，当前选项有青色边框。空席位只停在选择电脑难度的框里。
方向键调整选项和滑块，空格切换勾选，也能直接点击复选框旁的文字。焦点在“开始游戏”时按回车开局。中文输入法正在选字时，Tab 不会跳走。

点击“开始游戏”后，程序记住速度、资金、开局部队数、快速对战、补给箱、建筑护盾、基地收起和在盟友旁建造。
这些设置单独保存在 Linux 用户配置里，不会更改其他模式的速度。不会保存玩家名、地图、席位或阵营。
点“返回”放弃本次修改。配置目录只读时，修改只对本局有效。

```sh
linux/toolchain/run.sh --low-cpu --language zh --mission-test --engine-skirmish
linux/toolchain/run.sh --low-cpu --language zh --mission-test --engine-skirmish --players 4 --engine-sidebar --resolution 1280x720
```

这里的 `--players` 限制可选起点数，范围为 2 到 8，默认 8。实际参战人数取决于填了多少行。
这两张地图使用项目生成的规则、阵营和单位。“建筑护盾”使用演练里的电厂和护盾。加 `--shields` 可预先勾选，开局前仍可取消。
在“选择地图 → 随机地图”里可以选陆地、湖泊或群岛，设置 2 到 8 个起点、地图大小、矿量和种子。点“生成地图”会返回遭遇战设置，显示新地图和起点。玩家名、空位、阵营、颜色、分队和开局规则都会保留。缩小人数时，超过范围的起点会改成随机。如果要移除电脑，会先让你再点一次“生成地图”确认。

地图存入 `$XDG_DATA_HOME/ra2-decomp/maps`，通常是 `~/.local/share/ra2-decomp/maps`。已有同名普通文件时直接使用，不覆盖内容。撤销本次选择或生成失败后，原地图仍然可选。已生成的文件不会随窗口关闭而删除。用 F6 保存再读档时会自动找到地图。回放这类新录像时，可以选择“自动查找我的随机地图”。也可以在“地图文件”中[单独生成地图](#生成随机地图)。
开局前可在“游戏演练”或“地图文件”勾选“录制对局”。对局中可按 F6 存档，退出后从“单人游戏 → 载入游戏”选回存档。存档和录像保留开局设置，不保存玩家名。

“单人游戏 → 地图文件”里可以先选本地地图或地图包内的一项，再点“浏览文件”下面的“遭遇战设置”。
设置窗口右上角按地形高度、矿区、桥梁和实际基地位置绘制预览。每张图最多列出 8 个不同的有效起点，至少需要两个。
只填部分座位时，仍可选择空位对应的起点。多个基地之间没有陆路时，演练会自动开启空军。
这里用的是演练单位和规则。要用海军运兵登陆，在“地图文件”里选“基地对战电脑”。

```sh
linux/toolchain/run.sh --low-cpu --language zh --mission-test --engine-skirmish --battlefield "$PWD/Field-4P-123.map"
linux/toolchain/run.sh --low-cpu --language zh --mission-test --engine-skirmish --battlefield '地图合集.zip:河口.yrm'
```

设置窗口和开局使用同一次读取的地图。以后读档或回放仍需要这张地图。读档时程序会按文件名查找，位置变了可用 `--battlefield` 指定。回放时要带上 `--battlefield`。

“游戏演练”左上方的“工程师”“护盾”“哨塔”和“原引擎侧栏”也能用于“遭遇战设置”。
生产、飞行和海军演练都可以勾选“读取 F6 存档”或“原引擎侧栏”（`--engine-sidebar`）。读档时不能录制新录像。
使用原引擎侧栏时，按 F1 查看简报。原引擎侧栏默认使用项目生成的图标，也可以[换成本地图标](#在对局里使用自己的建筑和图标)。先点建筑图标下单，完成后再点一次图标，移动鼠标选择位置。
红色表示不能放置，青绿色表示可以放置。步兵和车辆可同时生产，护盾在防御页。

选择“基地对战电脑”可以设置资金、视野、电脑数量和难度。勾选“启用空军”“启用海军”“工程师”“建筑护盾”“启用哨塔”“使用蓝方”或“原引擎侧栏”可改变玩法。
和一个电脑对战，或通过 UDP、串口进行双人基地战时，可在内置地图上勾选“海峡”。两岸没有陆路，海军会自动开启。按 D 展开基地车，在岸边建船坞。用巡逻艇拦截气垫船，或用气垫船运兵登陆。单人对战中，电脑会建船坞并派兵渡海，开启空军后还会派飞机进攻。存档和录像都保留这张地图。联机命令见[海峡对战](net/README.md#海峡对战)。

“开局兵力”可选 0 到 10，默认 0 时每方只有基地车。选 6 会额外得到三辆侦察车和三名步兵，选 5 则是三辆侦察车和两名步兵。按 A 选中作战部队。开局兵力不扣所选资金。
内置地图按人数安排固定起点。外部地图在左侧标出起点编号，每方要选不同的编号。也可从终端启动。

```sh
linux/toolchain/run.sh --mission-test --campaign --language zh
linux/toolchain/run.sh --mission-test --base-battle --starting-units 6 --fog --credits 15000 --difficulty hard --language zh
linux/toolchain/run.sh --mission-test --base-battle --side blue --air-support --shields --language zh
linux/toolchain/run.sh --mission-test --base-battle --players 4 --teams 1 2 1 2 --engine-sidebar --resolution 1280x720 --language zh
linux/toolchain/run.sh --low-cpu --mission-test --base-battle --players 8 --teams 1 2 3 4 1 2 3 4 --air-support --naval-support --engine-sidebar --language zh
linux/toolchain/run.sh --mission-test --base-battle --air-support --engineers --language zh
linux/toolchain/run.sh --mission-test --base-battle --naval-support --engine-sidebar --language zh
linux/toolchain/run.sh --low-cpu --mission-test --base-battle --strait --language zh
linux/toolchain/run.sh --mission-test --production --engine-sidebar --engineers --shields --language zh
```

* `--players` 指基地对战的总人数，默认 2 人。可以选 2 至 8 人，离线时除自己外都是电脑。5 人起自动换用较大的内置地图。
* 联机可在“其中电脑”里选 0 至 6 台电脑，至少留两个真人席位。`--players 4 --computers 2 --teams 1 1 2 2` 表示两名真人组队对抗两台电脑。电脑占用末尾的席位，无需启动额外进程。
* 3 至 8 人局可以在“分队”里选 1 至 4 队或不组队（-）。同队的玩家是盟友。默认各自作战。命令行中 0 表示独立，例如 `--players 3 --teams 4 4 0`。
  命令行用 `--teams` 按席位顺序指定，0 表示独立作战。离线时先写自己，再按编号写各个电脑的队号。
  例如 `--players 3 --teams 1 1 0` 表示和电脑 1 一起对抗电脑 2。至少留一个对手。
  直接用 `--resume` 读档时需指定原来的人数和分队。从“载入游戏”进入会自动恢复这些设置。
* `--credits` 可选 5000、10000、15000、20000、30000、50000，默认 10000。每名真人的初始资金相同，每台电脑的初始资金是真人的两倍。
* 勾选“盟友旁建造”（`--build-off-ally`）后，可以在盟友展开的基地旁放置自己的建筑。例如四人局加 `--teams 1 1 2 2 --build-off-ally`，1 号就能在 2 号基地旁建发电厂。费用从 1 号的资金扣除，电力也供 1 号使用。按 Tab 切换到盟友基地。
* 勾选“基地可搬迁”（`--redeploy`）后，选中已经展开的基地，再点击空地。基地会收起变回基地车，开到目的地后按 D 重新展开。
* 默认摧毁对手最后的建筑和基地车即可淘汰对手。开启“全歼获胜”（`--destroy-all`）后，还要消灭剩余部队。
* “随机补给箱”（`--crates`）会在地图上放置补给箱。让部队开到箱子所在格，就有机会获得资金、修复、晋升、装甲、速度或火力奖励。捡走一个就会在别处补一个。有水面的地图也可能出浮箱。
* `--side red` 或 `--side blue` 选择离线侦察车或基地对战的阵营。默认红方。读档和回放会恢复当时的阵营。
* `--difficulty` 可设置单机或联机基地战中电脑的难度。可选 `easy`、`normal`、`hard`，默认普通。难度会改变电脑的火力和生产时间。
* 要给不同的电脑选难度，在基地设置上方先选“电脑编号”，再选“单独设置难度”。“默认”沿用下面的电脑难度。命令行按电脑顺序填写，例如 `--players 4 --difficulty normal --ai-levels easy default hard`，三台电脑依次为简单、普通和困难。联机时只填写电脑席位。存档和录像会保留这些设置。
* 在“局域网”里选择基地对战。2 至 8 人都能用内置地图，也可选起点足够的外部地图。加入方可以选“按房主设置加入基地战”，选择同一张地图、端口和自己的席位，再点“读取设置并加入”。如果双方都用手动设置，起点顺序、人数、空军、海军等选项都要一致。房主为 1 号，其他人分别选择一个未占用的席位。详见[地址填写和各席位命令](net/README.md)。
* 默认全图可见。`--shroud` 隐藏未探索区域。`--fog` 还会让离开视野的区域变暗，隐藏看不到的敌军。两项只能选一项。

### 移动和建造

* 点击己方基地车或按 D 展开基地。左键点击或拖框选择部队，点地面移动，点敌人攻击，
  右键取消选择。S 停止，G 警戒，X 分散。
* 按住右键拖动可移动视角。在主菜单的“选项”或对局暂停菜单的“游戏设置”里可改滚屏方式。
  “持续滚屏”会在按住右键时沿拖动方向继续移动。“快速滚屏”和“反向滚屏”按每次拖动的距离移动，停手时停止。
  还可以取消勾选“鼠标移到边缘时滚屏”。这些设置只影响自己的视角，联机时也生效。
* 侦察车和步兵可以边走边打。选好部队，按住 Ctrl 和 Shift 再左键点击目的地，部队会在途中主动攻击遇到的敌人。
* 选中车辆或步兵，按住 Q，按顺序点击要经过的地点，松开 Q 后出发。规划路线时可以暂停游戏。
* N 选择下一个单位，Shift+N 选择上一个。T 选取同类单位，U 按剩余生命值选择，Y 按军衔选择。
  Z 将所选部队移到画面中央，Ctrl+F 开始或停止跟随。更改过快捷键时，以游戏选项里设置的按键为准。
* 按 Ctrl 加数字键 1 至 0 编队。按数字键选中编队。侧栏已有同号生产命令时，按 Alt 加该数字键选中编队。
* 基地对战中，A 选中作战部队。Tab 轮流查看各方基地，Home 回到己方基地，End 查看对手起点。
  这些镜头按键在侦察车演练中会定位到各自的车辆。
* M 打开或收起小地图。左键点击或拖动小地图切换视野，右键收起。
  白框表示当前视野，青色表示己方，绿色表示可见的盟友，红色表示已发现的敌军，浅灰紫色表示中立建筑，粉色表示视野内的补给箱。中立建筑易主后会随所属阵营变色。使用原引擎侧栏时，小地图显示在建造页上方。
* 按 1 至 7 或点击侧栏，依次下单建造兵营、工厂、步兵、车辆、矿厂、电厂、矿车。
  等建筑完成后，在绿色轮廓处左键放置。红色表示不能放在这里。
  P 暂停或继续最近点选或用数字键下单的项目，C 取消一项，H 让矿车采矿。
* 启用工程师后，先建兵营，按 8 训练工程师。同时启用空军时改用 0。原引擎侧栏在步兵页显示工程师。
  A 键不会选中工程师。单独选中他后，点击受损的己方建筑进行修复，或点击敌方建筑进行占领。每次行动消耗一名工程师。
  在生产演练里，可修复红方发电厂，再占领蓝方工厂和棕色发电厂。占领工厂后可以生产车辆。
* 启用哨塔（`--defenses`）后，点侧栏末行的哨塔，或在原引擎侧栏的防御页点哨塔图标。
  哨塔造价 200，占 2×2 格，耗电 20。供电正常时自动攻击地面和水面目标。防御建筑有独立的建造队列，可以和发电厂等普通建筑同时开工。
  两座建筑都完成时，先点要放置的建筑图标，再点空地。P 和 C 只影响最近选择的队列。
* 启用建筑护盾（`--shields`）后，建造发电厂。充能完成后按 F 或点侧栏“护盾”，再点己方建筑。
  右键取消。护盾会短暂保护附近建筑，同时让基地停电。侧栏显示停电或充能剩余时间。
  新开单机基地战时，电脑也会用充好电的护盾保护刚遭到敌军攻击的建筑。旧存档、旧录像和联机对局保留原有行为。
  生产演练、对电脑和联机基地战都可以开启，联机玩家的选项需一致。
* 飞行演练和有空军的基地战中，按 8 建停机坪，按 9 造飞机。使用原引擎侧栏时，在建筑页建停机坪，在车辆页造飞机。
* 基地对战勾选“启用海军”（`--naval-support`），内置地图中央会出现湖泊。外部地图保留原地形，需要基地附近有足够的水面才能建船坞。
  海军演练和只开启海军的基地战中，按 8 建船坞，等建好后在水面放置，再按 9 造巡逻艇，按 0 造气垫船。
  同时启用空军或工程师时，舰船排在它们后面。没有数字键的项目可直接点击。原引擎侧栏在建筑页建船坞，在车辆页造船。
  A 会选中巡逻艇，气垫船需单独选择。
  选中步兵或已经驶出工厂并停稳的车辆，点击空位足够的气垫船即可登船。两种单位可同船。
  到岸后选中气垫船，再单击船身或按 Ctrl+D 卸载。按 Ctrl+0 编队后用 Alt+0 选回。
* 选中工厂后点击地面可设置集结点。按 K 进入维修模式，L 进入出售模式，再点目标建筑。右键取消。
* 侦察车和基地对战结束后显示战绩。表中列出各人的开局分队、建造、击毁、损失、剩余资金和原引擎给出的得分，金色菱形表示获胜方。
  按 F2 可在战绩和战场之间切换。Esc 离开。单机未录制时还可以按 R 重新开始。
* 联机时按回车输入聊天消息，再按回车发送，Esc 取消输入。支持中文输入法。局域网中按 Ctrl+回车可给当前盟友发消息，消息带 `[Team]` 标记。串口直连只支持普通聊天。
* 局域网中按 B 后单击战场放置标记，每人最多三个。单击自己的标记，按回车编辑说明，再按回车保存，或按 Delete 删除。盟友也能在小地图上看到标记。
* 局域网对局总人数至少为 3 时，按 F3 可向另一名真人发出结盟邀请。单击玩家或按席位号选择。双方同意后才能共享队内消息和标记。再次选中盟友可解约。F3 或 Esc 关闭面板。
* 联机时房主可用加号、减号给所有人调速。也支持数字小键盘的加减键。默认每秒 15 帧，房主退出后由仍在场且席位号最小的真人接管。
  联机读取每位玩家保存的快捷键、滚屏、音量和音乐设置，不读取各自的单机速度和难度。
  加减键和它们的 Shift 组合留给联机调速。Ctrl、Alt 组合仍可用作其他命令。能打开外交面板时，普通 F3 留给面板。
  这些临时改动不会覆盖单机的快捷键设置。
* 对局、暂停和回放时都可按 F11 截图。可以在快捷键设置里改用 Alt+I 等组合键，长按只截一张。图片从 `SCRN0000.pcx` 起依次编号，保存在
  `${XDG_DATA_HOME:-$HOME/.local/share}/ra2-decomp/screenshots/`，同名文件会跳过。
* 离线时按空格暂停或继续，Esc 打开游戏菜单，R 重开，F12 退出。可以在选项中
  调整游戏速度、音量、音乐和快捷键。联机时 Esc 或 F12 离开，不能单方暂停或读档。

### 存档和读档

联机侦察车和基地战由房主按 F6 保存，各方都要保留自己的存档。续局时到“局域网”设置地址和端口，再点“联机存档”，从列表中选择自己上次的席位和对应帧。再次保存成功会保留上一份。若某位玩家缺少最新档，可选各方都保留的同一帧。“读取 F6 存档”或在原命令后加 `--resume` 默认读取最新档。详见[联机读档说明](net/README.md#保存和继续联机对局)。

从“单人游戏 → 载入游戏”可以打开当前用户的离线存档。列表按保存时间排序，显示模式、存档名和外部文件名。
选一项点“载入或检查”，读档后按空格继续。存档会记住人数、选择的起点、资金、难度、视野和生产选项。
带 `[.sav]` 标记的原版文件只检查信息，不会开始对局。

存档会自动查找“我的地图”里的文件。其他外部地图、任务和战役只记文件名，默认从游戏目录查找。
如果文件已移动或改名，选中存档，点“重选原文件”。读档前会核对关卡内容和规则，选错时保留原存档。
命令行可以用 `--mission-test --list-saves` 查看最后一列的存档 ID，再用 `--mission-test --load-save ID` 载入。
有需要时在后面加 `--battlefield FILE`、`--scenario FILE` 或 `--campaign FILE` 指定原地图、任务或战役。
旧版存档如果没有记录设置，仍可进入原来那种演练后按 F8 或 F10 读取。
离线对局读档前会检查版本、对局类型、压缩块和存档末尾的语音结束标记。检查失败时保留当前对局，可以重选存档。
这些检查无法发现所有单位和建筑数据错误。

* 离线时 F5 快存，F9 快读。F5 存档在关闭演练窗口后清理。
* 开局前几帧和胜负已定时，“保存游戏”按钮不可用，按 F5、F6 或 F7 会显示原因。
  结算时仍能从右上角的“选项”读取已有存档。
* 按 Esc 可打开“保存游戏”“载入游戏”和“删除存档”。这三项与 F7、F8 共用磁盘存档，退出后仍保留。
  删除前要再次点击“确认删除”，按 Esc 可取消。
* F6 写入磁盘，F10 读取。也可以在相同的离线启动命令后面加 `--resume`。
  恢复后游戏保持暂停，按空格继续。每种演练、地图、起点和规则组合有一个 F6 存档。
  续局时请保持空军、工程师、建筑护盾等设置与存档时一致。
  更换中英文界面不影响读档。
* F7 打开存档列表。输入新名字后按回车保存，支持中文和空格，最多 24 个常用汉字。
  选择已有名字后需要再确认一次才会覆盖。按 Esc 可取消。
* F8 列出当前地图和设置的命名存档，最近保存的排在前面。F6 存档单独列在末尾。
  选中后按回车读取，按空格继续。同一战役的各关共用一份列表。

```sh
linux/toolchain/run.sh --mission-test --base-battle --resume --language zh
linux/toolchain/run.sh --mission-test --list-saves
linux/toolchain/run.sh --mission-test --load-save 'ID' --resolution 1280x720
```

用列表每行最后一栏替换 `ID`。外部对战地图改名后可以加 `--battlefield FILE` 指定位置。
给 `--load-save` 加 `--self-test` 只检查能否恢复，打印游戏帧号后退出。对战地图移动或改名后，读档时加 `--battlefield /新目录/新地图名.map` 指向同一张地图。

磁盘存档在 `$XDG_DATA_HOME/ra2-decomp/trials`，通常是
`~/.local/share/ra2-decomp/trials`。引擎使用 `Save_Game` 和 `Load_Game`，
外层 ZIP 包用于检查内容和版本。只读取自己保存的进度。`RA2_CONFIG_READONLY=1`
会禁止写入或删除磁盘存档及修改用户设置，仍可通过菜单、F8 或 F10 读档。

### 录制和播放

在“游戏演练”或“地图文件”页面勾选录制，再开始单人侦察车、挑战电脑、生产、飞行、海军演练或基地对战电脑。
基地设置里也能更改录制开关。录制中不能读档或重开，按 F12 结束录制，正常结束后文件才会出现在列表里。
在“单人游戏”或“自制战役”勾选“录制新开始的战役”，可以把连续几关录到同一个文件。录制时过关后按回车继续，回放时会自动换关。录制中途退出会保留已玩过的部分。若尚未走过一帧，不会生成空录像。从存档继续时不能录制。

局域网和串口对局都能录制。侦察车对战在联机页勾选“录制对局”，基地对战在基地设置里勾选。每位玩家可以单独决定是否录制。菜单生成的文件名以席位结尾，例如 `-P2.rec`。回放时默认跟随录制者的视角，其他玩家无需上线。录像不含聊天、地图标记、网络地址或串口名。

“多媒体 → 游戏录像”按时间列出 `$XDG_DATA_HOME/ra2-decomp/replays` 下的录像，默认在
`~/.local/share/ra2-decomp/replays`。选择录像后点击播放。“浏览文件”可以打开其他目录里的 `.rec` 文件。
外部地图、任务或战役录制的录像还会提示选择原文件，这一步也可以点“浏览文件”。
方向键可以移动回放镜头，也可按 M 展开小地图，在图内点击或拖动。按 V 回到录制者的视角。暂停时也可以移动镜头，视野仍受录制者的战争迷雾限制。

空格暂停或继续，加号和减号调整回放速度，按英文句点键 `.` 前进一帧后暂停。Esc 或 F12 退出。联机对局分出胜负后会显示战绩，按 F2 可在战绩和战场之间切换。录像保存游戏操作与设置，不能当视频文件播放。

```sh
linux/toolchain/run.sh --mission-test --base-battle --fog --record-file "$PWD/match.rec"
linux/toolchain/run.sh --mission-test --replay-file "$PWD/match.rec"
linux/toolchain/run.sh --mission-test --sample-campaign --record-file "$PWD/crossing.rec"
linux/toolchain/run.sh --mission-test --replay-file "$PWD/crossing.rec"
```

命令行录制不会覆盖已有文件。回放时不必再传难度、资金和起点。若用过外部地图，请在回放命令后加
`--battlefield FILE`。新录制的个人随机地图对局可以省略这个参数。录像只记下生成设置，播放时在个人地图目录查找原图，并核对录制时的地图和规则。地图移走后可以手动选图，旧版录像仍需指定地图。
自制任务用 `--scenario FILE`，自制战役用 `--campaign FILE`。录像不会保存源文件，回放需要原来的地图、战役各关和规则。

## 其他独立测试窗口

以下参数不带 `--mission-test`。这些窗口可以单独检查地图、寻路、战斗、工厂和电脑玩家的代码。
操作和存档格式与上面的演练不同。

| 参数 | 能做什么 |
| --- | --- |
| `--production` | 建造、采矿、发电、维修和出售，详见[操作、存档和音效](simulation/production/README.md) |
| `--skirmish` | 从建造场出发与电脑交战。摧毁对方建造场取胜 |
| `--encounter` | 车辆与步兵交战。左键移动，右键或 A 攻击，S 停止，空格暂停，R 重开 |
| `--host Field`、`--join Field` | 在两个终端启动，双方各控制一个单位。可设置房间名 |
| `--terrain` | 在小地图上修改高差，观察步兵寻路 |

### 试走一条路线

运行 `linux/toolchain/run.sh --terrain`。

程序用原来的 `MapClass` 创建 940 个格子，其中 507 个位于可操作区域。
A 是起点，B 是终点，黄色菱形是山口。绿色表示步兵从起点能到达的区域。
蓝色为水面，棕色为高地，灰色为与起点不连通的平地。

| 操作 | 结果 |
| --- | --- |
| 回车 | 让步兵按当前起终点行走，再按一次停止并回到起点 |
| 左键 | 升高或降低一个格子 |
| 中键、右键 | 分别设置起点、终点 |
| 空格 | 打开或封闭默认山口 |
| R、Esc | 分别重置地图、退出 |

`Test_Cell_Walk` 给出估算距离，`Find_Path` 给出逐格路线。窗口分别显示
这两个值。初始路线有 14 步，封闭山口后无路可走。在 (17,18) 再开一条
通道，估算为 10，实际路线有 9 步。移动时使用 `InfantryClass` 接受目的地，
每帧读取 `WalkLocomotionClass` 计算的坐标。这里没有运行战斗、电脑玩家和整局游戏逻辑。

## 使用已有的游戏文件

用 `--tools` 打开 Linux 工具页，点“游戏文件”，再点“更换目录”。选中安装目录或在上方粘贴目录路径，点“使用此目录”。
如果通过 Steam 安装，也可点“查找 Steam 游戏”。有多个安装目录时，重复点击可逐个查看。点“使用此目录”前不会切换。
菜单会重新打开这个目录的资源，重启后也会记住它。“重新检查”可以刷新文件列表，“恢复启动目录”会清除记住的目录。
列表分组显示原版和资料片的配置、界面图片、调色板、地形、单位图片包、地图、影片、音乐和音效。括号中是找到文件的资源包。检查只覆盖列出的项目，部分资源可以缺省，无法据此判断整个游戏能否启动。

Linux 主菜单可以读取安装目录里的界面图片。目录中的独立文件优先于 MIX 包里的同名文件。没有合适的图片时仍可使用文字菜单。

* 背景优先用 `MNSCRNL.SHP` 的 800×600 布局，其次用 `MNSCRNS.SHP` 的 640×480 布局。两者都读取第一帧和 `SHELL.PAL`。
* 分开的侧栏和底边从 `SDTP.SHP`、`SDBTNBKGD.SHP`、`SDBTM.SHP`、`LWSCRNL.SHP` 或 `LWSCRNS.SHP` 拼合。侧栏底纹使用 `SHELL2.PAL`。
* 主菜单按钮读取 `SDBTNANM.SHP` 和 `SDBTNANM.PAL`。缺少正常或按下时的图像时保留默认按钮。可在“多媒体 → 图片”查看这些文件。

切换目录或点“重新检查”时，菜单和新对局会重新读取游戏目录里的 `RA2MD.INI` 和 `KeyboardMD.ini`。
用户在 Linux 上保存的设置优先。在只读模式下，本次确认的设置仍会带进对局，退出程序后失效。
命令行指定的难度、存档和录像记录的难度优先于菜单设置。联机速度仍由房主控制。

保存的目录只用于菜单和从菜单开始的对局。`--game-dir` 优先，单独指定它不会修改已保存的选择。
若已保存的目录不可用，默认入口会继续自动查找，`--tools` 改用启动目录。启用 `RA2_CONFIG_READONLY=1` 时，手动切换目录只在本次启动有效。
命令行直接运行对局、地图预览或安装检查时，用 `--game-dir` 指定目录。

原引擎的 `RawFileClass` 在 Linux 上用 `flock` 控制文件共享。多个游戏进程可以同时读同一个文件。只要还有进程在读，其他游戏进程就不能写入或删除它。写入时其他游戏进程也不能打开该文件。这些限制只对使用相同锁的程序有效。

下例中的目录和文件名要换成本机实际存在的名称。地图可以是单独的 MAP、MPR、YRM，
也可以是 MMX、YRO 地图包或 ZIP 合集。查找地图和存档时优先使用大小写完全相同的名字。找不到时，再忽略大小写查找，包括带重音的拉丁字母和西里尔字母。若有多个候选，请填写准确的大小写。

```sh
linux/toolchain/run.sh --game-dir /path/to/game --check-data
linux/toolchain/run.sh --game-dir /path/to/game --check-install
linux/toolchain/run.sh --game-dir /path/to/game --check-startup
linux/toolchain/run.sh --low-cpu --language zh --game-dir /path/to/game --list-resources
linux/toolchain/run.sh --game-dir /path/to/game --list-content
linux/toolchain/run.sh --game-dir /path/to/game --language zh --tools
linux/toolchain/run.sh --game-dir /path/to/game --check-map example.yrm
linux/toolchain/run.sh --game-dir /path/to/game --terrain example.yrm
linux/toolchain/run.sh --game-dir /path/to/game --skirmish example.yrm
linux/toolchain/run.sh --game-dir /path/to/game --host Field --battlefield example.yrm
linux/toolchain/run.sh --game-dir /path/to/game --mission-test --base-battle --battlefield example.yrm --starts 2 1
```

* `--find-game` 只列出本机 Steam 登记的《红色警戒 2》和《尤里的复仇》安装目录，每行一个绝对路径。
  检查当前用户的 Steam、Flatpak Steam 和库索引里列出的其他位置。只读取库索引和游戏安装清单，不会改设置。
  找到返回 0，没有找到返回 1。它不检查安装内容是否齐全。其他版本仍可用 `--game-dir` 手动指定目录。
* `--check-data` 检查部分 MIX 包、嵌套文件、CSF 文本和 INI 配置。INI 中至少要有一个能读到配置项的节。检查通过不代表文件齐全。`--list-content` 列出可用的对战模式（含合作模式）、地图、影片、图片、模型、存档和用户录像目录中的 `.rec` 录像。
* `--list-resources` 打印“游戏文件”页的检查结果。每行依次是文件名、状态、类别、所在位置，用制表符分隔。
  `.` 表示独立文件，`-` 表示没找到，`RA2MD.MIX:CACHEMD.MIX` 表示嵌套的资源包。打开目录就能列出缺项，不需要显示器。
  它会读取 MIX 目录、检查列出的 SHP 首帧和调色板，并确认音效索引 `AUDIO.IDX` 和数据 `AUDIO.BAG` 是否在同一个包内或同为独立文件。不会播放所有音效或逐张检查包内图片。
* `--check-install` 用原引擎读取语言、规则、美术、电脑配置、战役、对战模式、地图、影片包及声音列表，
  在内存里绘制启动画面。对各战役首关和已登记的遭遇战地图试读首字节。战役首关不可读，或登记了遭遇战地图却没有一张能读时，会报告错误。检查不会解析整张地图。
  这个命令不启动对局。遇到多个规则文件时检查默认的 `RULESMD.INI`，不会弹出选择窗口。
  会检查 `CONQMD.MIX`、`CONQUER.MIX`、`CAMEOMD.MIX` 和 `CAMEO.MIX` 的文件目录，缺少或无法读取时会报告对应文件名并返回 8。
  检查通过只说明这些包的目录可读，尚未逐个解码其中的图片。缺文件时请核对游戏目录以及其中的 `MixFiles/` 子目录。
* `--check-startup` 会打开窗口，使用原引擎检查游戏光盘。检查通过后调用 `Init_Game`，不进入对局。
  缺少或损坏的 `RA2MD.CSF` 返回 4，取消插盘提示返回 5，初始化失败返回 6。已测试缺少文件和取消提示，尚未用实盘测试成功启动。
* 程序启动时会查找已挂载且只读的 ISO 9660 和 UDF 光盘，从 D 盘起分配盘符。
  普通文件夹不作光驱。没有实盘时，原来的插盘提示可以取消。
* 浏览地图、对战模式和影片时，程序优先读取带 `MD` 的配置文件。缺少对应文件时分别读取
  `RA2.CSF`、`BATTLE.INI`、`MPMODES.INI`、`MISSIONS.PKT` 或 `ART.INI`。只列出能找到的内容。
* 游戏目录下单独安装的 `BATTLEMD*.INI` 扩展战役也会列出已有的首关地图，即使没有主战役索引。
* “地图文件”和 `--list-content` 还会从 `MISSIONMD.INI` 读取后续关卡，缺少时读 `MISSION.INI`。
  只列出本机目录和已打开的 MIX 包里能找到的地图。标题优先取 `UIName` 的翻译，缺少时读 `Name`。
  选中地图后，列表下方会显示 `Briefing` 或 `LSLoadBriefing` 对应的简报。可滚动阅读。
  引擎读取战役时，F1 简报也按这个顺序查找。加载画面使用 `LSLoadMessage` 和 `LSLoadBriefing`。
  缺少阵营配色时用白字，缺少背景图或对应的调色板时保留文字。
  这些信息用于浏览任务。用地图开始演练时，仍使用演练的单位和任务规则。
* `--map FILE` 显示地图自带的预览图，可用 `--map 'maps.mix:local.mix:example.yrm'`
  指定包内文件。`--check-map FILE` 读取地图格子、覆盖物和玩家起点。
* `--terrain FILE` 显示可平移和缩放的等距地图。方向键移动，滚轮或加减号缩放，
  Home 复位，O 切换物体，H 切换高差，T 切换地形图块。目录中有相应资源时会绘制
  TMP 地形、SHP 建筑和树木、VXL 车辆等。缺少资源时使用示意图。
* `--mission-test` 的侦察车对战、基地对战和联机模式可以带 `--battlefield FILE`，
  例如 `--battlefield 'levels.yro:ridge.map'`。`--starts 2 1` 让玩家选第二个起点、电脑选第一个。
  `--players 4 --starts 3 4 1 2` 依次给玩家和三个电脑分配起点。联机时按席位顺序填写，默认从 1 开始依次分配。
  起点没有足够的平地时，基地车会在同一片可通行的陆地上就近选址，程序会打印实际位置。隔海的地基即使更近也不会被选中。
  如果地图把起点放在无法通行的地块或孤立山尖上，程序仍选最近的平地。只有一格且四周没有陆地的小岛不能展开基地。
  基地战会读取普通矿和富矿的位置及数量，富矿的单位价值是普通矿的两倍。基地车展开处留出空地。
  没有可达矿区时使用演练矿区。地图带有配套的地形 INI 和 TMP 时，水面和岩石会阻止陆军通行。
  查看地形、设置基地和进入对局时，程序都优先使用地图所在目录的地形文件。使用 ZIP 或 YRO 时，查找最外层地图包所在的目录。如果没有读到任何匹配的地形，再到 `--game-dir` 指定的目录查找。不同目录的地块编号不会混用。
  例如，地图可以放在下载目录，运行 `linux/toolchain/run.sh --game-dir /path/to/game --mission-test --base-battle --battlefield "$HOME/Downloads/River.yrm"`。
  同一目录有两份地形配置时会优先读取 `*MD.ini`，缺少该文件时再读取普通 `.ini`。两个目录都没有地形文件时，只能根据高度估计斜坡。
  如果选中的地形目录里还有对应的 ISO 调色板，演练会直接显示能读到的 TMP 图块。例如温带地图可从
  `TEMPERAT.MIX` 读取 `TemperatMD.ini`、`ISOTEM.PAL` 和 `.tem` 文件。
  缺少图块的格子仍使用生成的图像。缺少调色板只影响显示，不改变能否通行。
  已支持低桥和高桥，车辆可以上桥，桥下是陆地时也能从桥下经过。
  选择起点时会检查包括斜向在内的八个方向。如果起点之间没有陆路，侦察车和纯陆军对局会提示无法通行。
  基地战可勾选“启用空军”或加 `--air-support` 在分隔的岛上开局。每个基地都会在自己的岛上选展开位置。
  2 至 8 人对局也可只勾选“启用海军”（`--naval-support`），用气垫船渡海。外部地图需要没有桥，各基地都能在同一片水域建船坞，
  附近还要有可供步兵集合和登陆的平地。电脑会在自己的岛上集结，向敌方基地运兵。联机时每位玩家指挥自己的舰船。
  关闭迷雾后，按 F4 查看自己这一岸的建造位置。外部地图无需勾选内置地图的“海峡”。
  也会根据地图记录生成树木和部分可驻军民房，跳过与桥梁、矿区或基地重叠的位置。
  在外部地图的“基地设置”里勾选“中立设施”会一并启用工程师。也可以用下面的命令开局。

  ```sh
  linux/toolchain/run.sh --low-cpu --mission-test --base-battle --battlefield example.yrm --engineers --tech-sites --language zh
  ```

  选中工程师，点地图上的收入站、救护站或维修站即可占领。设施分别增加资金、治疗步兵和修复车辆。
  程序保留原坐标与受损程度，使用演练的建筑图和规则。只读中立方的完整记录，跳过没有 2×2 平地的位置。
  该选项默认关闭。录像、存档和跟随房主的对局会自动恢复选项。

  如果地图在桥头标有中立维修屋（`CABHUT`），屋顶会显示扳手。维修屋占一格，不能与车道或其他建筑重叠。
  选中侦察车，按住 Ctrl 点击桥面，持续开火可切断道路。把工程师送入桥头的维修屋可以恢复通行，工程师会离开队伍。
  普通高桥和木制高桥使用各自的图块和桥面方向。断桥状态会写入存档。

  选择“单人游戏 → 示例任务 → 河谷交锋”，或在便携包中执行 `./play-river`。按 D 展开基地车，按 1 建兵营，点空地放下后按 8 训练工程师。
  从源码目录运行可以用下面的命令。地图和单位图片随程序提供，无需原版数据。

  ```sh
  linux/toolchain/run.sh --low-cpu --language zh --mission-test --river
  ```

  F5 快存只在本次演练中有效。想下次继续，按 F6 保存，再到“单人游戏 → 载入游戏”选择存档，或在同一条命令后加 `--resume`。从列表读档和播放录像时程序会自动找到内置地图。
  同机双人对战时，在两个终端运行上面的命令，房主追加 `--host`，另一方追加 `--join --use-host-rules --seat 2`。跨机对战还需分别配置[双方的局域网地址](net/README.md)。两端都要有这张内置地图。

  想单独保存并修改地图，可在新目录中生成地图和地形文件，再用 `--battlefield` 打开。

  ```sh
  python3 -B linux/native/bridge_sample.py ./my-river
  linux/toolchain/run.sh --low-cpu --language zh --mission-test --base-battle --engineers --tech-sites --starting-units 1 --battlefield "$PWD/my-river/RIVER.MAP"
  ```
  在基地战中选步兵点击中立民房可进驻，一栋最多 3 人。选中已驻军的民房，再点一次或按 Ctrl+D 撤出。
  按住 Ctrl 点击树木可命令部队强制攻击。
  程序逐种查找树木和民房的 SHP 图像。地图目录里的图片优先，缺失、损坏或占地不符时，继续从 `--game-dir` 指定的目录查找该种图片。每张图片使用所在目录的调色板。
  图像名取自本地的 `RULESMD.INI` 和 `ARTMD.INI`，也支持不带 MD 的文件。树木需要对应气候的 ISO 调色板，
  民房需要 2×2 地基和 UNIT 调色板，设置 `TerrainPalette=yes` 的民房使用 ISO 调色板。
  树木或民房的某一帧没有阴影时，仍会画出主体和其他帧的阴影。缺少主体、阴影数据损坏或缺调色板时沿用演练图。更换这些图片不会改变单位属性、建筑占地或录像内容。
* `--production FILE` 需要至少一个起点，`--skirmish FILE`、`--encounter FILE`
  和联机的 `--battlefield FILE` 需要至少两个起点。菜单中的“地图文件”也能选这些模式。
  程序读入地图地形和起点，使用测试规则。缺少地形定义时会提示改用测试地面。
  选图不执行这张地图原有的战役脚本，也不会自动载入完整阵营科技树。
* 在“多媒体 → 图片”点“查看图片”打开 SHP 或 PCX。按左右键逐帧查看，空格播放或暂停。
  也可打开使用 `.TEM`、`.SNO`、`.URB`、`.DES`、`.UBN` 或 `.LUN` 后缀的 SHP。
  列表会检查帧数据，跳过同后缀的地形块。看图时优先使用对应气候的 UNIT、ISO 调色板。
  用加减键缩放，W、A、S、D 平移，Home 恢复适合窗口的大小，Esc 返回。F11 保存的 PCX 截图可直接打开。
  支持 8 位带调色板和三平面 RGB 的 PCX，支持未压缩和 RLE 数据。
* SHP 的 0 号色透明，B 切换背景。默认按原顺序查看全部帧。对于前半是图像、后半是阴影的文件，
  按 H 把阴影叠在对应图像下方，再按 H 恢复逐帧显示。只有偶数帧的 SHP 才有此选项。
* 查看 SHP 时优先从图片所在的目录或包中寻找同名 PAL、UNITTEM.PAL、ISOTEM.PAL 等文件，
  60×48 图标优先选 CAMEO.PAL，再查游戏目录及已加载的 MIX。按 P 切换不同的调色板。
  找不到调色板时用灰度显示。用 `--palette` 可以指定一份 768 字节的 6 位调色板，文件无效时报告错误。
  图片列表包括独立文件以及从 ART、RULES 和本地 TRIALART.INI 识别出的文件，不会列出包中所有未知名称。

```sh
linux/toolchain/run.sh --low-cpu --language zh --image "$HOME/.local/share/ra2-decomp/screenshots/SCRN0000.pcx"
linux/toolchain/run.sh --low-cpu --image "$HOME/图片/样例.shp" --palette "$HOME/图片/样例.pal"
linux/toolchain/run.sh --low-cpu --game-dir /path/to/game --image 'sprites.mix:local.mix:EXAMPLE.SHP'
```

* 在“多媒体 → 体素模型”选择游戏目录中的 VXL，或点“浏览文件”选择其他目录的模型，再点“查看模型”。
  命令行可用 `--voxel "$HOME/模型/样例.vxl"`。外部文件只配对同目录同名的 HVA，没有 HVA 时显示静态模型。
  程序先在模型目录里找 `VOXELS.VPL` 和 `UNITTEM.PAL`，两者都找不到时再查游戏目录和资源包。
  没有外部颜色表时使用 VXL 内置的调色板。左右键转向，上下键切帧，空格播放或暂停，S、Z、L 分别开关阴影、深度和光照。
* 在“多媒体 → 播放影片”选择游戏目录中的影片，也可以点“浏览文件”从其他目录打开 BIK 或 VQA。
  命令行用 `--movie INTRO.VQA` 按文件名搜索游戏目录和影片包，或用 `--movie "$HOME/Videos/开场.bik"` 打开指定文件。
  程序也能播放嵌在多层 MIX 包里的 BIK 和 VQA 影片，只读取目录中标明的影片范围。
  使用文件路径时只读这份文件，打开失败时不会改播游戏目录里的同名影片。
  影片超过 800×600 时按比例缩小并居中，空出的区域显示黑色。BIK 使用 `BinkHandle` 和 FFmpeg，
  VQA 使用原引擎的 `VQAClass`，不依赖 FFmpeg。
  播放 BIK 时，程序在 `PATH` 列出的绝对目录里找 `ffmpeg`，找不到时再试编译时记录的位置。
  也可指定 `RA2_FFMPEG=/opt/ffmpeg/bin/ffmpeg`。这个变量优先级最高，必须是可执行文件的绝对路径。
  SDL3 输出声音，空格暂停，Esc 退出。打开外部影片时，先在影片目录中查找 `SubtitleMD.txt`、`Subtitle.txt` 的对应段落，再到游戏目录和资源包中查找。
  字幕用 UTF-16LE 编码，格式见[开场与胜负影片](native/scenarios.md#开场与胜负影片)。播放器优先使用 `GAME.FNT`，没有字体文件时使用菜单字形。
  字幕可以在不同行同时出现。新字幕只替换同一行的旧文字。
  影片音量使用“语音”设置。命令行播放也按用户配置、游戏目录 `RA2MD.INI`、默认值的顺序选择音量。
  菜单中的“多媒体”也能选择音乐、语音和音效。对局会读取 `--game-dir` 下 `THEMEMD.INI` 或 `THEME.INI` 登记的[本地曲目](audio/README.md)。
  音乐包 `THEMEMD.MIX` 和 `THEME.MIX` 可以放在游戏目录或它的 `MixFiles/` 子目录。两处同名时优先使用游戏目录里的包。音乐包和音效包有同名曲目时优先使用音乐包。
  建造完成、资金不足等事件可播放 `EVAMD.INI` 或 `EVA.INI` 中同名的本机语音。找不到对应阵营的 WAV 时用合成提示音。菜单试听和对局音效都可使用 `SOUNDMD.INI` 或 `SOUND.INI` 中列出的本地 WAV 或音效包里的样本。先读同名 WAV，损坏或格式不支持时再查音效包。没有音频设备时静音运行。
* 在“单人游戏”的存档列表里打开带 `[.sav]` 标记的条目，或点“浏览 .sav 文件”选择其他目录的文件。
  详情页显示存档名称、保存时间、阵营、战役、关卡和版本。点“检查存档”再检查压缩数据。
  `--check-save FILE` 也会执行完整检查。两种方式都只读，不会加载存档里的游戏对象。
  Windows 存档与本项目的 Linux 存档版本不同。检查通过不代表可以在 Linux 上接着玩。

### 选择演练美术

进入“游戏文件”，选好游戏目录，点“单位美术”。左栏选单位，右栏选本机图片或模型。点“预览”查看，按 Esc 回来。
点“选用此图”或双击一项可以更换该单位的外观。“用演练自带图”只恢复当前单位。改好后点“应用”保存，按 Esc 或点“返回”放弃本次修改。
第一次变更时会保留本机 `TRIALART.INI` 中其他单位的选择。同一单位原先指定的独立图标、施工图和阴影选项会随之重置。

也可以在“游戏文件”点“选择美术配置”，从其他目录选一份不超过 64 KiB 的 INI。
程序按当前游戏目录保存其中的图片、模型和阴影选项，原文件移动后仍然有效。重新选择可以更新设置，导入失败时保留上一次的选择。
游戏目录只读也能用。点“恢复默认美术”会清掉这个目录的选择。

只想这次使用某份配置，可以加 `--art-config`。相对文件名以运行命令的目录为准。

```sh
linux/toolchain/run.sh --low-cpu --language zh --game-dir /path/to/game --mission-test --production --art-config "$HOME/美术.ini"
```

每次只用一份配置。命令行指定的文件优先，接着是这个目录在菜单里保存的选择，再是游戏目录顶层的 `TRIALART.INI`。
如果都没有，使用演练自带的图片。地图、MIX 包、录像和联机对手不能指定美术配置。自动测试忽略菜单保存的选择。

要找出能用的单位，执行以下命令。便携包里可用 `./ra2 --low-cpu --game-dir ./examples/units --list-unit-art` 试一下。

```sh
linux/toolchain/run.sh --low-cpu --game-dir /path/to/game --list-unit-art
```

程序按演练默认的温带和阴影设置检查每种图像，列出可用的规则类型名、ART 节名、文件名和对应角色。
例如 `Walker=BEACON` 表示可以把这一行写在美术配置的 `[UnitArt]` 下。要改工程师的外观，就把左边换成 `Fixer`。
`partial` 表示步兵只有列出的动作可用，其他动作会显示自带图像。`foundation=unspecified` 表示文件未声明建筑占地。
体素模型需要能读取匹配的 VXL 和 HVA，列表只显示可加载的炮塔、炮管。检查不会修改文件。
图像没有对应的 INI 项时，可用 `--list-content` 查文件名，再按下面各节单独指定。

以下 `[UnitArt]` 里的名称都是例子，需换成自己的文件中的名称。

```ini
[UnitArt]
Post=Quarters
Walker=Operator
Probe=Spotter
Kite=Survey
```

例如 `RULESMD.INI` 的 `[Quarters]` 写了 `Image=Bunks`，程序就到 `ARTMD.INI` 中读 `[Bunks]` 的 `Image`、`Buildup`、`Cameo` 等项。
如果规则里没写 `Image`，就直接查 `[Quarters]`。找不到带 MD 的文件时分别尝试 `RULES.INI` 和 `ART.INI`。
这些文件可以在本机的 MIX 包里。图片和模型名限 1 到 24 个英文字母、数字、下划线或短横线，不填目录或后缀。
下方各节可以单独指定建筑、步兵、模型和图标，优先于 `[UnitArt]`。
换图不会导入原版单位属性、造价、武器或科技树。

### 在对局里使用自己的建筑和图标

以下命令会在新目录中生成自制的基地、兵营、施工动画和侧栏图标。目录已经存在时脚本会退出，不覆盖原文件。

```sh
python3 -B linux/native/outpost_art.py ./my-buildings
linux/toolchain/run.sh --low-cpu --game-dir ./my-buildings --mission-test --production --language zh
```

按 1 建兵营，等建筑完成后，在绿色轮廓处左键放置。加上 `--engine-sidebar` 可用原引擎侧栏。
普通侧栏在名称前显示缩略图，原引擎侧栏显示 60×48 的图标。图标底部 12 行留给名称。

同一份美术配置可以同时写建筑、图标、步兵、车辆和飞机。图片名不带扩展名。
例如，下面的配置只换基地和兵营。

```ini
[BuildingImages]
Hub=OUTPOST
Post=BARRACK
[BuildingBuildups]
Hub=BUILDUP
Post=BUILDUP
[Cameos]
Hub=HUBICON
Post=POSTICON
```

* 建筑名及占地为 `Hub` 基地、`Post` 兵营、`Power` 发电厂、`Pad` 停机坪、`Watch` 哨塔、
  `Revenue` 收入站、`Clinic` 救护站、`Garage` 维修站（均 2×2），`Plant` 精炼厂、`Dock` 船坞（3×3），`Works` 工厂（5×3）。
* `[BuildingImages]` 读取同名 SHP 的正常帧和可选受损帧。`[BuildingBuildups]` 按建造进度选择帧，出售时倒放。
  默认偶数帧的后半部分为阴影。没有阴影的双帧图可在 `[BuildingShadows]` 写 `Post=no`，该建筑施工图也按无阴影读取。
  建筑画布最大 360×384，使用 `UNITTEM.PAL`，16 到 31 号色随所属阵营变化。
* 图片名也可填写本地 `ARTMD.INI` 或 `ART.INI` 的节名。程序读取该节的 `Image`、`Theater`、`NewTheater`、`Buildup` 和 `TerrainPalette`。
  `Theater=yes` 时，主体和 ART 指定的施工图都用温带后缀 `.TEM`。否则按 `NewTheater` 选择 SHP。
  若 `TerrainPalette=yes`，使用 `ISOTEM.PAL`。建筑、施工和步兵的阴影帧为空时，只跳过该帧的阴影。
  如该节写了 `Foundation`，必须与演练占地一致。单独指定的施工图优先。
* `[Cameos]` 读取 SHP 第一帧和 `CAMEO.PAL`。除可建造的建筑外，还支持
  `Walker` 步兵、`Fixer` 工程师、`Probe` 侦察车、`Collector` 采矿车、`Constructor` 基地车、
  `Kite` 直升机、`Launch` 巡逻艇和 `Ferry` 气垫船。图标只出现在对应的生产按钮上。
* 图片和调色板可单独放在游戏目录，或放在本机的 MIX 包中。要启用替换，先[选择演练美术](#选择演练美术)。
  缺图、调色板不全或尺寸不符时保留演练图。换图不改变建筑属性、建造时间、存档或回放，联机时双方可使用不同图片。

### 一次试用全部演练图片

以下命令会新建一个目录，写入演练用的 11 种建筑、2 种步行机械、5 种车辆和舰船、1 架飞机，以及生产图标和施工动画。目录已存在时会报错，不会替换里面的文件。

```sh
python3 -B linux/native/sample_art.py ./my-art
linux/toolchain/run.sh --low-cpu --game-dir ./my-art --list-unit-art
linux/toolchain/run.sh --low-cpu --game-dir ./my-art --mission-test --example harbour --language zh
linux/toolchain/run.sh --low-cpu --game-dir ./my-art --mission-test --base-battle --defenses --language zh
```

便携包已附带这套自制图，使用 `--game-dir ./examples/combined` 就能试。这里的 `RULES.INI` 只列出示例单位，方便菜单选图。请将这个目录和原版游戏目录分开。

### 在对局里使用自己的步兵和飞机

用下列命令生成两种步行机械和一架双尾飞机。“守住港口”里能看到工程师和飞机，“恢复补给”里有步兵和工程师。

```sh
python3 -B linux/native/unit_art.py ./my-units
linux/toolchain/run.sh --low-cpu --game-dir ./my-units --mission-test --example harbour --language zh
linux/toolchain/run.sh --low-cpu --game-dir ./my-units --mission-test --example relief --language zh
```

把下面的内容加入美术配置，将等号右侧换成本地图片或模型名。

```ini
[InfantryImages]
Walker=BEACON
Fixer=MENDER
[AircraftModels]
Kite=TWIN
```

* `Walker` 是步兵，`Fixer` 是工程师。两者使用 SHP 和 `UNITTEM.PAL`。支持 192×192 以内的画布。
  `ARTMD.INI` 或 `ART.INI` 里的 `Image` 可以指定其他文件名，`Sequence` 指向动作所在的节。
  `Walk=16,6,6` 表示行走动画从第 16 帧开始，每个方向 6 帧，换一个方向增加 6 帧。帧号从 0 开始。
  没写 `Sequence` 时，可用单帧图或按八个方向各放一帧。八方向的顺序按原引擎的朝向表决定。
* 动作表按图像本体的帧数计算。偶数帧 SHP 默认后半是阴影，未给动作表的 8 帧图默认无阴影。
  没有阴影的动画请在 `[InfantryShadows]` 里写 `Walker=no` 或 `Fixer=no`，也可以在图像节写 `NoShadow=yes`。
  找不到某个动作或帧号无效时，那个动作继续使用演练图。行走速度、射击时间仍由原引擎计算。
* `Kite` 使用同名 VXL 机身和 HVA 动画，两者的图层数要一致。机身随飞机的飞行姿态旋转，阴影使用第一层。
  在“多媒体 → 体素模型”可以单独查看 `TWIN.VXL`。查看步兵动作时，在“多媒体 → 图片”选 `BEACON.SHP`，按 H 合并阴影。
* 步兵和建筑共用本地的 `UNITTEM.PAL`，合用两份素材时请检查颜色。联机对手不需要安装相同图片。读档或回放时可以换图。

### 在对局里使用自己的车辆模型

下面的命令在新目录生成一辆示例侦察车，然后用它开始演练。目录已存在时，生成脚本会退出，保留原文件。

```sh
python3 -B linux/native/rover_model.py ./my-rover
linux/toolchain/run.sh --low-cpu --game-dir ./my-rover --mission-test --language zh
```

可在美术配置中只填写想替换的车型。

```ini
[VehicleModels]
Probe=ROVER
```

左边可用 `Probe`（侦察车）、`Collector`（采矿车）、`Constructor`（基地车）、`Launch`（巡逻艇）和 `Ferry`（气垫船）。
右边写文件名主体，限 1 到 24 个英文字母、数字、下划线或短横线。
车身需要 `ROVER.VXL` 和层数相同的 `ROVER.HVA`。炮塔可另放 `ROVERTUR.VXL` 和 `ROVERTUR.HVA`，
有炮塔后还能添加 `ROVERBARL.VXL` 和 `ROVERBARL.HVA`。部件使用同一套颜色，16 到 31 号色随玩家变化。

模型、动画以及可选的 `VOXELS.VPL` 光照表和 `UNITTEM.PAL` 调色板可以放在游戏目录或它的游戏资源包中。
没有外部颜色表时，程序读取车身内置的调色板。车身、动画或所需颜色无法读取时，该车型仍显示原来的平面图。
美术配置只在本机生效，读档、回放和加入联机都可以换用自己的配置。

## 自动测试

```sh
linux/toolchain/run.sh --self-test
linux/toolchain/run.sh --mission-test --self-test --language zh
linux/toolchain/run.sh --skirmish --self-test
ctest --test-dir build/game32 --output-on-failure -j1
```

没有桌面时，可在这些命令前设置 `SDL_VIDEO_DRIVER=dummy SDL_RENDER_DRIVER=software SDL_AUDIO_DRIVER=dummy`。
`--self-test` 会模拟操作并退出。`--display-test` 保持图形测试窗口，按 Esc 退出。
用 `ra2 --` 单独测试 Windows `WinMain` 且找不到启动器时返回 2，参数错误返回 64，一般文件或显示错误返回 1。

CTest 在临时目录测试原版 `Read_Scenario`、`Main_Loop`、任务信号、快捷键、
存档及跨进程读档、指令录像和多人通信。还会测试资源格式、地形、模型、生产、电脑对战、音效、窗口和文件接口。
`game_engine_skirmish` 从原引擎设置窗口换图、换起点和组队，检查键盘操作、开局资金、胜负、读档及三人录像的每一帧。
`game_engine_field` 检查外部地图的重复起点、ZIP 成员、三人选八号起点、错图读档和逐帧回放。
`game_map_seed` 检查设置导出、换种子后重新生成、参数冲突和同名文件保护。
`game_mission_scenes` 检查中途转交哨塔、取消超时失败、触发下一项目标、立即胜负和镜头移动。
`game_mission_sites` 检查工程师占领中立设施、资金和治疗变化，以及中途存档和回放。
`game_trial_sites` 检查外部地图上的设施位置、归属、耐久、读档和同图多关战役。
`game_lan_record_sites` 在本机用两个进程检查加入方读取房主的中立设施设置，并逐帧比较两人的实战和回放。
`game_image_view` 检查 SHP 帧、调色板、阴影及 PCX 的颜色和行填充，`game_screen_capture` 会再打开一张实际截图。
`game_unit_art` 逐像素比较步兵和飞机在战场中的显示，还会在移除本地图像后对比存档和录像。
`game_trial_images` 检查自备建筑、建造动画和两种侧栏，移除图片后比较读档与回放。`game_base_lan` 只让房主加载图片，检查双方每帧的状态是否一致。
`game_mix_cache` 用三层临时 MIX 包检查缓存、释放、重开和截断文件处理。`game_font` 检查中英混排时动画字形的宽度和颜色。
测试文件由项目生成，运行这些测试无需零售版数据。
`game_installed_menu` 用生成的数据运行正式程序的原版菜单自测，并检查安装目录和玩家目录是否保持不变。
其中 `game_engine_menu` 通过 SDL 点击原 `Select_Game` 菜单，检查影片、快捷键、网络设置、
战役选择、遭遇战选图、取消插盘提示和退出。选图时可按回车或双击列表项确认，按 Esc 取消预览。
原遭遇战姓名最多占 19 个 UTF-8 字节，原局域网姓名还受 16 个 UTF-16 代码单元的限制，超出时保留最后一个完整字符。
测试也会检查原局域网房主按保存的模式编号选图，无图可用时给出提示。
这些测试用临时数据单独打开原来的对话框。没有 FFmpeg 也会运行 VQA 测试。

## 只编译 64 位资源预览器

`ra2-preview` 是独立程序。只需支持 C++20 的 Clang、CMake 和 SDL3 3.2
以上的开发包。打开测试时还需 Python 3.9+。只使用这组命令不会生成 32 位引擎。

```sh
cmake -S . -B build/linux64 -DCMAKE_CXX_COMPILER=clang++ -DCMAKE_BUILD_TYPE=Release
cmake --build build/linux64 --parallel 1
ctest --test-dir build/linux64 --output-on-failure
build/linux64/ra2-preview --test
build/linux64/ra2-preview unit.shp unit.pal 0
build/linux64/ra2-preview 'units.mix:unit.shp' 'local.mix:unit.pal'
build/linux64/ra2-preview --map example.yrm
```

帧号从 0 开始。左右方向键切换帧，Esc 退出。SHP 支持未压缩像素和逐行 RLE，
PAL 需为 768 字节的 6 位 RGB 调色板。预览按索引直接显示颜色，未处理阵营色
和阴影。32 位编译也会生成该程序，可用 `linux/toolchain/run.sh ra2-preview` 启动。

### macOS

要在 Mac 上运行游戏，下载[完整的 RA2.app](../macos/README.md)。下列命令只编译独立预览器。

Intel 和 Apple 芯片的 Mac 都可以用同一份源码编译 `ra2-preview`。
它能预览地图缩略图、SHP 动画帧和未加密 MIX 中的素材。
Apple 芯片的 Mac 还可以编译[原生 ARM64 游戏和 Metal 绘图代码](../macos/README.md#从源码打包)，运行原版菜单、战役和遭遇战。

在装有 Xcode 命令行工具和 Homebrew 的 Mac 上，从仓库根目录运行以下命令。
测试需要 Python 3.9 以上版本。

```sh
brew install cmake sdl3
cmake -S . -B build/mac-preview -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_PREFIX_PATH="$(brew --prefix sdl3)" -DRA2_BUILD_ENGINE=OFF
cmake --build build/mac-preview --parallel 1
ctest --test-dir build/mac-preview --output-on-failure --parallel 1
build/mac-preview/ra2-preview --test
build/mac-preview/ra2-preview --map example.yrm
```

`--test` 显示测试图后自动退出。把 `example.yrm` 换成本地地图路径。
Homebrew 默认安装当前处理器架构的 [SDL3](https://formulae.brew.sh/formula/sdl3)。
要生成两种处理器通用的程序，需使用[包含两种架构的 SDL3.framework](https://wiki.libsdl.org/SDL3/README-macos)，
将配置命令里的 `-DCMAKE_PREFIX_PATH=...` 替换为
`-DSDL3_DIR="/path/to/SDL3.framework/Resources/CMake" -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64"`。
运行时可把完整的 `SDL3.framework` 放在程序旁的 `Frameworks/` 目录下。

## 源码与编译细节

* `linux/engine/prepare.py` 把 `src/` 下的 468 个 C++ 文件和所需头文件复制到
  编译目录的 `linux/engine/staged/`，再应用 `linux/engine/clang.patch`。
  VC6 使用的 `src/` 和 `include/` 保持原样。Linux 版沿用 32 位指针、
  16 位 wchar_t 和 Clang 的 `__declspec(property)`，不追求与 Windows EXE 字节相同。
* [汇编说明](asm/README.md) 介绍了 18 个 MASM 文件的处理。17 个进入静态库，
  `cell.asm` 的迷雾绘制在 Linux 下使用 C++ 实现。窗口、DirectDraw 和 DirectSound
  的部分接口由 SDL3 实现。对话框使用仓库中的 RC 模板，尚未还原完整游戏界面。
* 注册表兼容代码使用 `$XDG_CONFIG_HOME/ra2-decomp` 或
  `~/.config/ra2-decomp`。设置 `RA2_CONFIG_READONLY=1` 可禁止写入这部分配置。
* `game_components` 单独运行原启动代码的 `RegisterClasses()`，检查 78 个进程内
  组件的注册和注销。游戏的块密码组件使用 TibSun 随附的实现，保留原来的 COM 接口。
  此项测试不涉及原版启动器或零售版资源。
* `linux/probe.py` 是早期逐文件编译检查脚本，不应用引擎补丁，也不链接程序。
  检查当前 Linux 版本请使用上面的 CMake 和 CTest 命令。
