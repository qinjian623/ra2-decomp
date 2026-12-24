# 在 Mac 上运行 RA2

双击 `RA2.app` 默认进入《尤里的复仇》原版主菜单。带有安装文件的个人版可以直接拷贝到另一台自己的 Mac 上使用。GitHub 公开包只带项目示例，第一次打开需要选择自己的原版游戏目录。要让安装文件随应用一起移动，见[制作带原版文件的个人版](#制作带原版文件的个人版)。

在 GitHub 的 [Platform packages](https://github.com/qinjian623/ra2-decomp/actions/workflows/packages.yml) 里打开一次成功的打包记录，选择与处理器匹配的下载项。外层 ZIP 里有安装包和 `SHA256SUMS`。解压内层 ZIP，将 `RA2.app` 拖到“应用程序”，双击启动。

| Mac 处理器 | Actions 下载项前缀 | 安装包 |
| --- | --- | --- |
| Apple 芯片 | `ra2-macos-arm64-` | `RA2-macOS-arm64.zip` |
| Intel | `ra2-macos-x86_64-` | `RA2-macOS-x86_64.zip` |

需要 macOS 13 或更新版本，机器须支持 Apple 虚拟化。程序会分配两个虚拟 CPU 和 3 GiB 内存。用户无需安装 Docker、Homebrew、Wine 或开发工具。应用使用本地临时签名，未经 Apple 公证。下载后可以先在外层 ZIP 解压目录执行 `shasum -a 256 -c SHA256SUMS`。如果系统限制打开，请按 [Apple 的说明](https://support.apple.com/zh-cn/102445) 核对来源。

## 制作带原版文件的个人版

在 Mac 上准备当前版本的 `RA2.app`、自己的 Steam 1.001 安装目录和本仓库的 `macos/`。需要 Python 3 和 Xcode 命令行工具。下面以 Apple 芯片为例，新目录 `build/personal` 必须尚未创建。

```sh
macos/with-game.sh /Applications/RA2.app "/path/to/game" build/personal
macos/verify.sh build/personal arm64 --self-test
```

脚本核对 Steam 1.001 版本，复制一份应用，把安装目录中的原版 MIX、地图、语音和用于识别版本的 `gamemd.exe` 放进 `RA2.app/Contents/Resources/GameData/`，然后重新签名。它不会运行 Windows 程序，也不会打包存档和配置。在同架构 Mac 上，脚本会检查安装文件并测试原版主菜单，通过后才会生成 ZIP。只拷贝输出的 `RA2.app` 或 ZIP 即可，启动时无需连接原来的目录。含商业素材的个人包请勿公开上传。

## 启动与存档

- 应用优先使用包内的原版文件。如果包内没有文件，选含 `RA2MD.MIX` 的安装目录。下次启动自动使用上次选择的目录。版本要求见 [Linux 使用说明](../linux/README.md)。
- 打开应用时按住 Option 键，或用 `/Applications/RA2.app/Contents/MacOS/RA2 --launcher` 可进入启动器，改选目录、修改显示选项或单独运行“演练与素材工具”“基地对战”“河谷演练”。这三个模式使用项目示例。
- 启动器的分辨率决定显示尺寸，直接启动基地对战和河谷演练时也决定战场范围。从工具页或原版菜单进入对局时，游戏使用各自选项里的分辨率。工具可以选中文或英文。原版菜单沿用安装文件的语言。
- 按 Control + Command + F 切换 Mac 全屏。在演练中按 F6 保存、F10 读回、F12 退出。若键盘顶排控制亮度或音量，按住 Fn 再按对应功能键。
- 用游戏菜单存档并退出。强制关掉窗口会丢失尚未保存的进度。“打开存档目录”指向 `~/Library/Application Support/RA2/Player/`，其中 `data/ra2-decomp/` 存放游戏数据，`config/` 存放配置。可以备份整个 `Player` 目录。

程序使用 Swift 和 AppKit 显示启动器，再通过 [Virtualization.framework](https://developer.apple.com/documentation/virtualization/running-linux-in-a-virtual-machine) 启动内置的精简 Linux。游戏仍使用项目已有的 32 位 x86 引擎，Apple 芯片上由 QEMU 翻译 i386 指令，Intel 上通过 Linux 的 32 位兼容模式运行。原版游戏文件以只读方式挂载，应用内的文件也不例外。虚拟机关闭后不保留内存里的临时文件。只有存档目录允许写回 Mac。

Mac 版使用软件绘制。若帧率偏低，可将分辨率降至 1024 × 768。当前没有配置虚拟网卡，暂不支持跨机器联机。内置精简版 FFmpeg 用于解码 BIK 影片。单独的原生 64 位地图预览程序仍可[独立编译](../linux/README.md#macos)。

## 从源码打包

[打包脚本](../.github/workflows/packages.yml)在推送到 `linux-native`、`main` 或 `v*` 标签时自动运行。先在 Linux 上完成编译、CTest 和解压测试，再用同一个 Linux 包分别启动两种架构的运行环境并测试键盘和显示。GitHub 在一台 macOS 26 Intel 主机上编译两份 Swift 启动器，分别签名、压缩、解压并核对可执行文件架构、虚拟化权限和签名。中间文件 `mac-build-inputs-` 只供打包任务使用。受 GitHub 托管 Mac 的[虚拟化限制](https://docs.github.com/en/actions/reference/runners/github-hosted-runners#limitations-for-arm64-macos-runners)影响，应用内的完整启动自测需要在支持虚拟化的真机执行。

两个架构的 ZIP 分开上传。Intel 版在打包主机上额外执行 `--help`。Apple 芯片版由同一台 Mac 交叉编译，不需要等待第二台 Mac。若 GitHub 没分配到托管机器，可用 **Re-run failed jobs** 只重试失败的任务。

自行编译时先在 Linux 上准备[桌面版迁移包](../linux/toolchain/README.md#github-actions-自动打包)和[启动文件](guest/README.md)。需要 Python 3.9 以上版本、GNU binutils、bsdtar、curl、kmod、Clang、LLVM、LLD 和 Make。下面以 Apple 芯片为例。

```sh
mkdir -p build/mac
tar -xzf build/dist/ra2-linux.tar.gz -C build/mac
python3 macos/test_image.py
python3 macos/image.py engine build/mac/ra2-linux build/mac/engine.cpio.gz
python3 macos/guest/build.py --arch arm64 build/mac/guest-arm64
python3 macos/guest/build_test.py build/mac/guest-arm64
```

将 `macos/` 源码、`build/mac/engine.cpio.gz` 和完整的 `build/mac/guest-arm64/` 目录放到 Mac 的同一项目目录下。Mac 需要 Xcode 命令行工具和 Python 3。用一个尚不存在的目录存放新的安装包。

```sh
macos/build.sh build/mac/guest-arm64 build/mac/engine.cpio.gz build/mac-dist arm64
macos/verify.sh build/mac-dist arm64 --self-test
```

Intel 使用 `--arch amd64` 生成 `guest-amd64`，然后给两个 Mac 脚本传入 `x86_64`。交叉编译时可以省略 `--self-test`，此时仅检查 ZIP、签名、虚拟化权限、架构与资源文件。请在目标机上单独运行自测。

```sh
/Applications/RA2.app/Contents/MacOS/RA2 --self-test
/Applications/RA2.app/Contents/MacOS/RA2 --check-install --game-dir "/path/to/game"
/Applications/RA2.app/Contents/MacOS/RA2 --check-original --game-dir "/path/to/game"
```

`--check-install` 检查游戏文件并列出任务。`--check-original` 实际进入原版菜单，检查菜单和退出对话框。个人版不需要再指定 `--game-dir`。`--self-test` 在有内置或指定安装目录时测试原版，没有时检查示例菜单和演练。两者使用临时目录，检查虚拟机写回文件，不会使用玩家存档。菜单自测不验证整个战役。应用内的 `Contents/Resources/licenses/` 和 `Linux-Licenses/` 分别列出引擎、依赖和启动系统的许可。
