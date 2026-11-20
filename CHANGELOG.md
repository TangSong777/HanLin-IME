# 寒淋输入法更新日志

版本号遵循 [语义化版本](https://semver.org/lang/zh-CN/) 的 `MAJOR.MINOR.PATCH` 三段式，
当前处于 `0.x` 阶段（`1.0.0` 才谈稳定）。

## 版本号由谁定

**版本号只在项目所有者明确指令后更新。** 日常改动（加词、修 bug、改文档、调参数）
**只改本地文件并部署验证，不提交、不推送、不升版本、不打标签、不重建发布包**。

始终保持**一个稳定版本**（当前 `1.0.0`）；改动先累积，等指令再一并定稿发布。

收到「更新版本」的指令后，按这个顺序做：

1. 完整读取 `PENDING-CHANGES.md` 账本，并对照 `git log <上一个标签>..HEAD` 查漏
2. 按下面的模板写发布日志，补进本文件；逐条核对账本条目都已写入
3. 统一提交并推送（此前累积的所有改动）
4. 同步 `src/installer/HanLin.iss` 与 `src/HanLin/HanLinVersion.rc` 的版本号
5. 打包 → 打标签 → 发 Release（`--latest`）→ 校验资产哈希
6. 清空 `PENDING-CHANGES.md`（保留标题与说明，更新「当前稳定版本」）

> **改动账本**：每次改动都要往 `PENDING-CHANGES.md` 追加一条
> （类型 / 内容 / 文件 / 验证 / 影响）。它是发版时唯一的清单来源，
> 避免改动散落在多轮对话里被漏记 —— 尤其防止「修了 bug 却没写进发布说明」。

> 例外：仅当指令本身要求同步（如「回滚」「同步仓库」）时，才单独提交与推送。

### 发布日志模板

```markdown
## x.y.z — YYYY-MM-DD

**类型**：MAJOR / MINOR / PATCH（一句话说明为什么是这个位）

### 新增
- 用户能感知的新能力（写清怎么用、例子）

### 修复
- 修了什么、之前错在哪、现在怎样

### 变更 / 移除
- 行为调整、配置改名、词条调整

### 升级影响
- 需要重新部署？需要重启？需要卸载旧版？不兼容点？

### 验证
- 实测过的命令与结果（测试项数、探针输出、哈希）
```

## 版本位怎么定

| 变更性质 | 升级位 | 判定标准 | 本项目示例 |
|---|---|---|---|
| 不兼容的大改 | `MAJOR` | 安装布局、引擎、配置格式发生用户可见的破坏性变化 | 尚未发生（留给 `1.0.0`） |
| 成体系的新能力 | `MINOR` | 新增一种输入方式、整套配置或大范围重构 | `0.0.6 → 0.1.0`（混合造句） |
| 修 bug / 调参 / 换词库 / 局部小功能 | `PATCH` | 使用方式不变；单点增强（如给某个键加一种行为）也归此位 | `0.0.1 → 0.0.6`、`0.1.1 → 0.1.2` |

一次发布里混合了多种变更时，取**最高位**。例如「新特性 + 修 bug」→ 升 `MINOR`，
`PATCH` 归零。

## 1.0.0 — 2026-11-20

**类型**：MAJOR（首个正式版：自研前端稳定、词条工具、图标系统、文档重构）

### 新增
- **词条管理工具**：`src/tools/WordManager.vbs` 双击启动「自造词管理」窗口，可列出、查找、添加、编辑、删除词条，一键部署（后台调用 `HanLinHost.exe --deploy`，带备份与回滚）。安装包新增开始菜单入口。
- **输入法图标系统**：系统切换入口、任务栏语言栏、Shift 浮动提示统一使用「淋」字图标（珊瑚红三点水 + 黑色「林」），由 `gen-hanlin-icon.py` 从同一份字形生成 11 种尺寸。
- **中英状态提示**：Shift 切换中英文时在光标旁显示「中」/「英」图标，优先放在光标左下方，遇到候选框或屏幕边缘时移动提示本身，2 秒后消失。
- **自定义英文词大小写匹配**：精确匹配和前缀补全忽略输入大小写，候选依次为标准词、全小写、全大写，相同文本合并。例如 `CHAtgpt`、`CHatG`、`chatg` 都会给出 `ChatGPT`。
- **README 重构**：新增 HanLin 前端、图标系统、词条工具三节，更新项目结构、版本历史与目录，全文 725 行。

### 修复
- **词条工具启动**：`.vbs` 启动器补 `-WindowStyle Hidden`，此前 `Run(..., 0, False)` 把 PowerShell 控制台和 WinForms 窗口一起隐藏，双击后无反应且残留黑窗。
- **输入法名称词条**：删除 `cn_en.txt` 里「智能ABC」系列 8 行，避免 `zhine` 等前缀被补全成输入法名称。

### 变更 / 移除
- **移除 cn_en 中英混排词库**：`rime_ice.custom.yaml` 删除 `table_translator@cn_en`，963 条中英混排词条（X光 / T恤 / 红Buff 等）不再参与候选。造句英文只来自 `custom_phrase.txt` 生成的白名单。
- **词表清理**：删除 83 条旧大小写重复，保留 116 条词条（92 英文 / 22 中文短码）和 79 条造句记录。
- **输入法名称**：兼容前端的简体中文入口改为「寒淋输入法」。
- **任务栏图标**：扩大珊瑚红外框和字形，加粗描边。

### 升级影响
- 覆盖安装即可。首次启动会按新数据指纹重建一次编译缓存（约 1–2 分钟）。
- 旧版词条工具若曾手动改过 `custom_phrase.txt`，新版工具会保留中文短码与权重。

### 验证
- 词条工具：列表 116 条、添加/删除/部署全部通过，无黑窗。
- 图标：双架构前端、Shift 切换、透明绘制、随包 Color-P 候选窗资源全部核对。
- 英文大小写：`Desk` → Desktop、`GitH` → GitHub、`ChatG` → ChatGPT、`CHAtgpt` → ChatGPT。
- 数字、符号和 `cC` 计算器 198 项引擎回归通过；前端 x64/x86 各 10 项隔离回归通过。

## 0.2.3 — 2026-11-19

**类型**：PATCH（前端稳定性修复，无破坏性变更）

### 修复
- **按键写锁**：按键在取得 TSF 写锁后进入引擎；暂时失败的上屏文本会在同一输入上下文补写一次，避免丢字。
- **候选窗定位**：TSF 坐标不可用时依次尝试 Win32 光标位置、宿主窗口内锚点；布局恢复后重新定位，不再停在旧位置。
- **会话回收**：同一客户端重连时回收旧会话，候选操作校验列表版本，避免操作到已失效的候选列表。
- **前后端产物一致**：`build-hanlin.ps1` 与 `HanLinBuild.ps1` 使用同一批构建产物，避免版本错配。

### 验证
- 新增 `src/test/TestHanLin/HanLinFrontendRegression.cpp`，x64、x86 各通过 10 项隔离前端回归。
- 数字、符号和 `cC` 计算器另通过 198 项引擎回归。

## 0.2.2 — 2026-11-18

**类型**：PATCH（修复与内部一致性优化，无破坏性变更）

### 新增
- **旧编译缓存自动刷新**：启动时比对随包数据指纹（`hanlin-data.revision`），不一致就用临时目录重新编译，成功后原子替换 `build/`；编译失败则回退到上一次成功的缓存，不会卡在旧词库上。
- **用户数据迁移脚本**：安装目录新增 `Migrate-HanLinUserData.ps1`，可把小狼毫（或备份）的配置、短语、学习词频迁入寒淋，默认生成新目录并切换 `HKCU:\Software\HanLin\UserDataDir`。

### 修复
- **版本号单一来源**：前端版本改由 `src/installer/HanLin.iss` 的 `MyAppVersion` 驱动（CMake 生成 `HanLinVersionDefs.h`），不再手工同步 `HanLinVersion.rc`。
- **打包校验**：`build-installer.ps1` 现在校验 `HanLinBuild.json` 的版本与源码指纹、每个产物的 SHA256、`mixed_tokens.dict.yaml` 与白名单生成结果一致，不一致直接报错。
- **打包退出码**：`HanLinHost.exe --deploy` 改用 `ProcessStartInfo` 获取可靠退出码（此前 `Start-Process` 对 GUI 程序恒为 1）。

### 变更 / 移除
- 造句词表去重，并补齐 `STM32CubeIDE`、`STM32CubeMX` 两个型号（编码 `stm32cubeide`、`stm32cubemx`）。
- `docs/CUSTOM-WORDS.md` 概览改为「动态数字（引擎识别）」，不再统计 `numeric.dict.yaml`。

### 升级影响
- 覆盖安装即可；首次启动会按新数据指纹重建一次编译缓存（约 1–2 分钟），之后启动不再重建。

### 验证
- 隔离测试覆盖新装配置、旧缓存升级与恢复、词库迁移。
- 198 项数字、符号和计算器回归通过。

## 0.2.1 — 2026-11-18

**类型**：PATCH（恢复一项局部功能 + 文档同步，无破坏性变更）

### 新增
- **中英文混排恢复**：拼音与白名单英文可以混排成句，例如 `wozhendehenxihuanshiyongcodexzhezhonggongju` → 「我真的很喜欢使用Codex这种工具」。

### 变更 / 移除
- 英文混排**只认白名单**：句子里的英文只来自 `custom_phrase.txt` 生成的 `mixed_tokens.dict.yaml`（91 个白名单词 + ESP32/STM32/示例词条），`cn_en` 的 1000 多条中英混排词与任意英文单词都不参与造句。
- 数字混排保留（`youyijianshiqingshishuo32meiyou26da` → 「有一件事情是说32没有26大」）。

### 升级影响
- 需要重新部署（`HanLinHost.exe --deploy`）并重启输入法进程；已安装 0.2.0 的用户直接覆盖安装即可。

### 验证
- `dict-probe --query wozhendehenxihuanshiyongcodexzhezhonggongju` → 候选 1「我真的很喜欢使用Codex这种工具」。
- `dict-probe --query codex` → `Codex` / `codex`。
- `docs/CUSTOM-WORDS.md` 重新生成：英文 91 / 中文 22 / 型号 3 / 数字 100000。

## 0.2.0 — 2026-11-18

**类型**：MINOR（自研 TSF 前端 + librime 1.17.0 + 仓库改名，属于成体系的新能力；安装布局变化较大，但版本号按用户要求定为 0.2.0）

### 新增
- **自研 TSF 前端**：`HanLinTip` 文本服务 + `HanLinHost` 引擎进程，不再依赖 Weasel 的 `weasel.dll`。x64 与 x86 文本服务共享一个 librime 实例，候选窗口复用现有 SSF 渲染库。
- **librime 1.17.0**：基于 `33e7814` 移植数字音节、全符号、逐字学词和相关测试；保留 Lua 5.4.7、librime-lua e3912a4、octagram dfcc151、predict 920bd41。
- **数字动态音节**：连续数字由 librime 动态识别，移除 `numeric.dict.yaml`（10 万条枚举词库），支持前导零、长数字和带数字的自造词。
- **标点参与造句**：`，`、`。`、`-` 可作为字面音节参与整句候选。
- **五组拼音纠错**：`gn → ng`、`mg → ng`、`iou → iu`、`uei → ui`、`uen → un`。
- **连续逐字选词记忆**：`translator/enable_auto_phrase`，同一会话内相邻选字间隔 ≤5 秒时学习 2–5 字短语。
- **后端重启首键恢复**：TSF 前端收到旧会话被拒绝的回执后，取消未确认的旧组合、重建会话并重发当前按键。
- **寒淋独立部署**：`HanLinHost.exe --deploy` 可独立编译雾凇方案和候选样式；后端从自身目录的 `data` 读取共享资源，以 `Software\HanLin\UserDataDir` 或 `%APPDATA%\HanLin` 作为默认用户目录。

### 修复
- 数字/Steam 重复上屏（`OnTestKeyDown`/`OnKeyDown` 去重判据改为 50ms 时间窗）。
- UWP 便笺无候选窗（`CGetTextExtentEditSession` 的进程判断失败时改用焦点窗口再判断一次）。
- 英文词条支持大写输入（84 个含大写字母的词条各补一条标准大小写编码）。
- 移除 `cn_en` 词库的全部「XX键」候选（36 行）。

### 变更 / 移除
- **仓库改名**：`TangSong777/Color-P` → `TangSong777/HanLin-IME`，项目名「寒淋输入法」。
- **安装包改名**：`Color-P-Setup-x.y.z.exe` → `HanLin-Setup-x.y.z.exe`，安装脚本 `Color-P.iss` → `HanLin.iss`。
- **安装布局变化**：`HKLM\SOFTWARE\HanLin` 登记安装目录，皮肤位于 `ProgramData\HanLin\Skin`，个人词库使用独立用户目录。
- **停用中英文混合造句**：`mixed_tokens` 不再导入（英文白名单只剩精确码 + 前缀补全）。
- **性能优化**：Lua 配置缓存、窗口显示去重、候选更新去重；首候选启动时间中位数 188.7 → 108.8 ms，工作集 35.64 → 16.38 MiB，私有内存 19.84 → 7.87 MiB。

### 升级影响
- **不兼容旧版**：安装布局、注册表、皮肤目录全变，建议先卸载旧版再安装。
- 需要重新部署（`HanLinHost.exe --deploy`）。
- 用户词库需要迁移到新的用户目录（`%APPDATA%\HanLin` 或 `Software\HanLin\UserDataDir`）。

### 验证
- librime 引擎测试 95 项、符号和计算器 177 项、动态数字 21 项、键盘 100 项、SSF 237 项通过。
- 双架构 TSF 命令行探针通过（中文、数字标点混输、`cC` 计算、取消输入）。
- 隔离目录解包后用全新配置启动，双架构 TSF、AppContainer、数字、标点、计算器、跨进程学词通过。
- **待验收**：记事本、Edge、VS Code、便笺四款前台应用的实际按键路由。

## 0.1.7 — 2026-11-06

**类型**：PATCH（连字符行为定稿 + 候选去重 + 词库扩充 + 全库文档清理，无破坏性变更）

### 新增
- 候选去重（`dedupe_filter`）：同一候选的「文字 + 注释」只保留一次，`Markdown` / `Arduino` / `prompt` 等不再出现两份

### 修复
- `-` / `_` 行为定稿：候选框内按 `-` 写进输入串（1 字符、退格一次可删），不直接上屏；已翻页时仍返回上一页。Shift+- 同理写入 `_`。此前尝试让它们像数字一样参与组词，受 librime speller 限制（只认声母 + 韵母组成的音节）无法实现，已回退
- 英文白名单补 `manager` / `session` / `server` / `blogs` / `Cloudflare` / `Steam` / `stream` 七词（白名单 90 条）
- 移除 `en_dicts/cn_en.txt` 的 `Server酱` 两行，`server` 不再被前缀补全带出中文词

### 变更
- `speller/alphabet` 末尾加回 `_`，输入串 `keai_niubi` 的 `niubi` 不再被 speller 丢弃
- 删除 `lua/dash_filter.lua` 与 `DASH` / `USCORE` 占位符词条

### 文档 / 清理
- README：`-` / `_` 四处说明、输入示例、已知限制、项目结构、部署章节同步
- `docs/comparison-with-weasel-and-sogou.md`：`-` / `=` 边界行为、当前状态两处修正
- `docs/build-weasel.md`：加历史标注
- `docs/CUSTOM-WORDS.md`：重新生成（英文 90 / 中文 22 / 型号 3 / 数字 100000）
- 删除 `src/rime/`（旧配置副本）、`src/deploy/`（死脚本）、`src/dist/` 下 4 个探测目录与临时文件
- 上游 `lowercase_candidate_filter.lua`、`short_prefix_filter.lua` 换行符转回 LF

### 升级影响
- 配置与词库有变更，**需要重新部署**（`WeaselDeployer.exe /deploy`）并重启 `WeaselServer.exe`
- 不涉及 TSF DLL 变更，无需重启系统
- `-` / `_` 不再产生「可爱-牛逼」这类整体候选，改为按前后分段

### 验证
- `test_keypad.py` 100 项通过
- `ssf_tests.exe` 237 checks 0 failures PASSED
- `host-regression.exe` PASS
- `panel-bench.exe` PASS
- `docs/CUSTOM-WORDS.md` 与 `custom_phrase.txt` / `mixed_tokens.dict.yaml` / `numeric.dict.yaml` 一致

## 0.1.6 — 2026-10-27

**PATCH**：新增「颠倒输入识别」，回退 0.1.5 的模糊音纠错。

### 新增

- **颠倒输入识别（40 种）**：打反声母韵母顺序时，**输入框保持原样**，
  候选按正确音节给出：

  ```
  uq  →  去 | 取 | 区        ib  →  比 | 必 | 毕
  uj  →  巨 | 举 | 居        vl  →  绿 | 律 | 率
  ```

  覆盖 `i` / `u` / `v` 开头的全部两字母颠倒组合：
  `ia ib ic id ie ij il im in ip iq ir is it ix iy iz`、
  `ub uc ud uf ug uh uj uk ul um un uo up uq ur us ut uw ux uy uz`、`vl vn`

### 变更

- **回退 0.1.5 的模糊音纠错**：平翘舌（zh/z、ch/c、sh/s）与前后鼻音（an/ang、en/eng、in/ing）
  共 8 条规则全部移除。实际使用中干扰大于收益 —— `zong` 也会出「中/种」、
  `sen` 也会出「神/深」，按标准拼音输入反而更顺手

### 为什么颠倒识别只做 40 种

筛选标准是「变体既不是合法音节，也不是任何合法输入的前缀」：

| 开头 | 数量 | 判定 |
|---|---|---|
| `i` / `u` / `v` | 40 ✅ | `i`/`u`/`v` 不能单独成音节（要写 yi/wu/yu），变体切不开，安全 |
| `a` / `e` / `o` | 34 ❌ | 它们是独立音节，`ab` 会被切成 `a`+`b`，派生后会干扰正常输入 |

这个标准直接来自 0.1.4 的教训：当时用同样方式给 74 种组合加派生，
结果 `ol` 能切成 `o`+`l`，导致 `kaol`（想打 `kaolv`）被切坏成 `ka'ol`。

### 升级影响

- **需要重新部署**；安装包内含最新 `rime-config/`
- 已安装用户：覆盖配置文件后「重新部署」即可，不必重装
- 全新安装：装完仍需重启一次（TSF 注册）

### 验证

| 检查 | 结果 |
|---|---|
| `uq` / `uj` / `ux` / `uy` | 去 / 巨 / 许 / 与，preedit 保持 `uq` 等原样 |
| `ia` / `ib` / `ij` / `iq` | 爱 / 比 / 级 / 起 |
| `vl` / `vn` | 绿 / 女 |
| `kaol` / `kaolv` / `kaolvqishi` | 考虑 / 考虑 / 考虑其实（零污染） |
| `zia` / `zai` | 子啊 / 在（各自正常） |
| `zongguo` / `senme` | 总过 / 森么（模糊音已回退） |
| 正常输入 | `nihao` / `zhongguo` / `jintian` / `shijian` 全部正常 |
| 自动化 | Lua 100 项、SSF 237 项、panel-bench 11 项、host-regression 通过 |

### 已知问题

- **Geek Uninstaller 搜索栏看不到候选窗**：该宿主不提供 `TfContextView`，
  位置永远无效。按键与上屏正常，仅候选窗不显示
## 0.1.5 — 2026-10-27

**PATCH**：新增错音纠正与候选增强，修复 Shift+Enter 与宿主兼容问题。

### 新增

- **错音纠正（模糊音）**：启用 8 条 `speller/algebra` 规则，覆盖两类最常见错音
  - 平翘舌：`zongguo` → 中国、`senme` → 什么、`sijian` → 时间
  - 前后鼻音：`jintain` → 今天、`penyou` → 朋友、`yinyu` → 英语
  - 变体本身是合法音节，**不污染分词**（`kaol` / `kaolv` 照常）
- **大小写双份候选**：纯字母的英文候选后紧跟全小写版本
  （`github` → `GitHub | github`、`vscode` → `VSCode | vscode`），
  由 `lua/lowercase_candidate_filter.lua` 实现
- **英文白名单 80 → 83**：`Sunshine`、`Moonlight`、`ffmpeg`
- **单字母补全抑制**：`lua/short_prefix_filter.lua` 丢弃单字母音节接出的英文候选

### 修复

- **`Shift+Enter` 与 `Enter` 一致**：此前没有绑定，落到默认路径会把自动插入的
  音节分隔符一起上屏（`nihaowoshiyanghanlin` → `ni'hao'wo'shi'yanghanlin`）。
  现在走 `commit_raw_input`，上屏 `nihaowoshiyanghanlin`
- **误触单字母触发英文补全**：`u` 是 `ubuntu` 的合法首音节，误触后整句被接成
  「Ubuntu去哪里」。现在元音开头的英文词不参与造句，`uqnali` 不再出英文
- **宿主兼容（候选窗定位）**：CUAS 宿主拿不到组合矩形时改用前台光标兜底；
  `_ShowUI` 从「无条件隐藏」改为「组合活跃且非抑制期才显示」；
  `CCandidateList::Show` 增加开关式诊断日志（`WEASEL_SHOW_LOG=1`）

### 变更

- **元音开头的英文词不再参与造句**（Ubuntu / Intel / VSCode / Vim / OpenAI 等 18 个）：
  这是消除「误触 u 毁整句」的代价。**精确码与前缀补全不受影响**（`ubuntu`、`ubun` 照常）
- **不再做「声母韵母颠倒」纠正**：曾用 `derive` 给 74 种组合派生颠倒写法，
  实测污染分词器（`kaol` → `ka'ol` 蹦出「卡咯」），已全部撤掉
- **分支模型**：`snapshot` 为工作分支，`master` 只接受 `--ff-only` 合并

### 升级影响

- **需要重新部署**；安装包内含最新 `rime-config/`
- 已安装用户：覆盖配置文件后「重新部署」即可，不必重装
- 全新安装：装完仍需重启一次（TSF 注册）

### 验证

| 检查 | 结果 |
|---|---|
| `zongguo` / `senme` / `sijian` | 中国 / 什么 / 时间 |
| `jintain` / `penyou` / `yinyu` | 今天 / 朋友 / 英语 |
| `kaol` / `kaolv` | 考虑 / 考虑（分词未被破坏） |
| `github` | GitHub \| github |
| `vscode` | VSCode \| vscode |
| `uqnali` | 无候选（不再出 Ubuntu去哪里） |
| `nihaowoshiyanghanlin` + Shift+Enter | `nihaowoshiyanghanlin`（无分隔符） |
| 自动化 | Lua 100 项、SSF 237 项、panel-bench 11 项、host-regression 通过 |
| 白名单 | 83 条，`docs/CUSTOM-WORDS.md` 与 `custom_phrase.txt` 一致 |

### 已知问题

- **Geek Uninstaller 搜索栏仍看不到候选窗**：该宿主不提供 `TfContextView`，
  位置永远无效（诊断日志确认 `posValid=0`）。按键与上屏正常，仅候选窗不显示
## 0.1.4 — 2026-10-23

**PATCH**：词条扩充 + 修 bug（计算器）+ 文档重构，使用方式不变。

### 新增

- **英文白名单 77 → 80**：Bug、Codex、WorkSpace（编码 ug / codex / workspace）
- **计算器小节**：README 补上 cC 计算器的完整用法与示例

### 修复

- **cC 计算器完全不可用**：运算符不在 speller/alphabet 里、又被 keypad_input.lua
  当作字面量拦进虚拟尾巴，主键盘数字则用于选词 —— 三重拦截叠加，任何带运算符的表达式都算不出来
  - 现在只认小键盘：KP_0–KP_9 与 KP_Add/Subtract/Multiply/Divide/Decimal
  - 计算器模式下这些键并入真实输入串，交由 calc_translator 求值
  - **主键盘数字仍是选词键**，主键盘符号仍走字面量逻辑；尾巴非空时不接管，避免吞字符
  - cC2+2 这个上游就存在的老问题一并解决

### 变更

- **README 重构**：按「使用 → 开发」重排章节，新增按意图索引、按键总表、计算器小节；
  已知限制表更新为实际行为

### 升级影响

- **需要重新部署**（配置与 Lua 有改动）；安装包内含最新 
ime-config/
- 已安装用户：覆盖配置文件后重新部署即可，无需重装
- 全新安装：仍需装完重启一次（TSF 注册）

### 验证

| 检查 | 结果 |
|---|---|
| cC + KP 2 + 2 | 4 |
| cC + KP 6 * 7 | 42 |
| cC + KP 1.5 * 4 | 6.0 |
| cC + KP 12 * 3 + 4 | 40 |
| cC 下主键盘 1 / 2 | 仍能选词上屏 |
| 正常模式回归 | 
ihao、
i1、woshi+KP4、-/_ 造句、ESP32 造句 全部不变 |
| 自动化 | Lua 100 项、SSF 237 项、panel-bench 11 项、host-regression 通过 |
| 功能矩阵 | 97 项查询，0 空候选、0 重复候选、80 个英文码全部首位命中 |
| 白名单 | 80 条，docs/CUSTOM-WORDS.md 与 custom_phrase.txt 一致 |
## 0.1.3 — 2026-10-21

**PATCH**：修 bug + 局部小功能（词条、去重、TSF 焦点行为），使用方式不变。

### 新增

- **英文白名单 72 → 77**：`prompt`、`README`、`English`、`Chinese`、`Markdown`
  （`Rust` 原本已在白名单，未重复添加）
- **候选去重**（`lua/dedupe_filter.lua`）：白名单词同时存在于 `custom_phrase`（精确命中/补全）
  与 `mixed_tokens`（造句），会各出一条候选。新过滤器只在**文本与注释都相同**时合并，
  同形异释（如「和 hé / 和 hè」）不受影响
- **免重启部署工具**：`src/deploy-tsf.ps1` / `deploy-tsf.cmd`（提权 + 先改名再复制，
  替换正在被加载的 `weasel.dll`），`src/rollback-tsf.ps1`（回滚）

### 修复

- **候选框幽灵复现**（TSF 层，四条约束合并生效）
  - 切走输入框后组合终止，`Destroy()` 清空残留 `ctx/status`，旧画面不再被重新绘制
  - `_ShowUI()` 在焦点回来时一律隐藏，显示只由 `UpdateUI` 驱动
  - `UpdateUI` 丢弃「服务端仍 composing 但 TSF 组合已终止」的陈旧响应
  - 上下文变化（`OnPushContext` / `OnPopContext` / 按键入口）立即终止组合
  - 新增抑制期 `_uiSuppressed`：终止后的异步窗口内不绘制、不跟随光标，消除「闪一下」
- **`gen-mixed-tokens.ps1` 覆盖内部词条**：重跑会抹掉 `DASH→vvv`、`USCORE→vvu`、`示例词条`，
  导致 `-`/`_` 造句失效（`vvv` 被拆成 `v+v+v`，显示 Vim×3）。改为内置「额外词条」表保留

### 变更

- `docs/CUSTOM-WORDS.md` 重新生成：白名单 77 条，新词归入 AI/模型、语言/格式、工具/其他

### 升级影响

- **需要重新部署**；安装包内含新的 TSF DLL（`weaselx64.dll` / `weasel.dll`）
- 安装器会写入 `System32` / `SysWOW64`，**装完需要重启一次**
- 已在使用的用户：重启输入法客户端应用即可加载新 DLL，无需重装

### 验证

| 检查 | 结果 |
|---|---|
| `markdown` / `arduino` / `prompt` | 各只剩 1 条候选（去重生效） |
| `he` / `shi` / `yi` | 多候选保留（同形异释未被误删） |
| `nihao-woshiyanghanlin` | 你好-我是示例词条 |
| `nihao_woshi...` | 你好_我是 |
| `markdownqishiyejiunayang` | Markdown其实也就那样 |
| `ni1`–`ni5` / `ni6`–`ni9`、`ni0` | 选词 / 无动作 |
| 自动化 | Lua 100 项、SSF 237 项、host-regression、panel-bench 通过 |
| DLL 部署 | System32 `BD1160596EEC9CA3`、SysWOW64 `3E0502E3A65FC14F` |
## 0.1.2 — 2026-10-20

**PATCH**：一次「小功能 + bug 修复」的组合，未改变整体使用方式。
（新增的是单点按键行为，不属于成体系的新能力，故不升 `MINOR`。）

### 新增

- **候选框内 `-` 作为字面量**：停在第 1 页时输入 `-` 并参与造句；
  已翻页（第 2 页及以后）时仍作为「上一页」使用
- **候选框内 `Shift+-` 输入 `_`**：作为字面量参与造句
  - 采用占位词条 `DASH → vvv`、`USCORE → vvu`，配合 `dash_filter.lua` 显示替换
    与 `translator/preedit_format` 的 `xform/vvv/-/`、`xform/vvu/_/`
  - 原因：Rime 词条文件是 YAML，以 `-` 开头的编码无法登记
- **词条 `示例词条 → yanghanlin`**（权重 100000）：单独输入与造句时均为首位

### 修复

- **数字选词只认当前页可见编号**：每页 5 个时，`6`–`9`、`0` 不再跳到下一页，
  改为无动作；页大小改为 9 时 `1`–`9` 自动恢复可用
- **`Shift+-` 在候选框内误输出 `——`**：键名判断覆盖四种形态
  （`underscore` / `Shift+minus` / `Shift+underscore` / `_`）
- **回滚对 `punctuator` 的全局覆盖**：恢复「未组合时 `Shift+-` 输出 `——`」，
  使 `-` / `_` 的例外只存在于候选框内

### 变更

- 词表生成器排除内部占位符 `vvv` / `vvu`，`docs/CUSTOM-WORDS.md` 不出现 `DASH` / `USCORE`
- Lua 测试增至 **100 项**：新增「页大小边界」与「多种键名形态」断言

### 升级影响

- **需要重新部署**；不需要重启系统
- 若装好后 `Shift+-` 行为异常，重启一次 `WeaselServer` 即可（Lua 处理器常驻服务进程）
- 词条与配置均有变更，建议装完直接重新部署一次

### 验证

| 检查 | 结果 |
|---|---|
| `nihao-woshiyanghanlin` | 你好-我是示例词条 |
| `nihao_woshiyanghanlin` | 你好_我是示例词条 |
| 未组合 `Shift+-` | 输出 `——`（中文标点） |
| `ni1`–`ni5` | 你 / 尼 / 泥 / 逆 / 拟 |
| `ni6`–`ni9`、`ni0` | 无动作，输入不变 |
| `ni` `=` `6` | 无动作（不跨页） |
| `woshi` + KP4 / `chatgpt` / `ts` | 我是4 / ChatGPT / 提升 |
| 自动化 | Lua 100 项、SSF 237 项通过 |

## 0.1.1 — 2026-10-19

**PATCH**：本次只涉及文档与发布流程，输入功能与 `0.1.0` 完全相同。

### 新增

- **维护 GitHub 的 skill**（`github-release-discipline`）：把「不自动提交 / 推送 / 升版本」、
  发布八步、回滚九步、核验七项固化为可复用流程，随仓库提供于 `.dsh/skills/`
- **待发布改动账本** `PENDING-CHANGES.md`：每次改动追加一条
  （类型 / 内容 / 文件 / 验证 / 影响），发版时完整读取汇总，
  避免改动散落在多轮对话里被漏记

### 变更

- **README 重构**：790 行 → 492 行，重排为 13 章
  （定制范围 / 功能 / 实现要点 / 安装 / 使用 / 配置与词条 / 项目结构 /
  构建 / 测试 / 扩展 / 版本与发布 / 已知限制 / 致谢与许可）
  - 删除独立的「关于 Shift 切换中英文」章节，仅在按键表与限制表各保留一行
  - 合并重复叙述、去除口语化表述、补回目录与卸载说明
- **版本纪律**：版本号只在维护者明确指令后更新；日常改动只改本地并部署验证，
  不提交、不推送、不升版本
- **回滚记录**：此前未经指令发布的 0.1.1 已撤回、内容并入 0.1.0；
  本次重新发布是明确指令的结果

### 修复

- 无（本次不涉及输入行为）

### 升级影响

- 输入功能与 `0.1.0` 完全相同，**可选升级**
- 安装包版本资源更新为 `0.1.1.0`，包内输入法、配置与词库与 0.1.0 一致
- 无需重新部署；已使用 0.1.0 的用户可不升级

### 验证

| 检查 | 结果 |
|---|---|
| README 章节与锚点 | 13 章，13 个目录链接 0 失配 |
| 关键事实留存 | 0.1.0 / 0.17.4 / 72 词 / 41448 / 探针 / 账本 均存在 |
| 版本号两处 | `MyAppVersion` 与 `$PackageVersion` 均为 0.1.1 |
| 安装包版本资源 | `0.1.1.0` / `0.1.1` |
| 资产哈希 | 下载后与 `SHA256SUMS.txt` 一致 |
| 标签 | `0.1.1` 指向发布提交，历史标签各自指向真实提交 |

## 0.1.0 — 2026-10-19

**MINOR**：从 `0.0.6` 起新增了可感知的输入能力，故升 MINOR 而非 PATCH。

### 新增

- **拼音 + 数字 + 型号混合造句**：`esp32bistm32haoyong` → 「ESP32比STM32好用」
  - `speller/alphabet` 纳入 `0-9`
  - `numeric.dict.yaml`：`0`–`99999` 共 100,000 条数字词条
  - `mixed_tokens.dict.yaml`：白名单词 + ESP32 / STM32 参与造句
  - 数字归属按按键来源区分：小键盘输入、主键盘选词
- **英文白名单 72 词**，`custom_phrase` 精确命中 + 分层前缀补全
- **大字表 41448**（46,019 条），龘/靐/麤/鱻/猋 可直接打出
- **退格三档语义**：删拼音 / 删字面尾巴 / 清空候选框
- **关闭时间戳触发码**（`ts` 不再抢占候选位）
- **自定义字词总表** `docs/CUSTOM-WORDS.md`，由脚本生成

### 变更

- 英文词条显示文本**不含空格**：`Visual Studio` → `VisualStudio`
  （`PlatformIO` 本身无空格，仅复核确认）

### 修复

- 翻页（`-` / `=`）后用主键盘数字选词，总是选到第一页

### 文档

- README 新增「版本与发布」「扩展指南」
- 词表与生成脚本入库

## 0.0.6 — 2026-10-16

**PATCH**：移除全部键鼠钩子，输入法回到纯净状态；仓库补齐 `weasel.props` 与缺失头文件，
`git clone` 后可直接编译。

## 0.0.2 – 0.0.5 — 2026-10-09 至 2026-10-13

**PATCH**：连续修订（按键规则、标点、候选窗稳定性、部署脚本鲁棒性等），
不新增使用方式。原「修订 2–5」的称法已废弃。

## 0.0.1 — 2026-10-08

**初版**：Color-P 皮肤 + SSF 兼容层 + 小键盘原义输入 + rime-ice 配置。

---

> 版本号与上游小狼毫版本**解耦**：安装目录仍是 `weasel-0.17.4`，
> 但 `0.1.0` 指的是 Color-P 自己的发布版本。
