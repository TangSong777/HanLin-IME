# 自定义字词总表

> 本文件由 `src/build-support/gen-word-table.ps1` 从实际词条文件生成，**请勿手工编辑**。
>
> 生成时间：2026-11-06 15:23

## 概览

| 类别 | 数量 | 输入方式 | 参与造句 |
|---|---:|---|---|
| 英文白名单 | 90 | 全小写编码 | ✅（同时也是词典词条） |
| 中文短码 | 22 | 单/双字母 | — |
| 数字词条 | 100000（0–99999） | **小键盘**数字 | ✅ |
| **合计自维护词条** | 112 | — | — |

> 数字词条由脚本批量生成，不逐条列出；范围可改（见文末）。

## 英文白名单（90 条）

按分类排列。编码一律小写；**输入时必须小写**（大写走方案的「大写字母造词」通道）。

| # | 词条 | 编码 | 分类 | 参与造句 |
|---:|---|---|---|:---:|
| 1 | Bug | `bug` | 其他 | ✅ |
| 2 | Anthropic | `anthropic` | AI/模型 | — |
| 3 | ChatGPT | `chatgpt` | AI/模型 | ✅ |
| 4 | Claude | `claude` | AI/模型 | ✅ |
| 5 | Codex | `codex` | AI/模型 | ✅ |
| 6 | Copilot | `copilot` | AI/模型 | ✅ |
| 7 | DeepSeek | `deepseek` | AI/模型 | ✅ |
| 8 | Gemini | `gemini` | AI/模型 | ✅ |
| 9 | Grok | `grok` | AI/模型 | ✅ |
| 10 | Kimi | `kimi` | AI/模型 | ✅ |
| 11 | OpenAI | `openai` | AI/模型 | — |
| 12 | OpenCode | `opencode` | AI/模型 | — |
| 13 | prompt | `prompt` | AI/模型 | ✅ |
| 14 | Qwen | `qwen` | AI/模型 | ✅ |
| 15 | AMD | `amd` | 厂商/平台 | — |
| 16 | Cloudflare | `cloudflare` | 厂商/平台 | ✅ |
| 17 | Debian | `debian` | 厂商/平台 | ✅ |
| 18 | Docker | `docker` | 厂商/平台 | ✅ |
| 19 | GitHub | `github` | 厂商/平台 | ✅ |
| 20 | GitLab | `gitlab` | 厂商/平台 | ✅ |
| 21 | Google | `google` | 厂商/平台 | ✅ |
| 22 | Intel | `intel` | 厂商/平台 | — |
| 23 | Linux | `linux` | 厂商/平台 | ✅ |
| 24 | MicroSoft | `microsoft` | 厂商/平台 | ✅ |
| 25 | NVIDIA | `nvidia` | 厂商/平台 | ✅ |
| 26 | PowerShell | `powershell` | 厂商/平台 | ✅ |
| 27 | Ubuntu | `ubuntu` | 厂商/平台 | — |
| 28 | Vim | `vim` | 厂商/平台 | — |
| 29 | VMware | `vmware` | 厂商/平台 | — |
| 30 | VPN | `vpn` | 厂商/平台 | — |
| 31 | VSCode | `vscode` | 厂商/平台 | — |
| 32 | Windows | `windows` | 厂商/平台 | ✅ |
| 33 | WinScp | `winscp` | 厂商/平台 | ✅ |
| 34 | Chinese | `chinese` | 语言/格式 | ✅ |
| 35 | CPU | `cpu` | 语言/格式 | ✅ |
| 36 | English | `english` | 语言/格式 | — |
| 37 | GPU | `gpu` | 语言/格式 | ✅ |
| 38 | HDMI | `hdmi` | 语言/格式 | ✅ |
| 39 | Java | `java` | 语言/格式 | ✅ |
| 40 | JavaScript | `javascript` | 语言/格式 | ✅ |
| 41 | Markdown | `markdown` | 语言/格式 | ✅ |
| 42 | NVMe | `nvme` | 语言/格式 | ✅ |
| 43 | Python | `python` | 语言/格式 | ✅ |
| 44 | RAM | `ram` | 语言/格式 | ✅ |
| 45 | Rust | `rust` | 语言/格式 | ✅ |
| 46 | SATA | `sata` | 语言/格式 | ✅ |
| 47 | SSD | `ssd` | 语言/格式 | ✅ |
| 48 | Arduino | `arduino` | 软件/游戏 | — |
| 49 | AutoCAD | `autocad` | 软件/游戏 | — |
| 50 | Blender | `blender` | 软件/游戏 | ✅ |
| 51 | CDDA | `cdda` | 软件/游戏 | ✅ |
| 52 | Chrome | `chrome` | 软件/游戏 | ✅ |
| 53 | Clash | `clash` | 软件/游戏 | ✅ |
| 54 | Excel | `excel` | 软件/游戏 | — |
| 55 | Flash | `flash` | 软件/游戏 | ✅ |
| 56 | Geek | `geek` | 软件/游戏 | ✅ |
| 57 | Keil | `keil` | 软件/游戏 | ✅ |
| 58 | MATLAB | `matlab` | 软件/游戏 | ✅ |
| 59 | Minecraft | `minecraft` | 软件/游戏 | ✅ |
| 60 | Multisim | `multisim` | 软件/游戏 | ✅ |
| 61 | Notion | `notion` | 软件/游戏 | ✅ |
| 62 | OBS | `obs` | 软件/游戏 | — |
| 63 | Obsidian | `obsidian` | 软件/游戏 | — |
| 64 | PlatformIO | `platformio` | 软件/游戏 | ✅ |
| 65 | PowerPoint | `powerpoint` | 软件/游戏 | ✅ |
| 66 | PyCharm | `pycharm` | 软件/游戏 | ✅ |
| 67 | SolidWorks | `solidworks` | 软件/游戏 | ✅ |
| 68 | Steam | `steam` | 软件/游戏 | ✅ |
| 69 | STM32CubeIDE | `stmcubeide` | 软件/游戏 | ✅ |
| 70 | STM32CubeMX | `stmcubemx` | 软件/游戏 | ✅ |
| 71 | Undertale | `undertale` | 软件/游戏 | — |
| 72 | VisualStudio | `visualstudio` | 软件/游戏 | — |
| 73 | Word | `word` | 软件/游戏 | ✅ |
| 74 | XMind | `xmind` | 软件/游戏 | ✅ |
| 75 | blogs | `blogs` | 工具/其他 | ✅ |
| 76 | Desktop | `desktop` | 工具/其他 | ✅ |
| 77 | ffmpeg | `ffmpeg` | 工具/其他 | ✅ |
| 78 | Listary | `listary` | 工具/其他 | ✅ |
| 79 | manager | `manager` | 工具/其他 | ✅ |
| 80 | Moonlight | `moonlight` | 工具/其他 | ✅ |
| 81 | Patina | `patina` | 工具/其他 | ✅ |
| 82 | PixPin | `pixpin` | 工具/其他 | ✅ |
| 83 | README | `readme` | 工具/其他 | ✅ |
| 84 | server | `server` | 工具/其他 | ✅ |
| 85 | session | `session` | 工具/其他 | ✅ |
| 86 | stream | `stream` | 工具/其他 | ✅ |
| 87 | Sunshine | `sunshine` | 工具/其他 | ✅ |
| 88 | Wallpaper | `wallpaper` | 工具/其他 | ✅ |
| 89 | WorkSpace | `workspace` | 工具/其他 | ✅ |
| 90 | ZeroTier | `zerotier` | 工具/其他 | ✅ |

## 其它参与造句的词条（3 条）

数字需用**小键盘**输入；它们同样参与造句。

| # | 词条 | 编码 | 权重 |
|---:|---|---|---:|
| 1 | ESP32 | `esp32` | 100000 |
| 2 | STM32 | `stm32` | 100000 |
| 3 | 示例词条 | `yanghanlin` | 100000 |

## 中文短码（22 条 / 16 个编码）

同一编码下按候选顺序排列（第一条优先级最高）。

| # | 编码 | 词条（按候选顺序） | 说明 |
|---:|---|---|---|
| 1 | `hm` | 「噷」 | 语气词 |
| 2 | `m` | 「呣」 「呒」 | 语气词 |
| 3 | `u` | 「有」 「又」 「由」 | 高频单字，u+数字 可调序 |
| 4 | `i` | 「一」 「以」 「已」 「亦」 | 高频单字，i+数字 可调序 |
| 5 | `ig` | 「一个」 | 常用简拼 |
| 6 | `ug` | 「有个」 | 常用简拼 |
| 7 | `sig` | 「是一个」 | 常用简拼 |
| 8 | `uig` | 「有一个」 | 常用简拼 |
| 9 | `uyig` | 「有一个」 | 常用简拼 |
| 10 | `uyige` | 「有一个」 | 常用简拼 |
| 11 | `umu` | 「有没有」 | 常用简拼 |
| 12 | `umeiu` | 「有没有」 | 常用简拼 |
| 13 | `uu` | 「又有」 | 常用简拼 |
| 14 | `uuu` | 「又又又」 | 常用简拼 |
| 15 | `uuuu` | 「又双叒叕」 | 网络梗「又双叒叕」 |
| 16 | `yanghanlin` | 「示例词条」 | 常用简拼 |

## 数字词条

由 `numeric.dict.yaml` 覆盖 **0–99999**，共 100000 条，权重统一 1000。

它们的作用是让数字能像音节一样参与造句：

```
youyijianshiqingshishuo32meiyou26da  →  有一件事情是说32没有26大
```

需要更大范围时重新生成（会增大词库和部署时间）：

```powershell
pwsh -File .\src\build-support\gen-numeric-dict.ps1 -Max 999999
```

## 使用规则

| 规则 | 说明 |
|---|---|
| 编码一律小写 | 打 `CPU` 得到的是大写字母造词，不是词条 |
| 编码与词条都不含空格 | `visualstudio`、`platformio` |
| 含数字的词编码去数字 | `STM32CubeMX` → `stmcubemx`；数字编码本身要用小键盘 |
| 主键盘数字只选词 | 1–9（0 = 第 10 个）永远是选词，不会进入编码 |
| 小键盘数字才输入数字 | `KP_0`–`KP_9` 参与拼写与造句 |
| 英文词条可参与造句 | 如 `arduinoqishiyejiunayang` → 「Arduino其实也就那样」 |

## 如何增删词条

| 想改什么 | 改哪里 | 之后做什么 |
|---|---|---|
| 英文词 / 中文短码 | `custom_phrase.txt`（`词条<Tab>编码`） | 重新部署 |
| 让某个英文词参与造句 | `mixed_tokens.dict.yaml` 加一行 | 重新部署 |
| 数字范围 | 重跑 `gen-numeric-dict.ps1` | 重新部署 |
| 本表格 | 重跑 `gen-word-table.ps1` | 提交 |

---

返回 [README](../README.md)
