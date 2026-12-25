# Linux 本地迁移包

[自制任务说明](linux/native/scenarios.md) 包含外部地图、任务消息、增援和战役的用法。

在支持 i386 ELF 的 x86-64 Linux 上解压，双击 `ra2-linux` 中的 `ra2`，或在该目录运行 `./ra2`。如果文件管理器只打开文本编辑器，可用终端运行 `./ra2 --install-desktop`，再从应用菜单启动。整个目录可以移动，路径可含中文和空格。不要单独复制 `build` 内的程序。

## 用自己的《尤里的复仇》安装目录

**自动查找需要 Steam 版 1.001。** 程序依次检查上次选择的目录、启动工作目录、与 `ra2` 同级的 `GameData`、工作目录下的 `GameData`，再查本机 Steam 登记的游戏库，包括其他磁盘、Flatpak 和 Snap 安装。找到可用目录就打开原版主菜单。已有 Steam 安装时不用复制文件。

找不到时，在弹出的窗口中选中或粘贴安装目录，点 `Use folder`（使用此目录）。程序检查通过后记住选择，并立即打开原版菜单。点 `Back`（返回）可进入 Linux 工具。想更换已记住的目录，运行 `./ra2 --tools --language zh`，点“游戏文件 → 更换目录”。

如果使用光盘版，或只想为本次启动指定目录，可以运行以下命令。

```sh
./ra2 --low-cpu --game-dir "/path/to/game"
```

保留 Steam 1.001 安装目录中的 `gamemd.exe`、本体和资料片的 MIX 文件。程序用 `/usr/bin/sha256sum` 检查版本，不会运行 Windows 程序或下载游戏素材。便携包不含商业游戏文件。
原版菜单保持 800×600。用 `Options → Set Game Resolution` 选择对局分辨率，点 `Main Menu` 保存，下一局生效。支持 3840×2160。按 Alt+Enter 切换全屏，按 Esc 暂停并释放鼠标。
终端的 `ra2: video` 一行会显示图形驱动。看到 `opengl` 和显卡型号时，显卡负责颜色转换和缩放，原引擎用 CPU 绘制地图、单位和侧栏。看到 `llvmpipe` 表示软件渲染。
在原版界面用 `Save Game` 保存、`Load Game` 读取。默认配置目录是 `~/.config/ra2-decomp/original/`，存档目录是 `~/.local/share/ra2-decomp/saves/`。

## 演练和工具

在上述启动命令后面加 `--tools --language zh` 可以打开中文工具页。没有安装文件也可以直接执行 `./ra2 --tools --language zh`。

如果想同时用电脑做别的事，可以运行 `./ra2 --low-cpu --language zh`。此时程序及其子进程只用一个逻辑核，并以低优先级运行。

想从应用菜单启动，可以在解压后的目录运行 `./ra2 --install-desktop`。它只在当前用户的应用菜单中添加“RA2 Linux 演练”，附带“河谷交锋”快捷操作，不更改文件关联。移动目录后再执行一次即可更新位置。运行 `./ra2 --remove-desktop` 可移除本目录注册的菜单，不会删除你的存档。菜单启动需要支持 `-C` 的 `/usr/bin/env`。

运行 `./play-river` 直接进入中文双人河谷地图，对手由电脑控制。程序自动限制到一个逻辑核，使用包内自制的地面、车辆和建筑。按 D 展开基地车，按 1 建造兵营，完成后点空地放置，按 8 训练工程师。选中侦察车，按住 Ctrl 点桥面可炸断桥。选中工程师，点岸边带扳手标志的维修屋就能修桥。工程师进屋后会离开队伍。F5 快速存档，F9 读档，空格继续，F12 退出。退出后会清除 F5 快存，想保留进度请用 F6。

下面的命令用原引擎侧栏开局并录下对局。退出后可用第二行播放，程序会自动选择河谷地图。已有同名录像时，请换一个文件名。

```sh
./play-river --resolution 1280x720 --engine-sidebar --record-file "$HOME/river.rec"
./ra2 --low-cpu --language zh --mission-test --replay-file "$HOME/river.rec"
```

从“局域网”选择双人基地对战时，地图列表末尾有“河谷交锋”。在本机测试也可以打开两个终端，分别执行 `./play-river --host` 和 `./play-river --join --use-host-rules --seat 2`。两台电脑对战要分别设置本机地址和对方地址。

进入“单人游戏 → 示例任务”可以直接试玩六关，也能打开“河谷交锋”。第一关按 3 训练步兵，按 F1 可随时查看目标。存档和回放会自动找到包内的任务。

```sh
sha256sum -c --quiet SHA256SUMS
./ra2 --language zh --tools
./ra2 --mission-test --language zh --base-battle --resolution 1280x720
./ra2 --mission-test --language zh --base-battle --side blue --starting-units 6 --air-support --shields
./ra2 --mission-test --language zh --base-battle --naval-support --engine-sidebar
./ra2 --low-cpu --mission-test --language zh --base-battle --strait
./ra2 --low-cpu --game-dir ./examples/combined --mission-test --example harbour --language zh
./ra2 --low-cpu --game-dir ./examples/combined --mission-test --base-battle --defenses --language zh
./ra2 --low-cpu --game-dir ./examples/rover --mission-test --language zh
./ra2 --low-cpu --game-dir ./examples/buildings --mission-test --production --language zh
./ra2 --low-cpu --game-dir ./examples/units --mission-test --example harbour --language zh
./ra2 --low-cpu --game-dir ./examples/units --mission-test --example relief --language zh
./ra2 --mission-test --language zh --production --engine-sidebar --engineers --shields --defenses
./ra2 --mission-test --sample-campaign --language zh
./ra2 --mission-test --export-campaign "我的战役"
./ra2 --game-dir "我的战役" --mission-test --campaign missions.campaign --language zh
./ra2 --mission-test --export-scenario "河口 1.map"
./ra2 --mission-test --scenario "河口 1.map" --language zh
./ra2 --mission-test --example training --language zh
./ra2 --mission-test --example outpost --language zh
./ra2 --mission-test --example sentry --language zh
./ra2 --mission-test --example harbour --language zh
./ra2 --mission-test --example escort --language zh
./ra2 --mission-test --example relief --language zh
./ra2 --low-cpu --mission-test --export-map "四人图.map" --players 4 --seed 0 --map-size huge --ore-density 73 --save-seed "四人图.sed"
./ra2 --low-cpu --mission-test --export-map "再生成.yrm" --seed-file "四人图.sed"
./ra2 --mission-test --language zh --flight
./ra2 --mission-test --language zh --naval
./ra2 --game-dir "/path/to/game" --check-install
./ra2 --low-cpu --language zh --game-dir "/path/to/game" --list-resources
./ra2 --game-dir "/path/to/game" --list-content
```

* 在“地图文件”“局域网”“自制战役”和“游戏录像”中点“浏览文件”，可以打开其他目录。读取地图包时可选包内地图，也可在文件名后加 `:Ridge.map` 指定成员。支持直接从 ZIP 选图，如 `--battlefield "合集.zip:河谷.yro:South.map"`。ZIP 和单个地图均限 64 MiB。
* 从“单人游戏 → 载入游戏”可继续已保存的演练。外部地图、任务或战役改名或移走后，点“重选原文件”，选择原来的内容。演练页对原版 .sav 只显示文件信息。
* 在“单人游戏 → 地图文件”里选陆地、湖泊或群岛，可以生成 2 至 8 人地图。大小从小到超大共四档。矿量默认 40，可填 0 至 100，填 0 时仍可能有少量矿石。
* 用 `--save-seed` 保存这次生成的设置，`--seed-file` 读取同一格式的设置，使用生成成功的种子。地图和设置文件都需选新文件名。
* 湖泊图可以启用海军和基地搬迁，关闭迷雾，按 F4 查看合适的岸边。金框是基地，蓝框是船坞。
* 群岛图每人一座岛。2 至 8 人基地战都可只开海军，用气垫船运兵，也可选空军。终端生成群岛图时给 `--export-map` 加上 `--islands`。
* 新地图默认保存在 `~/.local/share/ra2-decomp/maps`。设置过 XDG_DATA_HOME 时，请到该目录下的 `ra2-decomp/maps` 查找。
* “游戏文件”和 `--list-resources` 可查看图片、调色板、地图、影片和音效包。命令输出的最后一列是来源，`.` 表示独立文件，`-` 表示未找到。若有配套的 `MNSCRNL.SHP` 或 `MNSCRNS.SHP` 和 `SHELL.PAL`，程序会显示本地的主菜单背景。便携包不包含这些商业游戏文件。
* 在主菜单“游戏文件”中更换游戏目录，或为本次启动指定 `--game-dir`。地形优先从地图或最外层地图包所在的目录读取。没有一个地块匹配时，才到游戏目录查找。要显示地形图块，选中的目录里还需有对应的 ISO 调色板。
* 有本地游戏文件时，对局可以读取音乐、语音和音效。音效包 `AUDIOMD.MIX` 和 `AUDIO.MIX` 可以放在游戏目录或 `MixFiles/` 下，优先用 MD 版。单独存放时，请把 `AUDIO.IDX` 和 `AUDIO.BAG` 一起放在游戏目录。缺少的音效会用演练自带的提示音代替。
* 迁移包不含零售游戏数据、用户设置或存档。演练需要 Python 3.9 或更新版本，只用标准库。桌面启动需要 sh、readlink 和 dirname。
* 桌面版附带 X11、Wayland、Mesa、PipeWire、PulseAudio 和 ALSA 的 32 位库。精简版只含 X11，可选 PipeWire。机器上需要相应的桌面和音频服务或 ALSA 配置。Wayland 显示异常时可用 `SDL_VIDEO_DRIVER=x11 ./ra2 --menu`。
* 默认由 SDL 选择音频设备。要指定声音输出，可运行 `SDL_AUDIO_DRIVER=pulseaudio ./ra2`，也可把 `pulseaudio` 换成 `pipewire` 或 `alsa`。用 `dummy` 可静音。
* 联机时房主按 F6 保存。再次保存后，双方可到“局域网 → 联机存档”选择“上一份”。每个人选自己的席位，核对同一帧后再读取。
* 在基地设置中给每台电脑选择难度，默认使用统一的电脑难度。分队可选 1 到 4 队或独立作战。
* 回放时按方向键或点击小地图移动镜头，按 V 回到录制者的视角，按空格暂停或继续。
* 在“单人游戏 → 自制战役”中选择“渡口”或目录中的 .campaign 文件。F1 看简报，过关后按回车进入下一关。
* 新录制的随机地图对局可以在“游戏录像”选“自动查找我的随机地图”。地图移走后可以手动选图。旧录像仍需指定原图。
* 勾选“录制新开始的战役”可以连续录下多关。到“多媒体 → 游戏录像”播放，自制战役要选回原来的 `.campaign` 文件。
* 主菜单“选项”里选分辨率并应用后，下一局会按这个尺寸显示地图。Alt+Enter 切换全屏。回放使用录像中的分辨率。
* 选中部队后按住 Q，依次点击要经过的地点，松开 Q 出发。N 切换单位，T 选择同类，X 分散，Z 居中，Ctrl+F 跟随。“选项”里的快捷键可以修改或恢复这些按键。
* 按 F11 把游戏画面存为 PCX 文件。默认目录是 `~/.local/share/ra2-decomp/screenshots/`，设置过 XDG_DATA_HOME 时在该目录下的 `ra2-decomp/screenshots/`。
* 按 D 展开基地，按 M 查看小地图。单机时 F6 存盘，F10 读盘，F12 退出。按 Esc 可保存、载入或删除磁盘存档，也可按 F7 命名存档、F8 选择存档。
* 基地对战可选 2 至 8 人。单人对战可在菜单选择 1 至 7 个电脑对手。用 `./ra2 --mission-test --base-battle --players 8 --language zh` 可以直接开一局八人混战。
* 3 至 8 人局可以在“基地设置”里选队号。`--players 4 --teams 1 2 1 2` 让第一、第三位玩家和第二、第四位玩家分成两队。0 表示不组队。
* 联机时“总人数”包括电脑，至少要有两名真人。`--players 4 --computers 2 --teams 1 1 2 2` 让两名真人合作对抗两台电脑。电脑占用末尾席位，无需填写地址或开新窗口。
* 双人串口直连需设置本机设备，例如 `RA2_COM1=/dev/ttyUSB0 ./ra2 --language zh`。在“局域网”选双人基地战或侦察车，端口填 `COM1`。对端按实际设备单独设置。
* 联机侦察车和基地战由房主按 F6 保存，各方都要保留自己的存档。续局时进入“局域网”，设好地址和端口，点“联机存档”，选择原来的席位。所有人要选同一帧。外部地图改名后可以重选。列表里找不到的旧档，用原来的开局参数加 `--resume` 读取。
* 对战结束后按 F2 可切换战绩和战场。单机未录制时按 R 能再来一局。
* 联机按回车聊天，再按回车发送，Esc 取消。局域网中按 Ctrl+回车只发给盟友。
* 联机时房主选 1 号，其他玩家各选一个不同的席位。外部地图按席位顺序分配起点，每人的对战规则须一致。侧栏样式可以不同。
* 生产、飞行、海军演练或基地对战选“原引擎侧栏”时，点图标下单，再点就绪的建筑图标放置。护盾在防御页。
* 生产演练启用工程师后，建兵营，按 8 训练，再选工程师点击受损电厂、敌方车间或中立电厂。
* 基地战启用工程师后，按 8 训练工程师。有空军时按 0。选中工程师后，点己方建筑修复或点敌方建筑占领。
* 打开建筑护盾时，发电厂为护盾充能。准备好后按 F 再点建筑，护盾会暂时切断基地电力。
* 飞行和海军演练中，按 8 建停机坪或船坞，按 9 造飞机或巡逻艇。海军演练按 0 造气垫船，选步兵或车辆点船登船，选船点小岛，靠岸后再点船卸载。
* 单独用 `./ra2 --` 测试 Windows 的 `WinMain` 仍需要 Windows 启动器。用 `--game-dir` 进入原版菜单不需要 Windows 启动器。`--check-install` 只检查本地游戏文件。`--check-startup` 会检查光盘，通过后尝试初始化原引擎。
* 在“游戏文件 → 单位美术”选单位和图片，点“预览”查看，用“选用此图”替换后，点“应用”保存。按 Esc 放弃本次修改。也可运行 `./ra2 --low-cpu --game-dir ./examples/units --list-unit-art` 列出本机可用的图片、模型和设置示例。
* `examples/combined` 包括全部 19 种演练用的自制单位和建筑、16 个生产图标和 8 组施工动画。目录内的 `RULES.INI` 只供选图使用，请保留原版目录里的同名文件。启动时去掉 `--game-dir ./examples/combined` 即可恢复默认图片。
* `examples/buildings` 里是自制的基地、兵营、建造动画和图标。加上 `--engine-sidebar` 可以查看原引擎侧栏。换图只需修改本机游戏目录下的 `TRIALART.INI`，存档和联机对手都不需要这些图片。
* `examples/units` 里有两种自制步行机械和一架双尾飞机。`TRIALART.INI` 里的 `[InfantryImages]` 选择 SHP，`ART.INI` 定义各动作的帧。`[AircraftModels]` 选择同名 VXL 和 HVA。两个示例任务都可在菜单运行，先到“游戏文件”选择 `examples/units` 目录。
* `examples/rover` 里有一辆自制三维侦察车。用上面的命令进入演练即可看到它。也可把里面的文件放到自己的游戏目录，保留已有的 `TRIALART.INI` 时，把 `Probe=ROVER` 加入它的 `[VehicleModels]` 节。
* 勾选双人基地对战的“海峡”后，电脑会用气垫船运兵登陆。此选项适用于单机内置地图。
* 在没有桥的外部地图上，如果各方能在同一片水域建船坞，岸上有平地供步兵上下船，就能只开海军渡海。关闭迷雾后按 F4 查看本方的基地和船坞位置。
* 在“多媒体 → 图片”里可以打开 SHP 和 F11 保存的 PCX 截图。运行 `./ra2 --low-cpu --language zh --game-dir ./examples/buildings --image BUILDUP.SHP` 查看自制施工动画，按 H 合并后半段的阴影，空格播放，左右键切帧，P 切换调色板，B 切换背景，加减键缩放，WASD 移动，Home 适应窗口，Esc 返回。
* 查看其他 SHP 可以加 `--palette 文件名.pal`。自动找不到调色板时用灰度显示。目录内的独立图片和资源索引中找到的图片可用 `--list-content` 查看。
* 在“多媒体 → 体素模型”里点“浏览文件”打开 VXL。把同名 HVA 放在 VXL 旁边就能看动画。左右键转向，上下键切帧，空格播放或暂停。
* 在“多媒体 → 播放影片”里点“浏览文件”可打开包外的影片，无需复制到游戏目录。VQA 可直接播放。播放 BIK 时需要目标机器安装 FFmpeg，迁移包内不带它。程序从 `PATH` 的绝对目录查找，也可以运行 `RA2_FFMPEG=/opt/ffmpeg/bin/ffmpeg ./ra2` 指定位置。
* 源码许可证见 licenses/LICENSE 和 licenses/COPYING.md。TibSun 和字体的许可文本分别位于 licenses/TibSun.md、licenses/OFL-1.1.txt。Arch 依赖版本、来源、许可名称及下载包的 SHA-256 见 licenses/dependencies.txt。依赖包自带的许可文本见 licenses/arch/。
