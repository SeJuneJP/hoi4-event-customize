# 钢铁雄心 IV · 事件控制台

![Windows 10/11](https://img.shields.io/badge/Windows-10%20%2F%2011-315879)
![好友无需 DLL](https://img.shields.io/badge/好友-纯%20Mod-26866e)
![MIT](https://img.shields.io/badge/License-MIT-e5a93c)

在好友局里给接下来三个事件排一份新剧本。原事件可以只改几个字，也可以换掉标题、正文和按钮；或者直接空投国家事件和世界新闻。手机连上同一局域网后就能控制，不必切出游戏。请在大家都同意的私人房间使用。

![事件控制台桌面版，显示三个槽位和内置剧本](docs/controller-desktop.png)

[查看 390 像素宽的手机界面](docs/controller-mobile.png)

```text
房主电脑（Windows）                 HOI4 房间
┌─────────────────────┐             ┌───────────────────────┐
│ 桌面控制台 ⇄ 本机桥接 │ ──游戏同步──▶ │ 房主 + 好友的纯 Mod    │
└──────────▲──────────┘             └───────────────────────┘
           │ 同一局域网 + PIN
          手机
```

## 好友上手 · 10 秒

订阅房主提供的同一创意工坊条目，在 Paradox Launcher 的播放集中启用，然后加入同一版本的游戏。**好友不需要运行 EXE，也不要安装 `version.dll`。**

## 房主上手 · 30 秒

1. 打开本仓库的 **GitHub Releases**，选相应版本，下载 `HOI4-Event-Prank-v1.0.0-win64.zip`。请完整解压，保留其中的目录结构。
2. 退出游戏，运行 `HOI4EventPrank.exe`。打开「一键部署」，选择「安装房主桥接」和「部署创意工坊 Mod」。路径没识别时，指定包含 `hoi4.exe` 的目录。
3. 在启动器里启用 Mod，并确保联机时大家只启用同一 Mod 的一个副本。进入游戏后查看连接和 Mod Token 状态。
4. 在「整蛊剧本包」套用剧本，或编辑自己的槽位；点击「一键全部同步」。想立即弹窗就选中槽位，点击「立刻空投弹窗」。

详细步骤见[玩家手册](docs/USER_GUIDE.md)，包含 Workshop 上传、手机二维码、文字微调和完整卸载。

## 从源码构建

需要 Windows x64、CMake 3.21+、Ninja、MinGW-w64 UCRT x64（工具目录需在 `PATH` 上）及 Node.js。控制台与游戏桥接可以独立构建，浏览器资产在构建时嵌入 EXE。

```powershell
node scripts/embed_webui.mjs
cmake -S controller -B build-controller -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-controller
ctest --test-dir build-controller --output-on-failure
.\build-controller\HOI4EventPrank.exe --headless
```

默认打开 `http://127.0.0.1:27405`；端口被占用时检查终端公布的新端口。完整发行包需要仓库中的 `bridge/` 和 `mod/`：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File scripts/package_release.ps1
```

产物在 `dist/`。仓库代码采用 [MIT](LICENSE)；第三方依赖保留各自的声明。本项目与 Paradox Interactive 及 Valve 无隶属关系。
