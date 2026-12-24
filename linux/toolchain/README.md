# Linux i386 编译环境

在 x86-64 Linux 的仓库根目录执行。主机需支持运行 i386 ELF，并装有
`clang++`、`llvm-rc`、GNU binutils、CMake、Make、patch、Python 3.9+、
uv、curl 和支持 zstd 的 bsdtar。实测使用 Clang 23.1.5。uv 会按项目要求
准备 Python 3.11 以上的环境。无需 sudo、Wine 运行时或 VC6。

```sh
linux/build.sh
linux/toolchain/run.sh --self-test
```

`linux/build.sh` 默认准备桌面版依赖，编译 Release 版 `ra2`、`ra2-preview`
和测试程序，再运行 CTest。下载、解包和测试依次进行。默认只用一个编译任务，可用 `linux/build.sh --jobs 4` 同时编译四个文件。重复执行时会使用已有依赖，并增量编译。
加 `--low-cpu` 可把编译、链接和测试限制在一个逻辑核上，并将这些进程的 nice 值设为 19。联机测试的多个进程也共用这个核。此选项优先于 `--jobs` 和 `CMAKE_BUILD_PARALLEL_LEVEL`，只在本次运行中有效。
如果只需要编译游戏和预览器，加 `--build-only` 可跳过单独的测试程序和 CTest。

```sh
linux/build.sh --low-cpu --build-only
linux/toolchain/run.sh --low-cpu --language zh
```

运行时把 `--low-cpu` 放在启动脚本的第一个参数。系统繁忙时游戏帧率可能下降。
`--self-test` 在当前桌面检查引擎、图形和输入，不加载游戏数据。

## 依赖和缓存

下载文件保存在 `build/linux-downloads`，解包到 `build/linux-deps`。
脚本按 [packages.txt](packages.txt) 中的版本和 SHA-256 下载 Arch 包，
另取与 `tools/setup_toolchain.sh` 同一提交的 TibSun。Wine 包只提取头文件。

| 编译选项 | 32 位库 | 总下载量 | 解包后 |
| --- | --- | ---: | ---: |
| `--desktop`（默认） | X11、Wayland、Mesa、PipeWire、PulseAudio、ALSA | 248 MiB | 492 MiB |
| `--pipewire` | X11、PipeWire | 173 MiB | 213 MiB |
| `--x11` | X11 | 171 MiB | 205 MiB |

有缓存时可加 `--offline` 禁用下载，包括 uv 联网。首次离线编译还需本机
已有 uv 使用的 Python 和项目依赖。`--cache` 只指定编译依赖压缩包的目录。

```sh
linux/build.sh --offline --cache /path/to/linux-downloads
```

编译目录默认是 `build/game32`。已安装桌面版时，
精简版命令可直接使用它。若现有依赖不全或清单不匹配，脚本会停止并保留
原目录。要切换依赖，可另选一组目录。

```sh
RA2_LINUX_DEPS=build/x11-deps RA2_BUILD_DIR=build/x11 CMAKE_BUILD_PARALLEL_LEVEL=1 \
  linux/build.sh --x11
RA2_LINUX_DEPS=build/x11-deps RA2_BUILD_DIR=build/x11 linux/toolchain/run.sh ra2-preview --test
```

## 运行和移动目录

Linux 直接启动 ELF 时会按编译时的绝对路径查找 32 位加载器。
`run.sh` 使用当前依赖目录中的加载器，因此移动仓库后也能运行。
它保持当前工作目录，并将参数传给程序。

```sh
linux/toolchain/run.sh --self-test
linux/toolchain/run.sh ra2-preview --test
RA2_BUILD_DIR=/path/to/bin RA2_LINUX_DEPS=/path/to/deps \
  linux/toolchain/run.sh ra2 --game-dir /path/to/game --check-data
```

`run.sh` 会为当前进程设置 Mesa 和 PipeWire 插件目录。直接运行带私有库的 ELF 时，音效和 BIK 播放也会从已加载的 32 位 SDL 所在目录查找 PipeWire 插件。已有的 `SPA_PLUGIN_DIR`、`PIPEWIRE_MODULE_DIR` 设置会保留。默认让 SDL 选择声音输出。
桌面版可连接本机的 PipeWire 或 PulseAudio 服务，也可通过 ALSA 播放。ALSA 读取本机的
`/usr/share/alsa/alsa.conf`，若配置依赖额外插件，仍需对应的 32 位插件。
可以在启动命令前加 `SDL_AUDIO_DRIVER=pipewire`、`SDL_AUDIO_DRIVER=pulseaudio` 或
`SDL_AUDIO_DRIVER=alsa` 指定输出。若只想静音运行，可用 `SDL_AUDIO_DRIVER=dummy`。

Wayland 下即使指定软件渲染，SDL 仍需要图形库
来显示窗口。若图形驱动不兼容，可在命令前加 `SDL_VIDEO_DRIVER=x11`，
改用 X11 或 XWayland。

## GitHub Actions 自动打包

[Platform packages](../../.github/workflows/packages.yml) 在推送到 `linux-native`、`main`
或推送 `v*` 标签时运行。工作流文件进入仓库默认分支后，还可从
[Run workflow](https://docs.github.com/en/actions/how-tos/manage-workflow-runs/manually-run-a-workflow)
手动选择分支。

在 GitHub 的 Actions 页面打开成功的任务，下载 `ra2-linux-<提交 SHA>`。
解开下载的 ZIP 后，在含有 `SHA256SUMS` 的目录执行下列命令。

```sh
sha256sum -c SHA256SUMS
tar -xzf ra2-linux.tar.gz
./ra2-linux/ra2 --version
./ra2-linux/ra2 --tools --language zh
```

包内有 32 位运行库、中文菜单、六个示例任务、河谷地图、演练素材和许可文件。
商业游戏文件、个人设置和存档不随包发布。使用原版数据时给启动命令加上
`--game-dir "/path/to/game"`。更多用法见包内的 `README.md`。

### 在本机运行同一套打包测试

GitHub 的 Ubuntu 24.04 主机运行固定的 Arch Linux 容器。镜像摘要、软件仓库日期
和安装命令见工作流文件。编译使用 Clang 23、LLVM 23 和 GNU ld 2.47。
Ubuntu 24.04 默认的 Clang 18 无法编译项目使用的 GCC 16 头文件，GNU ld 2.42
还会让依赖包里的 32 位 PIE 启动代码传错参数。打包时请使用工作流中的容器或与之匹配的工具。

在上面的编译依赖之外，打包测试还要求
Noto Sans CJK SC、fontconfig、FreeType 开发文件、pkg-config、FFmpeg、gio 和
desktop-file-validate。普通 `linux/build.sh` 在找不到 gio 时会标记桌面启动测试为跳过。

```sh
linux/toolchain/package-ci.sh 4
```

参数是同时运行的编译任务数，默认 4。脚本按所在目录定位仓库，也可以从仓库外用绝对路径运行。
它先编译桌面版并串行运行全部 CTest，再解包到含空格的临时目录。解包测试会执行启动器、
校验包内文件、检查菜单安装和移除，并运行演练、存读档、录像与本机多进程联机测试。
测试成功后才生成 `build/dist/ra2-linux.tar.gz` 和 `build/dist/SHA256SUMS`。
再次打包前请先移走原有的 `build/dist`。CI 缓存下载包，每次解包前仍会核对 SHA-256。

## 打包已有程序

在仓库根目录执行。脚本只读本地构建和下载缓存，不联网、不发布。
运行时文件来自 `packages.txt` 固定的 Arch 包，打包前会检查 SHA-256。
需要 Python 3.9+、bsdtar 和 readelf，不需要重新编译。输出必须是新的文件。

```sh
python3 linux/toolchain/portable.py build/ra2-linux.tar.gz
mkdir -p "build/迁移 验证"
tar -xzf build/ra2-linux.tar.gz -C "build/迁移 验证"
python3 linux/toolchain/portable_test.py "build/迁移 验证/ra2-linux"
```

默认使用 `build/game32` 和 `build/linux-downloads`，也可用 `--build`、
`--cache` 指定目录。默认 `--profile desktop`，精简缓存可选 `pipewire`
或 `x11`。三个程序、启动脚本和演练需要的本地 Python 模块会随包复制。
运行库按 ELF 的 DT_NEEDED 递归查找，动态加载项列在 [runtime.txt](runtime.txt)。
如果演练另起子进程运行脚本，需要把新入口加到 `trial_scripts()`。

将压缩包复制到另一台支持运行 i386 ELF 的 x86-64 Linux，解压后用
`ra2-linux/ra2 --language zh --menu` 启动。可运行 `ra2-linux/ra2 --mission-test`
使用自制演练。包内不带游戏数据、个人设置和存档。桌面和 FFmpeg 要求、
第三方依赖来源和许可文件位置见 [迁移包说明](portable.md)。

## 单独准备依赖或使用系统 multilib

只下载解包时，执行 `python3 linux/toolchain/bootstrap.py --desktop`。
单独调用 `bootstrap.py` 时省略 `--desktop` 会选精简 X11 版。
可用 `--output 路径` 指定新目录。已有二进制时可用 `RA2_LINUX_DEPS`
指定新依赖目录运行，无需重复编译。

若 `clang++ -m32` 已能链接 C++ 程序，且已安装 32 位 SDL3 3.2 以上开发包，
可只取 Wine 头文件、UASM 和 TibSun。系统 multilib 编译的程序直接运行即可。

```sh
python3 linux/toolchain/bootstrap.py --system-multilib --output build/engine-deps
cmake -S . -B build/system32 -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/linux/toolchain/i386.cmake" -DRA2_BUILD_ENGINE=ON \
  -DRA2_SYSTEM_MULTILIB=ON -DRA2_LINUX_DEPS="$PWD/build/engine-deps"
cmake --build build/system32 --parallel 1
ctest --test-dir build/system32 --output-on-failure
```

若 CMake 找不到 32 位 SDL3，用 `-DSDL3_DIR=/path/to/cmake/SDL3` 指向包含
`SDL3Config.cmake` 的目录。还可通过 `-DRA2_WIN_HEADERS`、`-DRA2_UASM`
和 `-DRA2_TIBSUN` 分别指定包含 windows.h 的目录、UASM 可执行文件和
TibSun 的 code 目录。
