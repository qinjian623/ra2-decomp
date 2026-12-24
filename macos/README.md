# 在 Mac 上运行 RA2

在 GitHub 的 [Platform packages](https://github.com/qinjian623/ra2-decomp/actions/workflows/packages.yml) 里打开一次成功的打包记录，选择与处理器匹配的下载项。外层 ZIP 里有安装包和 `SHA256SUMS`。解压内层 ZIP，将 `RA2.app` 拖到“应用程序”，双击启动。

| Mac 处理器 | Actions 下载项前缀 | 安装包 |
| --- | --- | --- |
| Apple 芯片 | `ra2-macos-arm64-` | `RA2-macOS-arm64.zip` |
| Intel | `ra2-macos-x86_64-` | `RA2-macOS-x86_64.zip` |

需要 macOS 13 或更新版本，机器须支持 Apple 虚拟化。程序会分配两个虚拟 CPU 和 3 GiB 内存。用户无需安装 Docker、Homebrew、Wine 或开发工具。应用使用本地临时签名，未经 Apple 公证。下载后可以先在外层 ZIP 解压目录执行 `shasum -a 256 -c SHA256SUMS`。如果系统限制打开，请按 [Apple 的说明](https://support.apple.com/zh-cn/102445) 核对来源。

## 启动与存档

- 选“演练与素材工具”“基地对战”或“河谷演练”可以直接使用项目随包示例。
- 有《尤里的复仇》安装文件时，选“从本机游戏目录启动”，指定含 `RA2MD.MIX` 的目录。应用只读挂载这一个目录，不把游戏文件复制进应用。版本与文件要求见 [Linux 使用说明](../linux/README.md)。
- 启动器的分辨率决定显示尺寸，直接启动基地对战和河谷演练时也决定战场范围。从工具页或原版菜单进入对局时，游戏使用各自选项里的分辨率。工具可以选中文或英文。原版菜单沿用安装文件的语言。
- 按 Control + Command + F 切换 Mac 全屏。在演练中按 F6 保存、F10 读回、F12 退出。若键盘顶排控制亮度或音量，按住 Fn 再按对应功能键。
- 用游戏菜单存档并退出。强制关掉窗口会丢失尚未保存的进度。“打开存档目录”指向 `~/Library/Application Support/RA2/Player/`，其中 `data/ra2-decomp/` 存放游戏数据，`config/` 存放配置。可以备份整个 `Player` 目录。

程序使用 Swift 和 AppKit 显示启动器，再通过 [Virtualization.framework](https://developer.apple.com/documentation/virtualization/running-linux-in-a-virtual-machine) 启动内置的精简 Linux。游戏仍使用项目已有的 32 位 x86 引擎，Apple 芯片上由 QEMU 翻译 i386 指令，Intel 上通过 Linux 的 32 位兼容模式运行。菜单进入战场时会启动同一包里的演练程序。虚拟机关闭后不保留内存里的临时文件。只有存档目录允许写回 Mac。

Mac 版使用软件绘制。若帧率偏低，可将分辨率降至 1024 × 768。当前没有配置虚拟网卡，暂不支持跨机器联机。包里没有原版游戏素材、原版音乐和 FFmpeg，依赖 FFmpeg 的 BIK 影片无法播放。单独的原生 64 位地图预览程序仍可[独立编译](../linux/README.md#macos)。

## 从源码打包

[打包脚本](../.github/workflows/packages.yml)在推送到 `linux-native`、`main` 或 `v*` 标签时自动运行。先在 Linux 上完成编译、CTest 和解压测试，再用同一个 Linux 包分别启动两种架构的运行环境并测试键盘和显示。GitHub 的两个 Mac 任务分别编译 Swift 程序、签名、压缩、解压并核对可执行文件架构和签名。中间文件 `mac-build-inputs-` 只供打包任务使用。受 GitHub 托管 Mac 的[虚拟化限制](https://docs.github.com/en/actions/reference/runners/github-hosted-runners#limitations-for-arm64-macos-runners)影响，应用内的完整启动自测需要在支持虚拟化的真机执行。

GitHub 首次在对应架构的 macOS 26 主机上打包。若排队超时且日志显示 `The job was not acquired by Runner`，选择 **Re-run failed jobs**。重试时改用另一种 Mac 交叉编译，安装包的架构和最低系统要求不变。两种方式都会检查解压后的签名、虚拟化权限和处理器类型。主机与目标架构一致时还会运行启动器的 `--help`。

自行编译时先在 Linux 上准备[桌面版迁移包](../linux/toolchain/README.md#github-actions-自动打包)和[启动文件](guest/README.md)。需要 Python 3.9 以上版本、GNU binutils、bsdtar、curl 和 kmod。下面以 Apple 芯片为例。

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
```

自测使用临时目录，检查输入、窗口、菜单和演练，并确认虚拟机写出的文件能在 Mac 端读到。它不会使用玩家存档，也不代表已经走完整个战役。应用内的 `Contents/Resources/licenses/` 和 `Linux-Licenses/` 分别列出引擎、依赖和启动系统的许可。
