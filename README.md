# 寒淋输入法 · HanLin-IME

<img src="docs/icon.png" width="72" height="72" alt="寒淋输入法图标">

寒淋输入法是 Windows 10 / 11 x64 上的本地全拼输入法。以万象拼音 Base 18.2.3 为方案和词库基础，使用 librime 1.17.0 处理拼写、候选和学词，窗体、托盘菜单、设置和词库管理由寒淋提供。安装后可离线打字，换机时可选用自建云同步。

**[下载 2.3.1 安装包](https://github.com/TangSong777/HanLin-IME/releases/download/2.3.1/HanLin-Setup-2.3.1.exe)** · [所有版本与校验文件](https://github.com/TangSong777/HanLin-IME/releases) · [更新日志](CHANGELOG.md)

## 安装和升级

### 第一次安装

1. 从 Release 下载 `HanLin-Setup-2.3.1.exe`，运行后确认 Windows 的管理员提示。
2. 安装完成后按 `Win+空格`，选择「寒淋输入法」。
3. 在记事本输入 `nihaowoshi`。拼音栏显示 `ni'hao'wo'shi`，按空格提交首选。在有文本输入框的地方短按 `Shift` 可在寒淋的中文和英文模式间切换；桌面、按钮、列表等没有输入框的位置短按 `Shift` 不会切换，按键照常交给系统。

安装包自带一套寒淋全拼和部件反查所需的字表、词表与字级语法模型。安装包面向 x64 Windows，包含供 32 位和 64 位应用分别加载的 TSF 组件。

安装包的校验值见同一个 Release 中的 `SHA256SUMS.txt`。在下载目录运行以下命令，将输出与文件中的 SHA-256 比对。

```powershell
Get-FileHash .\HanLin-Setup-2.3.1.exe -Algorithm SHA256
```

### 覆盖升级

直接运行 2.3.1 安装包覆盖原程序。新版后台兼容旧前端，但新版前端需要新版后台；若自行配置了后台启动路径，请同步更新。安装器给新版 TSF 组件使用独立文件名，已打开的应用可以继续持有原组件。如果某个应用还在用旧版输入法，重开该应用即可。用户目录可从托盘菜单的「打开数据文件夹」查看，默认是 `%APPDATA%\HanLin`。

| 原有内容 | 升级后 |
| --- | --- |
| 自定义短语 | 继续读取 `custom_phrase.txt` 中的词条、编码和权重 |
| 雾凇学词与已导入的词频 | 首次升级以 Rime 快照迁移到 `wanxiang.userdb`，按万象字表对齐能识别的拼音编码，保留原始词库 |
| 打字统计 | 沿用原 `stats.log` 历史，并读取已有的统计开关 |
| 窗口、候选外观和其他本机偏好 | 继续读取用户目录的 `hanlin.custom.yaml` 等配置 |
| 旧方案的高级拼写补丁 | 定制过的规则需参照 `wanxiang.custom.yaml` 的字段重新配置 |

换成万象词表和语法模型后，部分候选会重新排序。备份词条时可在词库管理界面导出；需要带走本机历史和界面配置时，可备份整个用户目录。

## 日常输入

| 操作 | 效果 |
| --- | --- |
| 短按 `Shift` | 在输入框内切换中英文，提示出现在光标附近，缺少光标位置时移到屏幕中下方；没有输入框时不切换 |
| `Space` / 主键盘 `1`–`5` | 提交当前候选 / 选择本页对应编号 |
| 音节后按主键盘 `7` / `8` / `9` / `0` | 指定一声 / 二声 / 三声 / 四声，如 `chang8an7` 筛出「长安」 |
| `=` / 翻页后的 `-` | 向后 / 向前翻页 |
| 拼音栏中的 `'` | 自动标出音节边界。可手动输入 `xi'an` 区分读音 |
| `Enter` / `Shift+Enter` | 提交原始拼写，手动输入的单引号会保留 |
| `Backspace` / `Shift+Backspace` / `Ctrl+Backspace` | 删除一个字符 / 一个音节 / 清空当前拼音 |
| `←` / `→`，`Shift+←` / `Shift+→` | 移动一个字符或一个音节，到两端可循环 |
| `Tab` / `Shift+Tab` | 在音节之间前后移动 |
| 小键盘数字和运算符 | 按键面原义参与输入，可和拼音组成同一条候选 |

- **混合输入**　输入 `keai`，用小键盘打 `258`，再打 `shenmi`，可以整句提交「可爱258神秘」。
- **标点与拼音**　第一页的 `-`、组合时用 `Shift+-` 输入的 `_` 都会留在拼音栏里。`/` 也可留在拼音栏中，继续编辑和选词。需要 ASCII 小数点时可用小键盘 `.`。
- **英文**　中文模式可使用随附的常用英文词、个人短语及补全。英文模式下，普通键交给 Windows，使用美国键盘布局时按该布局输入。应用快捷键和 `F1`–`F12` 仍由应用接收。
- **计算与查询**　输入大写 `V` 加算式，例如 `V(1+2)*4`，按空格上屏结果。输入 `` ` `` 加部件拼音可反查汉字，输入 `orq` 可查看日期。

## 整句纠错和重学

- 试打 `qingbangwodakkaizhegewenjian`，多按的 `k` 仍留在拼音栏中，候选可给出「请帮我打开这个文件」。右键可查看纠错说明，记住或忽略本次纠错。
- 在「设置 → 纠错」调整强度、错误类型、学习开关和搜索上限，或使用离线测试。
- 右键移除候选后，可以分开选字重新组成该词两次，或用其他编码选一次整词。也可在「词库管理」取消「待重学」。

## 设置

在托盘菜单打开「设置」。焦点位于分类栏时，按 `←` / `→` 切换，`Home` / `End` 跳到首尾分类。按 `Tab` 进入当前页，`Shift+Tab` 从第一个选项返回分类。切换分类时保留编辑内容，保存失败后可直接重试。

## 词库、统计和云同步

**词库管理**　从托盘菜单打开「词库管理」，可增删改短语、导出当前词表，或预览并导入 UTF-8 TSV。按 `Ctrl+F` 选中搜索词，按 `↓` 或 `↑` 定位首尾结果，回车编辑，`Esc` 清空筛选。点击权重列可按数值排序。导入按词条与编码去重，同键权重不同会在预览中提示。应用后重新部署词表。随安装包提供的词条见 [自定义字词总表](docs/CUSTOM-WORDS.md)。

**候选偏好**　从「词库管理」进入。按 `Ctrl+F` 查找候选或编码，`↑` / `↓` 或 `Shift+F3` / `F3` 循环定位，回车编辑当前匹配项的权重。权重和固定位置可单独填写，点击列标题按数值排序。编辑中按 `Esc` 撤销当前格的修改，再按 `Esc` 清空查找。按 `Ctrl+S` 保存列表里的全部规则。

**打字统计**　从托盘菜单打开「打字统计」，查看当日、本周、本月和累计字数，以及日期趋势。全新配置默认关闭记录。要开启，可编辑用户目录里的 `wanxiang.custom.yaml`，在已有的 `patch:` 下加入 `stats_enabled: true`，再到「词库管理」点击「一键部署」。统计按输入法产生的上屏字符记录，英文模式中直接交给应用的按键由应用处理。历史保存在本机的 `stats.log`。

**云同步**　在「设置 → 数据 → 云同步」用自建服务对应的 Authenticator 动态验证码配对，之后可点「立即同步」。配对后默认在每天空闲时同步一次，可在设置中关闭。同步范围包括用户配置、自定义词条、学习词频和改过的词库资源。打字统计留在本机。详见 [配对、换机与冲突恢复](docs/CLOUD-SYNC.md)。

## 常见问题

- **安装后某个应用仍然打不出中文**　重开该应用，再按 `Win+空格` 确认已选寒淋。可以先在记事本测试；若仅在某个游戏或自绘输入框中出现，请在反馈中注明应用版本、窗口模式，以及同一输入框使用微软拼音的结果。
- **想继续用自己的主题或皮肤**　把素材放在用户目录，按已有的 `hanlin.custom.yaml` 配置载入。安装包提供 HanLin 内置暖白候选窗，主题与候选样式见 [HanLin 系列设计规范](docs/HANLIN-SERIES.md)。
- **反馈问题**　请带上寒淋版本、Windows 版本、可复现步骤和必要截图。 [GitHub Issues](https://github.com/TangSong777/HanLin-IME/issues)

## 源码和构建

| 位置 | 用途 |
| --- | --- |
| `src/HanLin/` | TSF 文本服务、后台、托盘和设置工具 |
| `rime-config/` | 万象全拼、寒淋默认配置、公开词表及资源 |
| `src/WeaselUI/` | 候选窗排版、绘制与交互 |
| `src/installer/` | 双架构组件与离线安装包的构建 |
| `src/test/` | 输入、候选窗、词库工具、同步及安装器回归 |

构建需要 PowerShell 7、Visual Studio 2022 的 C++ 桌面开发工具、Windows SDK、CMake、Ninja、Boost 1.82 和 .NET Framework 4.8 构建环境。制作安装包需要 Inno Setup 6.6 或更新版本。

请从当前 [librime 源码](reference/librime-reference) 及 Lua、Octagram、Predict 插件构建 x64 引擎，使用 Release 配置并启用 `BUILD_STATIC=ON`、`BUILD_MERGED_PLUGINS=ON` 和 `ENABLE_LOGGING=OFF`。发行引擎的源码指纹和构建选项见 [引擎清单](src/build-support/release-engine.json)。干净构建可用 `-EngineIncludeDir` 指定包含 `X11/keysym.h` 的 librime 依赖头文件目录。`WEASEL_BOOST_ROOT` 可指定本机 Boost 目录。

将引擎和来源清单放在 `.local-build-inputs/rime.dll` 和 `.local-build-inputs/rime.dll.json`，或通过 `-EngineDll` 指定 DLL 路径。清单按 `src/build-support/release-engine.json` 的格式记录来源、版本、工具链、依赖、功能、选项及 SHA-256。加载 `src/build-support/HanLinBuild.ps1`，对实际编译的 librime 源码根目录运行 `Get-HanLinEngineSourceFingerprint` 和 `Get-HanLinPluginFingerprints`，记录核心和三个插件的指纹。构建时优先读取 DLL 旁的清单，缺少时才读取发行记录。打包时再次核验构建记录和引擎。

```powershell
$stage = Join-Path ([IO.Path]::GetTempPath()) ("HanLin-IME-" + [guid]::NewGuid())
.\src\build-hanlin.ps1 -OutputRoot "$stage\build" -BuildRegression
.\src\installer\build-installer.ps1 -BuildRoot "$stage\build" -OutputDir "$stage\package"
```

使用独立资料目录和隔离的服务端点进行回归，保留整句纠错、反馈、重学与插件测试记录。历史 Weasel 工具和 src/INSTALL.md 仅用于上游参考。

默认从 `rime-config` 预编译公开词库，产物写入 `src\installer\output`。版本号统一从 `src\installer\HanLin.iss` 读取。开发提交进入 `snapshot`，发布时将通过验收的提交快进到 `master`，再推送版本标签与 Release。

## 许可与来源

- 寒淋应用代码及基于小狼毫的候选渲染代码采用 GPL-3.0。 [项目许可证](LICENSE) · [小狼毫](https://github.com/rime/weasel)
- librime 输入引擎采用 BSD-3-Clause。 [librime 1.17.0](https://github.com/rime/librime/tree/1.17.0)
- 引擎包含 librime-lua、Lua 5.4.7、librime-predict 和 librime-octagram。插件及 Lua 的声明见 [引擎组件许可](rime-config/licenses/engine-plugins.txt)，octagram 插件使用 GPL v3，区别于下方的语法模型。
- 万象拼音 Base 18.2.3 和万象词库由 amzxyz 与贡献者维护，按 CC BY 4.0 使用。寒淋调整了全拼配置、词表与 Lua 组件。 [上游版本](https://github.com/amzxyz/rime-wanxiang/releases/tag/v18.2.3) · [词库授权范围](https://github.com/amzxyz/rime-wanxiang-data/blob/main/LICENSE-SCOPE.md)
- 字级语法模型 `zh-hans-t-essay-bgc.gram` 采用 LGPL-3.0。 [模型与许可证](https://github.com/lotem/rime-octagram-data/tree/hans)

同系列还有 [寒淋笔记](https://github.com/TangSong777/HanLin-Notes) 和 [寒淋待办](https://github.com/TangSong777/HanLin-ToDo)。
