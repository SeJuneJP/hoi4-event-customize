# 钢铁雄心 IV · 事件文本自定义控制台（HOI4 Event Customize）

![Windows 10/11](https://img.shields.io/badge/Windows-10%20%2F%2011-315879)
![好友无需 DLL](https://img.shields.io/badge/好友-纯创意工坊%20Mod（零%20DLL）-26866e)
![License: CC BY-NC-ND 4.0](https://img.shields.io/badge/License-CC%20BY--NC--ND%204.0-e5a93c)

[English](README.md) | **简体中文** | [日本語](README.ja.md)

面向 **《钢铁雄心4》（Hearts of Iron IV，`v1.20.2.1`）** 的外置事件控制台与纯 Steam 创意工坊配套 Mod，让房主在单人局或双方同意的私人联机局中，随时改写或微调**接下来三个弹出的游戏事件**——涵盖**事件标题、事件正文与最多 4 个选项按钮文本**。

- **好友零门槛（无需 DLL）**：好友只需在 Steam 创意工坊订阅纯 Mod，完全不需要运行 EXE 或安装任何 DLL。
- **全改或微调都行**：既可以彻底重写整个事件（标题、正文、按钮 1~4），也可以设置关键词查找替换，把原版事件悄悄改掉几个字。
- **实时捕获与热更新**：事件在游戏里弹出时实时捕获原文，一键载入槽位微调，甚至支持直接热更新当前屏幕上已经打开的事件弹窗。
- **内置事件库搜索**：自动索引《钢铁雄心4》（及可选本地 Mod）中文事件文本，提前搜出历史/国策事件原文改好放进队列。
- **原生事件空投**：随时主动弹出 100% 原生国家事件或世界新闻报纸事件，自定义标题、正文与 1~4 个按钮。
- **手机局域网遥控**：同局域网下手机扫码 + 4 位 PIN 即可偷偷控制接下来三个事件，录视频或联机时无需切出全屏游戏。

![事件控制台桌面版，显示三个槽位和内置剧本](docs/controller-desktop.png)

[查看 390px 手机端遥控界面](docs/controller-mobile.png)

```text
房主电脑（Windows）                   HOI4 联机房间
┌───────────────────────┐             ┌──────────────────────────┐
│ 桌面控制台 ⇄ 本机桥接  │ ──游戏同步──▶ │ 房主 + 好友（纯 Mod）    │
└───────────▲───────────┘             └──────────────────────────┘
            │ 同一局域网 + 4 位 PIN
           手机
```

## 好友上手 · 10 秒

1. 在 Steam 创意工坊订阅房主分享的纯 Mod。
2. 在 Paradox Launcher 播放集中启用该 Mod，确认游戏版本一致后进房。
3. **好友电脑绝不需要运行 `HOI4EventPrank.exe` 或安装 `version.dll`。**

## 房主上手 · 30 秒

1. 前往 [GitHub Releases](https://github.com/SeJuneJP/hoi4-event-customize/releases) 下载 `HOI4-Event-Customize-v1.0.0-win64.zip` 并完整解压（保持目录结构不变）。
2. 完全退出《钢铁雄心4》，双击打开 `HOI4EventPrank.exe`。
3. 打开「一键部署」，分别点击「安装房主桥接」（仅安装到你自己的游戏目录）和「部署创意工坊 Mod」；如未自动识别路径，请手动指定包含 `hoi4.exe` 的目录。
4. 在 Paradox Launcher 中启用该 Mod 并启动游戏，进入对局后确认顶部显示已连接且 `Mod Token` 就绪。
5. 在「接下来 3 个事件」中编辑槽位（或套用内置「整蛊剧本包」），点击「一键全部同步」或「立刻空投弹窗」。

完整图文与操作说明请参阅 [中文玩家手册](docs/USER_GUIDE.zh-CN.md)（包含上传自己的创意工坊条目、手机二维码遥控、文字微调、排错与干净卸载）。

## 从源码构建

依赖环境：Windows x64、CMake 3.21+、Ninja、MinGW-w64 UCRT x64（加入 `PATH`）、Node.js 20+。

```powershell
# 重新生成纯 Mod 与字符集表（可选，仓库中已附带生成结果）
node scripts/generate_charset_mod.mjs
node scripts/verify_mod.mjs

# 一键编译（控制台 EXE、房主桥接 DLL、全部 8 项 CTest）并打包发行包
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/package_release.ps1
```

产物输出在 `dist/`：
- `dist/HOI4-Event-Customize-v1.0.0-win64.zip`：房主完整发布包（零外部运行库依赖）。
- `dist/workshop_mod/hoi4_event_prank/`：纯净脚本 Mod 目录（不含任何 EXE/DLL）。

## 许可协议

本项目采用标准 **`CC BY-NC-ND 4.0`（署名-非商业性使用-禁止演绎 4.0 国际许可协议）**，详见 [LICENSE](LICENSE)：

- **署名（`BY`）**：分享或拍摄视频宣传时请注明原作者并附上本仓库链接。
- **非商业性使用（`NC`）**：严禁任何形式的售卖、付费墙、收费分发或其他商业用途。
- **禁止演绎（`ND`）**：允许个人游玩与私下学习修改，但**未经明确授权，禁止二次分发修改版本，禁止二次整合或打包进任何第三方模组整合包/合集包**。

第三方依赖库（`cpp-httplib`、`nlohmann/json`、`qrcode.js`、`MinHook`）保留各自原有的开源协议。本项目与 Paradox Interactive AB 及 Valve Corporation 无任何隶属关系。
