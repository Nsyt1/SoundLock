<div align="center">

<img src="docs/icon.png" width="112" height="112" alt="声音锁 / Sound Lock 图标" />

# 声音锁 / Sound Lock

**轻量化 Windows 实时音频输出声压上限限制工具（仿 Apple 极简风格 · 增强重构版）**

有效抑制 FPS 游戏枪声 / 爆炸声及突发爆音，拉高细节听脚步声的同时保护听力；支持「全局启用」与「前台程序动态启用」双模式，日常看视频、听音乐零打扰。

![Version](https://img.shields.io/badge/Version-v1.6.0-007AFF?style=flat-square)
![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011-0078D6?style=flat-square)
![Language](https://img.shields.io/badge/Language-C%2B%2B17%20%2F%20Win32%20%2F%20WASAPI-00599C?style=flat-square)
![Dependency](https://img.shields.io/badge/Dependencies-Zero%20(Single%20EXE)-34C759?style=flat-square)

</div>

> **项目说明**：本项目是基于经典音量限幅工具 **Sound Lock** 进行深度重构与功能升级的优化版本。在保留核心 WASAPI 实时声压限幅能力的基础上，全面重写了仿 Apple 风格中文界面，修复了原版与 FxSound 等虚拟声卡/多声道设备冲突导致限幅自动关闭的问题，并新增了「前台程序动态启停」「全系统进程选择器」「三态重启记忆」「设置即时自动保存」及「一键干净卸载」等实用特性。
>
> **与原版完全隔离共存**：本版本使用完全独立的注册表路径（`HKCU\Software\SoundLockEnhanced`）、开机自启项（`Run\SoundLockEnhanced`）、单实例互斥锁、窗口类名及独立进程名（`Sound Lock.exe`，与原版无空格的 `SoundLock.exe` 区分），即使电脑中已安装原版 Sound Lock，配置、启动项与卸载也均互不冲突（仅注意不要同时开启两个软件的限幅开关即可）。

---

## ✨ 核心功能

- **实时声压上限限制（WASAPI）**
  - 毫秒级（10ms 周期）实时监测音频峰值并动态压制超出红线阈值的瞬时音量，防突发爆音、保护听力。
  - 支持 **分声道限幅（双通道 / 最高 14 声道独立控制）** 与 **主音量限幅（单通道 / 虚拟声卡兼容）** 双模式。
- **深度兼容虚拟声卡与音效软件**
  - 针对 **FxSound**、USB 外置 DAC 及多声道音频设备做了回声/自我触发防抖优化，避免与其他音效软件冲突导致限幅意外关闭；手动调节 Windows 系统音量时自动暂停 3 秒，不与用户抢音量。
- **全局启用 & 前台动态启用（互斥双开关 + 三态记忆）**
  - **全局启用**：全系统持续按设定上限限幅。
  - **动态启用（前台检测）**：每 350ms 低开销检测当前前台窗口（兼容 UWP 与反作弊/管理员权限游戏进程）—— 关联游戏/程序位于**前台运行**时自动开启限幅，**切出到桌面/浏览器或退出游戏**后自动关闭并恢复原本的系统音量。
  - **三态重启记忆**：开启「启动时自动开启限幅」后，重启或开机自动原样恢复上次保存的状态（全局 / 动态 / 停用）。
- **全系统进程选择器**
  - 支持「`+ 从运行程序中选择`」（列出当前系统全部进程、带刷新按钮、单击选择+保存、双击直接保存）或「`+ 浏览 .exe`」关联最多 12 个程序；已关联标签仅点击右侧 `×` 才删除，防止误触。
- **仿 Apple 极简界面与细节交互**
  - 主窗口、设置页、下拉菜单、进程选择器、关于弹窗及二次确认弹窗全套统一仿 Apple 圆角卡片风格。
  - 配套 **开启（彩色）/ 关闭（灰化）** 两态系统托盘图标；主窗口支持鼠标拖动并记忆位置，右上角提供 `×` 按钮可一键关闭「始终显示主窗口」并隐藏至托盘。
  - 设置页采用即时生效设计：点击切换任意选项、开关或下拉项后自动保存生效（无需手动点保存）。
  - 内置两步确认 **一键彻底卸载**（恢复原音量、清除本软件独立注册表与自启项、自动清理程序本体，不影响所在目录其他文件及原版 Sound Lock）。

---

## 🖼️ 界面预览

### 主面板（全局模式 / 动态待机）

| 全局启用状态 | 动态启用待机状态 |
| :---: | :---: |
| <img src="docs/main_global.png" alt="主面板-全局已开" width="190" /> | <img src="docs/main_dynamic.png" alt="主面板-动态待机" width="190" /> |

### 设置页面、进程选择与关于窗口

| 设置页面 | 从运行程序中选择 | 关于窗口 |
| :---: | :---: | :---: |
| <img src="docs/settings.png" alt="设置页面" width="320" /> | <img src="docs/process_picker.png" alt="进程选择窗口" width="340" /> | <img src="docs/about.png" alt="关于窗口" width="280" /> |

---

## 🚀 使用方式

### 方式一：直接使用编译好的 `.exe`（推荐）

本项目为**单文件绿色免安装程序**（静态链接运行库，无需安装 .NET / VC++ 运行库）：

1. 前往本仓库的 **[Releases](https://github.com/Nsyt1/SoundLock/releases)** 页面下载编译好的 `Sound Lock.exe`。
2. 放到固定文件夹，双击运行即可（默认最小化至右下角系统托盘）。

> **注**：放到固定文件夹后再开启开机自启；如移动位置，开机自启会失效，在新目录重新运行一次软件即可恢复开机自启动。

3. **FPS 游戏推荐用法（兼顾日常看剧听歌）**：
   - 日常系统音量保持你习惯的数值（例如 `50%`）；
   - 点击托盘图标打开主面板，将声压上限滑块调至适合游戏的阈值（例如 `30%`）；
   - 点击齿轮进入设置 → 在「关联程序」中点击 **`+ 从运行程序中选择`**（或 **`+ 浏览 .exe`**）添加你的游戏主程序（如 `TslGame.exe`、`cs2.exe`）→ 开启 **`动态启用（前台检测）`**（设置会自动保存生效）；
   - 以后进游戏自动压制爆音、听清脚步声，切出看视频/听音乐或退出游戏立即自动恢复 `50%` 满血音量。

---

### 方式二：自行从源码编译

如果你想自行修改源码并编译，请按以下环境要求准备：

#### 1. 系统与编译环境要求
- **操作系统**：Windows 10 / Windows 11（64 位）
- **编译器工具链**：**MinGW-w64 GCC**（需支持 **C++17**，并包含 `g++.exe` 和 `windres.exe`，实测基于 GCC 13–15 通过）
  - 推荐使用 [WinLibs](https://winlibs.com/)（下载 UCRT/MSVCRT Win64 版本解压至 `C:\mingw64`），或通过 [MSYS2](https://www.msys2.org/) / `winget` / `scoop` 安装。
- **系统依赖库**：全部采用 Windows 系统内置 API（`ole32`、`uuid`、`comctl32`、`comdlg32`、`msimg32`、`gdi32`、`gdiplus`、`dwmapi`、`user32`、`advapi32`、`shell32`），**无需任何第三方库**。

#### 2. 一键编译步骤

1. 确认 `C:\mingw64\bin` 下存在 `g++.exe` 与 `windres.exe`（如果你的 MinGW 安装在其他路径，编辑 [build.bat](build.bat) 中的 `set MINGW=...` 即可）。
2. 在项目根目录打开命令行（CMD 或 PowerShell）执行：
   ```cmd
   build.bat
   ```
3. 编译完成后，会在项目根目录生成独立的 `Sound Lock.exe`（0 警告 0 错误，已静态链接 `libgcc` 与 `libstdc++`）。

---

## 📁 项目结构

```text
SoundLock/
├── src/
│   ├── main.cpp            # Win32 / GDI+ 仿 Apple UI、托盘交互、动态前台检测与主循环
│   ├── AudioEngine.h/.cpp  # WASAPI 音频设备管理、峰值采集与实时分声道/主音量限幅引擎
│   ├── Settings.h/.cpp     # 独立注册表配置持久化、开机自启与一键卸载清理
│   ├── resource.h          # 资源 ID 定义
│   ├── SoundLock.rc        # 多分辨率图标、字符串表与版本信息资源
│   └── SoundLock.manifest  # Common Controls v6 与 DPI/权限清单
├── res/
│   ├── ico_app.ico         # 主程序图标（16–256px 标准多分辨率 ICO）
│   ├── ico_locked.ico      # 系统托盘「开启」状态图标（彩色）
│   └── ico_unlocked.ico    # 系统托盘「关闭」状态图标（灰化）
├── docs/                   # README 展示用图标与界面截图
├── build.bat               # MinGW-w64 一键编译脚本
├── .gitignore
└── README.md
```

---

## ❓ 常见问题

**Q：我已经安装了原版 Sound Lock，再运行这版会冲突吗？**  
A：安装、注册表配置、开机自启、单实例互斥、进程名与一键卸载均已完全隔离，不会互相覆盖或误删。只需要注意**不要在同一时间把原版和本版本的限幅开关同时打开**即可。

**Q：为什么我设置 30% 后，平时看视频声音也变小了？**  
A：如果当前处于「全局启用」模式，系统所有声音都会被限制在 30% 上限内。建议切换到 **「动态启用（前台检测）」** 并关联你的游戏 `.exe`，即可做到“仅游戏在前台时限幅，切出或关闭游戏立即恢复系统原音量”。

**Q：软件支持和 FxSound 等调音软件一起使用吗？**  
A：支持。输出设备保持「默认设备」或直接指定 FxSound 音频设备即可，软件已针对单声道虚拟输出设备做过回声防抖适配。

**Q：配置保存在哪里？如何彻底卸载？**  
A：配置保存在当前用户独立注册表项 `HKCU\Software\SoundLockEnhanced`（自启项位于 `HKCU\Software\Microsoft\Windows\CurrentVersion\Run\SoundLockEnhanced`）。如需卸载，直接在设置页左下角点击 **「卸载软件」**，按两次确认即可自动恢复系统音量、清空本软件全部注册表项并删除程序本体。
