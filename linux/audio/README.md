# Linux 音乐、语音和音效

`ra2::audio::Library` 按游戏的 INI 配置列出当前可播放的项目。它使用原引擎读取 WAV、IDX 和 BAG，经过 DirectSound 兼容层送给 SDL。没有音频设备或资源时，列表为空，菜单仍可设置音量。

| 类型 | 配置文件 | 实际音频 |
| --- | --- | --- |
| 主题音乐 | `THEMEMD.INI` 或 `THEME.INI` 的 `[Themes]` | `Sound` 指定的本地 WAV，也会在 `THEMEMD.MIX`、`THEME.MIX` 中查找 |
| EVA 语音 | `EVAMD.INI` 或 `EVA.INI` 的 `[DialogList]` | 每项的 `Allied`、`Russian`、`Yuri` 分别指定 WAV |
| 音效 | `SOUNDMD.INI` 或 `SOUND.INI` 的 `[SoundList]` | `Sounds` 指向单独的 WAV 或 `AUDIO.IDX` 和 `AUDIO.BAG` 中的样本，支持 `AUDIOMD.MIX` 或 `AUDIO.MIX` |

三类配置各自优先读取带 `MD` 的文件。只有文件缺失时才读取较早版本的配置。
音效包按 `AUDIOMD.MIX`、`MixFiles/AUDIOMD.MIX`、`AUDIO.MIX`、`MixFiles/AUDIO.MIX` 的顺序查找。也可以把 `AUDIO.IDX` 和 `AUDIO.BAG` 一起放在游戏目录，支持第一版和第二版索引。两份文件必须同在目录中或同在一个包里。只解出其中一份可能导致音效无法播放。

只有 `SOUND.INI` 和单独的 WAV 时，菜单也能试听。`Sounds=$PLAIN` 会先找 `PLAIN.WAV`，找不到可用的 WAV 时再找包里的 `plain`。两种来源可混用。单独的音效文件支持 PCM 和 IMA ADPCM，每条音频数据最多 512 KiB。菜单只在播放时读取音频数据。原引擎缓存共 1 MiB，包含每个音频块的管理信息。需要同时载入的样本放不下时，试听列表会跳过该音效。重复引用同一个样本只占一份空间。

音乐使用 `ThemeClass` 读取曲目，再交给引擎的 `AudioStreamerPlayWAV` 播放本地文件。语音由 `VoxClass::PlayIndex` 播放，音效由 `VocClass::PlayGlobal` 播放。音乐、语音和音效各有独立音量，可以同时播放。缺少音效包时仍可播放已找到的音乐和语音。

## 菜单和对局调用

在主线程上先创建 `game::Packages` 并调用 `mount_core()`，然后创建 `audio::Library audio(packages)`。销毁顺序相反，确保音频流停止后再关闭 MIX。没有现成的资源包时，可以用默认构造函数。创建音频库后再读取音量设置。

- `Library::current()` 返回当前实例。一个进程只使用一套引擎音频对象。
- `items()` 返回列表。`name` 是 INI 条目名，`side` 为 0、1、2 时分别代表盟军、苏军、尤里，通用条目为 -1。音乐还提供语言包中的曲名 `title` 和时长 `seconds`。
- `play(index)` 按列表下标播放，`play(kind, name, side)` 按类型和名称播放。`next(kind)` 和 `next(kind, -1)` 可在同类项目中循环切换。
- 在菜单或对局每轮处理事件时调用 `poll()`，这样语音队列和音效会继续更新。
- `volume(kind, value)` 接受 0 到 1，直接更新原引擎的选项。`stop(kind)` 只停止一类，`stop()` 全部停止。

## 音频设置

运行 `ra2 --menu`，进入 Media 的音频页。拖动滑块即可调节音乐、音效和语音的音量，也可以选中滑块后按方向键微调。选择 Music、Effects 或 EVA 后，双击条目或按回车开始试听。Prev 和 Next 循环切换同类条目，Stop 停止试听。Shuffle 和 Repeat 只用于音乐，分别在当前曲目播完后换一首或重播。二者只能选一个。

Save 将设置应用到当前游戏，由菜单保存到用户配置。Cancel 或 Esc 会恢复打开窗口时的音量和播放选项。退出窗口时停止试听。找不到音频或无法打开设备时，仍可保存音量。

菜单使用原对话框资源 184。创建 `audio::OptionsDialog` 后调用 `OwnerDraw::Begin_Dialog(OptionsDialog::resource, OptionsDialog::process, 0)`，设置 `DWL_USER` 指向结果变量，再调用 `populate(window)` 和 `OwnerDraw::Display_Dialog(window)`。窗口打开期间每轮调用 `OptionsDialog::poll()`，其中已经调用音频库的 `poll()`。保存和取消都返回 18，只有保存会设置 `applied`。音频库应在关闭对话框后再销毁。

## 演练音效

`--mission-test` 启动时会在临时目录中合成十一段短音，写入 `AUDIOMD.MIX` 和 `SOUNDMD.INI`。选择单位、移动、开火和放置建筑时由引擎播放。它们使用音效音量，不含人声或原版资源。缺少音频设备时仍会读入相同的音效名称，让联机双方和存档使用相同的编号。

指定游戏目录后，程序会按 `SOUNDMD.INI` 或 `SOUND.INI` 的 `[SoundList]` 查找与演练同名的音效。下表中的六项优先使用 `RULESMD.INI` 或 `RULES.INI` 的 `[AudioVisual]` 指定的名称。

| 演练音效 | 规则中的设置 |
| --- | --- |
| Click | GenericClick |
| Signal | GenericBeep |
| Deny | ScoldSound |
| Construct | Construction |
| Break | BuildingDieSound |
| Ready | CreateUnitSound |

每个事件取 `Sounds` 中第一个能播放的短样本，先读同名 WAV，再查音效包。单段上限 512 KiB。缺少或损坏的样本保留原合成音。
本地声音只保存在本机内存中，读档和联机仍沿用原事件编号。程序不会把单独放在目录里的 IDX 和包内的 BAG 拼在一起。

演练会在临时目录生成 14 段电子提示音和 `EVAMD.INI`。如果游戏目录提供 `EVAMD.INI` 或 `EVA.INI`，程序会按 `[DialogList]` 中相同的事件名查找本机语音。例如建造完成时，`EVA_ConstructionComplete` 下的 `Allied`、`Russian` 或 `Yuri` 指定当前阵营的 WAV 基名（最多 8 个字符，不带扩展名）。只有相应的音频可读、格式受支持时才会使用。没有相应阵营、文件缺失或损坏时，原 EVA 通道播放演练生成的提示音。下单、暂停生产、取消、建造完成和基地遇袭各有不同的声音。可用语音滑块单独调节提示音音量。单人演练按空格暂停时，音效和提示音都会暂停。

对局会查找本机游戏目录里的 `THEMEMD.INI`，没有这个文件时再找 `THEME.INI`。可以用 `linux/toolchain/run.sh --game-dir "/path/to/game" --mission-test --base-battle --language zh` 指定目录。游戏目录和它的 `MixFiles/` 子目录都能放音乐包。每种包先查游戏目录，再查子目录。程序会同时读取 `THEMEMD.MIX` 和 `THEME.MIX`，两个包有同名曲目时以 `THEMEMD.MIX` 为准。程序会在开局前打开曲目，按需从本地 WAV 或 MIX 读取声音。不会把本地曲目写进存档、录像或发给其他玩家。每台电脑可以用自己的音乐。

只播放 `[Themes]` 登记的普通曲目，最多读取 128 首。跳过缺失或损坏的 WAV 和 `Normal=no` 的曲目。标题来自 `RA2MD.CSF` 或 `RA2.CSF`，找不到翻译就显示曲目节名。没有可用曲目时使用本项目合成的《晨光》和《货运线》。战役换关或读档时，会按当前关卡重新检查曲目中的 `Scenario` 限制。当前曲目仍可用时继续播放，回到尚未开放这首曲目的关卡时会停止它。

自制任务可以用[动作 19、20、21](../native/scenarios.md#在任务中播放音效音乐和语音)播放音效、音乐和语音。战役中任意一关使用动作 20，两首合成曲都会加入可选列表，排在本机曲目之后。

单机时按 Esc 进入设置，打开声音选项，选中曲目并点播放，也可以双击曲目。停止播放后会记住关闭状态。拖动音乐音量不会改变单位音效的音量。暂停会暂停当前曲目，继续后从原位置播放。联机时会使用本机保存的音乐、音效和提示音设置。窗口失去焦点时会暂停背景音乐，对局继续。

## 验证

在已启用 `RA2_BUILD_ENGINE` 和 `BUILD_TESTING` 的目录运行以下命令。

```sh
cmake --build . --target ra2_audio_dialog_test ra2_playback_test ra2_wave_test ra2_bootstrap_test audio_driver_test dsound_test --parallel 1
ctest -R '^(game_local_music|game_trial_audio|game_audio_dialog|game_audio_playback|game_audio_library|game_audio_driver|game_wave_format|native_dsound|native_dsound_no_device)$' --output-on-failure
```

测试自行生成 MIX、INI、WAV、IDX、BAG 和 CSF，使用 SDL 的虚拟音频设备读取实际混音结果。检查内容包括 44.1 kHz 立体声、8 位单声道、IMA ADPCM、含奇数字节元数据的 WAV、音量、叠加、停止和重新打开。对话框测试用 SDL 发送按键和鼠标事件，检查无资源时的设置、曲目显示、试听、保存、取消和关闭。测试不读取零售游戏资产。

`game_local_music` 使用中英文曲名、散装 WAV 和 MIX 内的 WAV，检查切歌、列表循环、暂停、静音、阵营筛选和换关后的曲目。读档后再用不同的波形检查三种阵营语音、六种本机音效、缺少对应文件时的提示音和只有语音没有音乐的目录。

`game_trial_audio` 在虚拟设备上检查静音、半音量和满音量下的选中音，移动和读档后的攻击、开火、车辆爆炸音效。生产演练还检查建造、训练、步兵阵亡、采矿命令和建筑爆炸的音效。测试关闭音效后检查下单、取消、暂停生产和建造完成的提示音，再检查语音滑块的三档音量和暂停、恢复。无声卡时也会测试对局能否正常结束。音乐测试通过对局菜单选择第二首曲目，检查暂停、继续、静音、停止、播放和读档后的混音输出。
