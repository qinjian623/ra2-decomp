# Linux 菜单和画面文字

```sh
ra2 --language zh --menu
ra2 --language en --menu
ra2 --font-license
```

`--language zh` 启用简体中文，`--language en` 使用英文提示。也可以设置 `RA2_LANGUAGE=zh` 或 `RA2_LANGUAGE=en`。未指定时依次读取 `LC_ALL`、`LC_MESSAGES` 和 `LANG`。例如 `LC_ALL=C.UTF-8` 会覆盖 `LANG=zh_CN.UTF-8`。本地化仅改变界面显示，不改游戏文件、快捷键配置、文件名或房间名。

原版模板先查已载入的 CSF 和 `GAME.FNT`。存在可显示的原版译文时，保留原文和字形。找不到对应译文时，中文模式会查询 `chinese.inc`，缺少中文支持时保留原有英文界面。没有游戏资源也可显示内置的中文菜单和测试提示。

编辑框和列表在原版字体缺字时还可使用 14 像素字形。它们覆盖系统字体中的基本汉字区（U+4E00 至 U+9FFF）、假名、部分拉丁字母、西里尔字母和标点。选择英文界面后仍可显示中文存档描述和模型文件名。影片播放器优先用 `GAME.FNT` 显示字幕，找不到时改用内置字形。字库不包含所有生僻字或表情符号。即使字形缺失，编辑和保存也会保留原始文字。

## 编译

中文支持默认开启。编译机需要 Noto Sans CJK SC 常规体、`fc-match`、`pkg-config`、FreeType 开发包和能编译 C++17 的宿主机编译器。只使用系统已安装且注明 SIL Open Font License 1.1 的 Noto Sans CJK SC。生成器不联网。可先检查当前主机。

```sh
fc-match -f '%{family[0]} %{file}\n' 'Noto Sans CJK SC:style=Regular'
pkg-config --modversion freetype2
```

在现有游戏构建目录重新运行 CMake。配置时若找到兼容字体，会输出词条和字形数量。缺少可选依赖时仍可编译英文版。传入 `-DRA2_CHINESE_MENU=OFF` 可明确关闭。生成器在宿主机上运行，32 位游戏无需额外安装 32 位 FreeType。生成的字形表放在构建目录下的 `menu-font/`，不写入游戏目录。

`make_glyphs.cpp` 按词表生成 12、14、16、22 和 42 像素的点阵，并将系统字体自身的版权声明和 `OFL-1.1.txt` 一并写入游戏。可用 `ra2 --font-license` 查看当前构建使用的字体说明。

## 添加文字

- 固定标签在 `chinese.inc` 中添加英文原文或 `GUI:` 键及译文。重复键会让生成器报错。
- 动态提示在 `status.inc` 里添加完整格式。用 `#` 表示数字，用 `*` 表示可翻译的已知任务或状态，用 `@` 表示需原样保留的名称。占位符按原有顺序排列。
- `pixels::Canvas::label` 会自动绘制已翻译的标题和提示。用 `i18n::measure(text, height)` 检查中文像素宽度。无法显示时返回 -1，调用处继续使用原有字体。
- `i18n::measure_control(text)` 检查编辑框或列表中的非 ASCII 文字，宽度与当前界面语言无关。
- 新按钮和静态标签由 `game::MenuText` 在绘制时翻译。普通文件列表和文本框保留原始内容。对于自己添加的固定列表提示，可调用 `i18n::translate("...")`，不要把玩家输入交给翻译函数。

## 验证

在开启 `RA2_BUILD_ENGINE`、`BUILD_TESTING` 和中文支持的构建目录内运行以下命令。

```sh
cmake --build . --target ra2 ra2_font_test ra2_label_test ra2_label_fallback_test --parallel 1
ctest -R '^game_(font|font_license|menu_text|menu_zh|labels_zh|labels_en|label_fallback)$' --output-on-failure
```

`game_label_fallback` 单独编译不含中文字形表的程序。其余测试检查原版 CSF 优先级、中英文选择、动态数字和名称、按键文字的可用宽度，以及 RGB565 绘图超出屏幕时的裁剪。未启用中文时不会生成 `ra2_label_test` 或注册需要系统字体的测试。
