<div align="center">

<img src="docs/icon.png" width="112" height="112" alt="声音锁 / Sound Lock 图标" />

# 声音锁 / Sound Lock

**简体中文** | [English](README_EN.md)

**轻量化 Windows 实时音频输出声压上限限制工具（基于 Sound Lock 优化升级版）**

有效抑制 FPS 游戏枪声 / 爆炸声及突发爆音，拉高细节听脚步声的同时保护听力；支持「全局启用」与「前台程序动态启用」双模式，日常看视频、听音乐零打扰。

![Version](https://img.shields.io/badge/Version-v1.6.0-007AFF?style=flat-square)
![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011-0078D6?style=flat-square)
![Language](https://img.shields.io/badge/Language-C%2B%2B17%20%2F%20Win32%20%2F%20WASAPI-00599C?style=flat-square)
![Dependency](https://img.shields.io/badge/Dependencies-Zero%20(Single%20EXE)-34C759?style=flat-square)

</div>

> **项目说明**：本项目是基于 **Sound Lock** 进行重构与优化升级的版本，修复了原版与 FxSound 等虚拟声卡及多声道设备的限幅冲突问题，并新增「前台程序动态启停」与「全系统进程选择器」等功能。
>
> **与原版完全隔离共存**：采用独立注册表（`HKCU\Software\SoundLockEnhanced`）、独立自启项（`Run\SoundLockEnhanced`）与独立进程（任务管理器显示为 **`声音锁 (Sound Lock)`**，文件名为 `Sound Lock.exe`），已装原版也不冲突（注意勿同时开启两者限幅即可）。

---

## ✨ 核心功能

- **实时声压上限限幅（WASAPI）**
  - 10ms 周期实时监测音频峰值，自动压制超过红线阈值的瞬时爆音，并配备实时 L/R 声压表直观显示当前音量与阈值。
  - 支持 **分声道限幅（双声道 / 最高 14 声道独立勾选）** 与 **主音量限幅（单通道）** 双模式。
- **多设备指定与虚拟声卡兼容**
  - 支持跟随系统「默认设备」或手动指定任意音频输出设备（耳机、音响、USB DAC、虚拟声卡）。
  - 针对 **FxSound** 等调音/虚拟声卡优化防回声机制，避免冲突导致限幅自动关闭；手动调系统音量时自动暂停 3 秒，不抢音量。
- **全局启用 & 前台动态启用**
  - **全局启用**：全系统持续按设定上限限幅。
  - **动态启用（前台检测）**：仅当关联程序处于前台运行时自动开启限幅（兼容 UWP 与反作弊/管理员权限游戏），切出到桌面/浏览器或关闭程序后自动停用并恢复系统原音量。
- **全系统进程关联**
  - 支持「`+ 从运行程序中选择`」（列出系统所有运行中进程，支持刷新、单击保存或双击直接保存）或「`+ 浏览 .exe`」，最多关联 12 个程序。
- **便捷操作与系统集成**
  - 主面板支持滚轮（±2%）、方向键（±1%）、PageUp/PageDown（±5%）微调上限及空格快捷开关，支持「始终显示主窗口」置顶观察。
  - 支持开机静默自启（移动程序后在新目录运行一次即可自动修正自启路径）与一键彻底卸载。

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

单文件绿色免安装，静态链接运行库，无需安装 .NET / VC++ 环境：

1. 前往 **[Releases](https://github.com/Nsyt1/SoundLock/releases)** 页面下载 `Sound Lock.exe`。
2. 放到固定文件夹双击运行（默认最小化至右下角系统托盘）。

> [!CAUTION]
> $\color{#D93025}{\textbf{注：}}$ $\color{#D93025}{\text{放到固定文件夹后再开启开机自启；}}$ $\color{#D93025}{\text{如移动位置，开机自启会失效，}}$ $\color{#D93025}{\text{在新目录重新运行一次软件即可恢复开机自启动。}}$
>
> $\color{#D93025}{\textbf{注：}}$ $\color{#D93025}{\text{如果已经开启开机自启后再去重命名 .exe，}}$ $\color{#D93025}{\text{和移动文件夹一样开机自启动会失效，}}$ $\color{#D93025}{\text{重新运行一次重命名后的 .exe，软件即可自动恢复开机自启动。}}$

3. **FPS 游戏推荐用法（兼顾日常看剧听歌）**：
   - 日常系统音量保持习惯数值（如 `50%`），在主面板将声压上限滑块调至游戏阈值（如 `30%`）；
   - 点击齿轮进入设置 → 通过 **`+ 从运行程序中选择`** 或 **`+ 浏览 .exe`** 添加游戏主程序（如 `TslGame.exe`、`cs2.exe`）→ 开启 **`动态启用（前台检测）`**；
   - 进游戏自动压制爆音、听清脚步声，切出看视频/听音乐或退出游戏立即自动恢复 `50%` 原音量。

---

### 方式二：自行从源码编译

#### 1. 环境要求
- **系统**：Windows 10 / Windows 11（64 位）
- **编译器**：**MinGW-w64 GCC**（支持 **C++17**，含 `g++.exe` 和 `windres.exe`，实测 GCC 13–15 通过）
  - 推荐使用 [WinLibs](https://winlibs.com/) 解压至 `C:\mingw64`，或使用 [MSYS2](https://www.msys2.org/) / `winget` / `scoop` 安装。
- **依赖**：仅使用 Windows 系统内置库，**无任何第三方依赖**。

#### 2. 编译命令
1. 确认 `C:\mingw64\bin` 存在 `g++.exe` 与 `windres.exe`（路径不同可修改 [build.bat](build.bat) 中的 `set MINGW=...`）。
2. 在项目根目录执行：
   ```cmd
   build.bat
   ```
3. 根目录生成独立 `Sound Lock.exe`（0 警告 0 错误）。

---

## 📁 项目结构

```text
SoundLock/
├── src/
│   ├── main.cpp            # Win32 / GDI+ 界面、托盘交互、动态前台检测与主循环
│   ├── AudioEngine.h/.cpp  # WASAPI 音频设备管理、峰值采集与实时限幅引擎
│   ├── Settings.h/.cpp     # 注册表持久化、开机自启与一键卸载清理
│   ├── resource.h          # 资源 ID 定义
│   ├── SoundLock.rc        # 图标、字符串表与版本信息资源
│   └── SoundLock.manifest  # Common Controls v6 与清单配置
├── res/                    # 多分辨率应用图标与托盘双态图标 (.ico)
├── docs/                   # README 图标与界面截图
├── build.bat               # MinGW-w64 一键编译脚本
├── .gitignore
├── README.md               # 中文说明文档（默认）
└── README_EN.md            # English Documentation
```

---

## ❓ 常见问题

**Q：已安装原版 Sound Lock，再运行这版会冲突吗？**  
A：配置、自启项、互斥锁、进程名与卸载均已隔离，不会互相覆盖；注意不要同时打开两个软件的限幅开关即可。

**Q：设置 30% 后，平时看视频声音也变小了怎么办？**  
A：切换到 **「动态启用（前台检测）」** 并关联游戏 `.exe`，即可做到仅游戏在前台时限幅，切出或关闭自动恢复系统原音量。

**Q：支持和 FxSound 等调音软件一起使用吗？**  
A：支持。输出设备保持「默认设备」或直接指定 FxSound 音频设备即可。

**Q：如何彻底卸载？**  
A：在设置页左下角点击 **「卸载软件」**，确认后会自动恢复系统原音量、清空 `HKCU\Software\SoundLockEnhanced` 注册表与自启项并删除当前程序本体。
