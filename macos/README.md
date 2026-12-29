# 在 Apple 芯片的 Mac 上运行 RA2

把 `RA2.app` 拖到“应用程序”，双击进入《尤里的复仇》原版主菜单。需要 Apple 芯片、macOS 13 或更新版本及自己的 Steam 1.001 游戏文件。运行时无需安装开发工具或启动虚拟机。

应用优先读取个人版包内的文件，然后查找上次选择的目录、应用旁的 `GameData`、`~/Library/Application Support/RA2 Native/GameData` 以及 Steam 已登记的本地库。它会核对游戏版本和所需文件。都找不到时，选一次含 `GAMEMD.EXE`、`RA2.MIX` 和 `RA2MD.MIX` 的完整安装目录。确认后会记住位置，无需把文件拷进应用。取消选择会退出应用。

要换目录可在终端执行 `~/Applications/RA2.app/Contents/MacOS/RA2 --choose-game`，按实际位置修改应用路径。`--game-dir DIR` 只对当次启动生效。`--find-game` 列出本机 Steam 登记的目录。命令行检查和自测不会弹出选择框。

游戏引擎和影片解码器都以 arm64 运行。Metal 绘制地图、迷雾、单位和建筑精灵、体素模型及阴影、文字、鼠标、雷达、地图预览和特效，也负责影片帧的调色与缩放。游戏画面保留原版的 RGB565 颜色格式。引擎与 SDL 共用 Metal 命令队列，GPU 把主画面写入窗口纹理，再由 SDL 合成和显示。

CPU 仍负责游戏规则、AI、输入、音频、素材解压、影片解码和准备绘图指令。需要读取像素时，CPU 会等 GPU 写完相应的缓冲区。外部传入的普通内存、超出着色器支持范围的操作或 Metal 运行错误仍可触发 CPU 绘图。在游戏启动时无法创建 Metal 设备会报错退出。

## 用自己的游戏文件制作个人版

[Platform packages](../.github/workflows/packages.yml) 中的 `ra2-macos-native-arm64-<提交 SHA>` 是公开包，不含原版安装文件。解开外层 ZIP，在里面执行 `shasum -a 256 -c SHA256SUMS`，再解压 `RA2-macOS-arm64.zip`。

若要把自己的安装文件和程序一起保存在同一个应用里，请准备 Steam 1.001 的游戏目录、Python 3 和 Xcode 命令行工具。从本仓库根目录运行下面的命令。将两个示例路径换成解压出的应用和自己的游戏文件夹，输出目录必须尚未创建。

```sh
bash macos/with-game.sh "/path/to/RA2.app" "/path/to/game" build/personal
bash macos/native/verify.sh build/personal --private
```

脚本复制应用，在副本的 `Contents/Resources/GameData` 中放入游戏所需的 MIX、地图、语音和版本识别文件，并重新签名。原版 EXE 只用于识别版本。脚本不复制存档和设置。输出的 `build/personal/RA2.app` 和 ZIP 仅供个人使用，请勿公开上传。也可以直接从终端运行不带素材的公开包。

```sh
"/path/to/RA2.app/Contents/MacOS/RA2" --game-dir "/path/to/game"
```

应用采用本地临时签名，未经 Apple 公证。可用 `codesign --verify --deep --strict RA2.app` 检查签名。遇到系统提示时请核对下载来源，参见 [Apple 的说明](https://support.apple.com/zh-cn/102445)。

## 用 Python 打遭遇战

从构建号 6 开始，Python 3.10 或更新版本可以用 `ra2skirmish` 单独开一局，对战原版“疯狂的敌人”。
按[安装和运行说明](../linux/ai/skirmish/README.md#在-mac-上运行一局)安装同一提交的 Python 包，指定 `--engine "/Applications/RA2.app"` 和 `--game-dir`。
个人版可以直接使用应用里的 `Contents/Resources/GameData`。脚本使用独立的临时玩家目录和离屏绘图，不会操作当前窗口或改动存档。

构建号 7 和 SDK 0.3.0 还支持[强化学习与双人对战](../linux/ai/skirmish/README.md#强化学习与双人对战)。
记录对局时可选双方游戏画面。在另一个终端运行 `ra2-watch battle.jsonl --open` 可以[实时观战或回放](../linux/ai/skirmish/README.md#记录和观战)。

## 设置和存档

原生版将用户文件写入 `~/Library/Application Support/RA2 Native/Player/`。游戏菜单使用 `Settings` 和 `Saves`，命令行战役的快速存档在 `Campaigns/<关卡名>`。替换应用前可备份整个 `Player` 目录。

旧版虚拟机应用将数据保存在 `~/Library/Application Support/RA2/Player/`。原生版的对象和指针宽度已经变化，无法直接载入旧版 32 位存档。请保留旧版应用和旧目录，以便继续老进度。旧启动器、演练和 Intel 版另见[虚拟机版说明](legacy.md)。

## 从源码打包

在 Apple 芯片的 Mac 上准备 Xcode 命令行工具、Python 3.9 或更新版本、CMake、Ninja、LLVM 和 zstd。从仓库根目录执行以下命令。

```sh
bash macos/native/dependencies.sh build/native-deps
bash macos/native/build.sh build/native-deps build/native-dist
bash macos/native/verify.sh build/native-dist --public
```

要制作包含个人安装文件的应用，给构建脚本加上第三个参数。

```sh
bash macos/native/build.sh build/native-deps build/personal "/path/to/game"
bash macos/native/verify.sh build/personal --private
```

依赖脚本会核对下载文件的 SHA-256，编译 SDL 3 和精简的 FFmpeg，并用 llvm-rc 编译对话框资源。脚本在 SDL 的临时源码中为 Metal 队列和纹理添加只供此应用使用的属性。旧版依赖目录或系统 SDL 缺少这些属性，请用新的输出目录重新生成依赖。可用 `--llvm-rc PATH` 指定工具，也可用 `--resources FILE` 提供与源码匹配的 `gamemd.res`。离线主机可先在联网机器上用 `--download-only --cache DIR` 下载，再将缓存复制到 Mac，运行 `bash macos/native/dependencies.sh build/native-deps --offline --cache DIR`。

[GitHub Actions](../.github/workflows/packages.yml) 在推送至 `linux-native`、`main` 或 `v*` 标签时分别打包 Linux 和原生 macOS。Ubuntu 先用 `llvm-rc` 从项目源码编译对话框，Mac 下载并核对 `gamemd.res` 后用 `--resources` 读取。因此 Mac 编译机无需安装额外的 LLVM。也可在有 Python 3、curl、zstd、Clang 和 llvm-rc 的 Linux 上运行 `bash macos/native/dependencies.sh --compile-dialogs build/dialogs/gamemd.res` 完成这一步。

Mac 任务默认用 [GitHub 的 macOS Intel 主机](https://docs.github.com/en/actions/reference/runners/github-hosted-runners)交叉编译 arm64，解压后核对架构、签名、系统库和文件清单。生成的应用只能在 Apple 芯片上运行。下载时选 `ra2-macos-native-arm64-` 开头的文件，`mac-dialogs-` 开头的文件只在编译时用。

手动运行时可勾选 `apple_silicon_runner` 使用 arm64 主机，执行独立测试和解压后的启动检查。主机缺少 Metal 设备时，日志会标明未执行 GPU 测试。公开任务不读取玩家安装文件。`legacy_vms` 仅额外打包旧虚拟机版。

## 在真机检查原版游戏

下列命令只对带有个人安装文件的应用有效，也可另加 `--game-dir DIR`。菜单和遭遇战自测使用独立的临时配置及隐藏窗口。Metal 测试会从游戏窗口的纹理读取像素，不会截取桌面。

```sh
app="$HOME/Applications/RA2.app/Contents/MacOS/RA2"
"$app" --check-install
"$app" --self-test
"$app" --test-skirmish 2 --metal-stats
"$app" --test-skirmish 8 --test-resolution 1920x1200 --test-pointer --metal-stats
"$app" --play-campaign ALL1 --self-test --verify-metal
"$app" --play-campaign SOV03 --self-test --test-resolution 1280x800 --test-frames 2600 --metal-stats
scratch=$(mktemp -d /private/tmp/ra2-test.XXXXXXXX)
"$app" --play-campaign ALL1 --test-save-in "$scratch/new"
"$app" --resume-campaign ALL1 --test-save-in "$scratch/new"
```

遭遇战自测会进入地图、暂停并恢复、展开基地、卖掉基地，检查玩家统计行数并点击“继续”返回设置。`--test-resolution` 仅改变自测对局尺寸，默认 800×600，菜单和结算页保持 800×600。计时包含菜单动画，不能用来计算对局帧率。

战役自测默认运行 120 个游戏帧。加 `--test-frames 2600` 可检查开场之后的绘图。上面的存档测试先向新目录写入测试存档，再从另一个进程恢复进度并运行 120 帧。测试分辨率和帧数不会写进日常设置。

## 如何看绘图数据

- `--metal-stats` 在退出时列出各类着色器调用次数。`fallback` 表示记录到的 CPU 绘图回退次数，`direct_frames` 是 GPU 直接复制到 SDL 纹理的帧数，`cpu_frames` 是改用 CPU 上传的帧数。`uploads` 按字节统计从普通内存复制到 GPU 的输入，包括调色板和模型数据。`waits` 只统计 CPU 等待尚未完成的游戏绘图命令次数。
- `--verify-metal` 为绘图目标建立副本，让 GPU 和原有 CPU 绘图函数处理同一份输入，逐字节比较写入范围。它还将每次提交的 RGB565 纹理与游戏主画面逐行比较，检查发生在窗口缩放之前。发现差异、绘图回退、CPU 上传或 Metal 报错时，命令返回非零值。可与 `--self-test` 或 `--test-skirmish 8` 一起使用。此模式会频繁等待 GPU，不能用于测速。
- `--test-pointer` 以每秒 60 次的频率向测试窗口发送鼠标移动，暂停菜单 60 次，统计页 270 次。`--test-timed-pointer` 用相同输入复测旧定时刷新。记录的是 SDL 提交返回时的游戏指针坐标和耗时，未测量显示器实际显示时刻。
- `--cpu-render` 使用 CPU 绘图，窗口仍由 SDL Metal 显示。用它和默认方式测速时，保持相同输入、分辨率和自测选项。`--trace-metal` 会额外记录等待位置和每类前八次绘图回退的调用位置，仅供定位问题。
