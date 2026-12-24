# 在 Linux 上准备 Mac 应用的启动文件

Mac 应用通过 Apple 的 Virtualization.framework 启动一套小型 Linux 系统。
系统的 CPU 架构跟随 Mac。Apple 芯片使用 arm64 内核和 QEMU 的 i386 用户态解释器，
Intel 使用 amd64 内核的 32 位兼容模式。两者共用同一份 Linux i386 程序包。
启动文件里不含游戏程序、游戏素材、存档或用户配置。

## 生成和检查

在 Linux 主机上的仓库根目录执行，普通用户即可。需要 Python 3.9 或更新版本、
curl、bsdtar、支持 xz 的 depmod、Clang、LLVM、LLD 和 Make。
Ubuntu 24.04 对应的软件包为
`python3 ca-certificates curl libarchive-tools kmod clang llvm lld make`。
第一次下载 arm64 约 216 MiB，amd64 约 166 MiB。仅需生成目标 Mac 对应的一套。

```sh
# Apple 芯片
python3 macos/guest/build.py --arch arm64 build/mac/guest-arm64
python3 macos/guest/build_test.py build/mac/guest-arm64

# Intel
python3 macos/guest/build.py --arch amd64 build/mac/guest-amd64
python3 macos/guest/build_test.py build/mac/guest-amd64
```

输出目录必须不存在。将整个目录交给 [macos/build.sh](../build.sh)。
`Image` 是内核，`rootfs.cpio.gz` 是内存文件系统。单独启动这两个文件缺少
`/init`，打包时 [image.py](../image.py) 会追加引擎、[init](init) 和
[session.py](session.py)。压缩数据与后面的未压缩 newc 文件之间需补零到 4 字节的倍数。

`build_test.py` 检查离线缓存拒绝缺失或损坏的包，核对输出文件 SHA-256，
再检查压缩包里的 Python、显示、输入和声音所需文件、FFmpeg 的架构和随附源码、
许可及编译说明，以及每个保留模块的依赖。
CI 还会用 QEMU 分别启动两种架构的内核、文件系统和游戏引擎。先加载内核模块，
再用 Xorg 的 modesetting 驱动软件绘制，由 Matchbox 管理窗口。测试检查鼠标坐标、
SDL 键盘事件和正常关机，不连接网络和宿主机目录，也不需要 KVM 权限。
在 Ubuntu 24.04 上安装 `qemu-system-arm qemu-system-x86 qemu-system-data`，
按 [Mac 打包说明](../README.md#从源码打包)生成引擎后，可执行下面的命令。

```sh
macos/guest/boot-test.sh arm64 build/mac/guest-arm64 build/mac/engine.cpio.gz
macos/guest/boot-test.sh amd64 build/mac/guest-amd64 build/mac/engine.cpio.gz
```

这两个测试不包含 Swift 窗口、Mac 共享目录和真实声音输出。完整的菜单与演练自测
仍通过 Mac 应用的 `--self-test` 执行。

Intel 版直接通过 ALSA 访问虚拟声卡。在 Apple 芯片上实测时，QEMU 运行的 32 位程序
无法直接打开虚拟声卡。arm64 版由来宾中的 64 位 PulseAudio 打开
`hw:0,0`，SDL 用来宾内的 Unix 套接字连接它。包里只保留声卡输出、本地协议和
空闲暂停所需的模块，没有 TCP 监听模块。可用 `pactl list short sinks` 检查输出设备。
套接字和认证文件仅放在来宾内存中的 `/run/pulse`，退出后随之消失。

BusyBox 的 shell 会优先使用自带命令，在启动脚本里要用 `/sbin/modprobe`
调用支持解压 xz 模块的 kmod。

## BIK 影片

[编译脚本](build-ffmpeg.sh)从未经修改的 FFmpeg 7.1.5 源码编译来宾原生的
`/usr/bin/ffmpeg`。32 位引擎按 [decoder.cpp](../../linux/movie/decoder.cpp)
中的参数单独启动它，通过文件描述符传入 BIK 片段，通过管道读取 RGB565 图像
和 44.1 kHz 双声道 PCM。arm64 来宾中的 FFmpeg 直接运行 ARM 指令。
本版本仅启用 Bink 视频、两种 Bink 音频解码器和转换输出格式所需的组件，
协议限于 `subfile`、`file`、`pipe`，禁用网络。

[编译依赖清单](packages-ffmpeg.txt)列出源码包和编译用的 Debian 开发包。
更新时还要按下文的 `InRelease` 核对 `main/source/Sources.xz` 中的源码包记录。
开发包只解压到临时目录。FFmpeg 按
[LGPL 2.1 或更新版本](https://ffmpeg.org/legal.html)发布。随包的
`licenses/FFmpeg/` 包含原始源码压缩包、许可、编译脚本和 `BUILD.txt`。
该文件列出对应架构的编译命令、下载地址和 SHA-256。在 Mac 应用中可从
`Contents/Resources/Linux-Licenses/FFmpeg/` 找到这些文件。

## 缓存、来源和许可

默认缓存目录为 `build/mac/debs`。用 `--cache` 可改到其他目录，
`--offline` 仅使用已有缓存。下载地址默认是 Debian 镜像，若文件已下架则尝试
[Debian Snapshot](https://snapshot.debian.org/)。也可以给 `--mirror` 指定
另一个 Debian 镜像，例如 `--mirror https://mirrors.bfsu.edu.cn/debian`。
每次使用缓存前都会核对 SHA-256。校验失败时脚本会保留文件并报出文件名。

[arm64](packages-arm64.txt) 和 [amd64](packages-amd64.txt) 两份清单取自
Debian 13.8 的 trixie/main，列出每个二进制包的 SHA-256、下载位置、源码包和版本。
更新清单时，使用 Debian 的 archive keyring 和 `gpgv` 核对
`dists/trixie/InRelease` 的签名，再按签名文件中的 SHA-256 核对
`main/binary-<架构>/Packages.xz`。这个索引的 SHA-256 记录在对应清单开头。

脚本只解压 Debian 二进制包，不运行它们的安装脚本。输出目录保留 `packages.txt`、
`kernel.config`、`licenses/` 中各包的版权说明和通用许可文本，以及
`licenses/sources.txt` 中对应版本的源码链接。不同版本的 depmod 可能生成不同的
模块索引，因此应使用每次构建生成的 `SHA256SUMS` 检查复制后的文件。
