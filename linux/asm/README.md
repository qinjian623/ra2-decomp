# Linux i386 汇编

在仓库根目录运行。需要 UASM（已测试 Linux 版 2.57）、GNU binutils、
Clang、uv 和 `reference/tibsun/code` 下的三个 SOS 音频表。
测试程序不链接 libc，内核需要支持执行 i386 ELF。

```sh
uv run --frozen linux/asm/build_i386.py --test
```

UASM 不在 PATH 时传 `--uasm /path/to/uasm`。脚本取用
`tools/exelink/build.py` 的源文件清单、对象切分规则和重复符号删除规则。
它在输出目录中调整 UASM 需要明确指定宽度的操作数，再用 GNU objcopy
将 COFF 转为 ELF，修正相对跳转重定位中相差的 4 个字节。无需 VC6、
游戏 EXE 或 Wine。

已有完整的 `build/exelink/obj` 时，还可以比较两种汇编结果，或直接转换
已经处理过重复定义的 VC6 目标文件。

```sh
uv run --frozen linux/asm/build_i386.py --compare build/exelink/obj --test
uv run --frozen linux/asm/build_i386.py --from-coff build/exelink/obj --out build/asm-port-vc6 --test
```

`--compare` 检查公开符号位置、段长、数据和重定位的偏移、类型、目标与加数。
两种汇编器选用的指令编码及对齐填充可能不同，差异字节数见 `report.json`。
默认生成 `build/asm-port/libra2asm.a`，以 `-m32 -fno-pie -no-pie` 链接。
每个文件的导入导出和库所需的 9 个游戏全局变量都列在同目录的报告里。

## 调用约定

18 个汇编文件均生成 ELF，17 个进入静态库。以下接口需要单独处理。

* `ra2asm/cell.asm` 使用 VC6 的结构体返回方式和类成员偏移，保留为单独的
  `elf/ra2asm_cell.o`。Linux 游戏目标需用 `ra2_legacy_flags` 编译
  `linux/asm/shroud.cpp`，由 C++ 调用实际的 SHP、场景和透明度缓冲区接口。
* `Iso_Blit_Asm2` 由 `iso_bridge.cpp` 转换当前的 `IsoBlitState`，保存
  i386 SysV 寄存器，并把大于 127 像素的矩形分块交给原始汇编。
  `ra2_legacy_iso1`、`ra2_legacy_iso2` 都需要旧的状态布局，不能直接传入游戏结构。
* `ra2_msvc_blit50` 需要 thiscall 和旧版调色板、遮罩布局，普通游戏代码
  使用 `blitblit.h` 中的 C++ 模板。`ra2_legacy_ripple` 需要旧式的位标记，
  当前游戏结构使用多个 bool。这两个函数都保留了独立名字。
* `_ftol` 从 x87 栈顶取值，不能按普通 C 接口传浮点参数。`_Int3` 是调试断点。

`--test` 直接运行编译得到的 ELF，核对矩形裁剪、音频解码、LCW、VQA、
体素、16 位颜色、带深度的图块、旧版变形及半透明绘制、迷雾裁剪和环绕。
测试用固定输入和独立缓冲区，不需要游戏素材。它没有覆盖全部汇编入口，
也没有验证游戏整局运行。
