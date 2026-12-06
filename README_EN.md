<div align="center">

<img src="docs/icon.png" width="112" height="112" alt="Sound Lock Icon" />

# Sound Lock / 声音锁

[简体中文](README.md) | **English**

**A Lightweight Real-Time Windows Audio Output Ceiling Limiter (Enhanced Edition Based on Sound Lock)**

Suppresses sudden gunshots, explosions, and audio spikes in FPS games so you can hear subtle footsteps while protecting your hearing. Supports both **Global Mode** and **Dynamic Foreground App Detection**, keeping everyday videos and music completely untouched.

![Version](https://img.shields.io/badge/Version-v1.6.0-007AFF?style=flat-square)
![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011-0078D6?style=flat-square)
![Language](https://img.shields.io/badge/Language-C%2B%2B17%20%2F%20Win32%20%2F%20WASAPI-00599C?style=flat-square)
![Dependency](https://img.shields.io/badge/Dependencies-Zero%20(Single%20EXE)-34C759?style=flat-square)

</div>

> **About This Project**: An enhanced C++ rewrite and upgrade based on the classic **Sound Lock** utility. Fixes limiter conflicts with virtual audio enhancers (such as **FxSound**) and multi-channel DACs, and adds **Dynamic Foreground App Detection** and a **System Process Picker**.
>
> **Isolated Side-by-Side Coexistence**: Uses a dedicated registry key (`HKCU\Software\SoundLockEnhanced`), startup entry (`Run\SoundLockEnhanced`), and independent process (Task Manager shows **`声音锁 (Sound Lock)`**, executable `Sound Lock.exe`). Safe to install alongside original Sound Lock (just do not enable both limiters simultaneously).

---

## ✨ Key Features

- **Real-Time Audio Ceiling Limiting (WASAPI)**
  - Monitors audio peaks every 10ms to cap sudden loudness spikes above your red threshold, paired with live L/R peak level meters.
  - Supports **Per-Channel Limiting** (stereo & up to 14 selectable channels) and **Master Volume Limiting** (mono/single-channel).
- **Device Selection & Virtual Audio Compatibility**
  - Follow the Windows "Default Device" or target any specific output device (headphones, speakers, USB DAC, virtual audio).
  - Echo/self-trigger protection tailored for **FxSound** and virtual audio endpoints; automatically pauses for 3 seconds when you adjust Windows volume manually.
- **Global Mode & Dynamic Foreground Mode**
  - **Global Mode**: Continuously caps all system audio to your chosen limit.
  - **Dynamic Mode (Foreground Detection)**: Automatically engages limiting only while an associated game/app is in the foreground (supports UWP and elevated/anti-cheat games), and immediately restores full system volume when you Alt+Tab out or exit.
- **System Process Picker**
  - Associate up to 12 programs via **`+ 从运行程序中选择`** (lists all running processes with Refresh, click+Save, or double-click instant save) or **`+ 浏览 .exe`**.
- **Quick Controls & System Integration**
  - Main popup supports mouse wheel (±2%), arrow keys (±1%), PageUp/PageDown (±5%), Spacebar toggle, and "Always show main window" pinning.
  - Supports silent Windows startup (automatically repairs the startup path if launched from a new folder) and one-click clean uninstall.

---

## 🖼️ Screenshots

### Main Control Popup (Global Active / Dynamic Standby)

| Global Mode Active | Dynamic Mode Standby |
| :---: | :---: |
| <img src="docs/main_global.png" alt="Main Popup - Global Active" width="190" /> | <img src="docs/main_dynamic.png" alt="Main Popup - Dynamic Standby" width="190" /> |

### Settings, System Process Picker & About Window

| Settings | System Process Picker | About |
| :---: | :---: | :---: |
| <img src="docs/settings.png" alt="Settings Window" width="320" /> | <img src="docs/process_picker.png" alt="Process Picker Window" width="340" /> | <img src="docs/about.png" alt="About Window" width="280" /> |

---

## 🚀 Getting Started

### Option 1: Download Pre-Built Executable (Recommended)

Portable, single-file `.exe` with statically linked runtime libraries — no .NET or VC++ Redistributable required:

1. Download `Sound Lock.exe` from **[Releases](https://github.com/Nsyt1/SoundLock/releases)**.
2. Place it in a permanent folder and double-click to run (starts quietly in the system tray).

> [!CAUTION]
> $\color{#D93025}{\textbf{Note:}}$ $\color{#D93025}{\text{Place it in a permanent folder before enabling startup;}}$ $\color{#D93025}{\text{if you move its location, startup will stop working—}}$ $\color{#D93025}{\text{simply run the app once in the new folder to restore startup automatically.}}$
>
> $\color{#D93025}{\textbf{Note:}}$ $\color{#D93025}{\text{If you rename the .exe after enabling startup,}}$ $\color{#D93025}{\text{startup will also stop working just like moving the folder—}}$ $\color{#D93025}{\text{simply run the renamed .exe once to restore startup automatically.}}$

3. **Recommended FPS Gaming Setup (Zero Impact on Videos & Music)**:
   - Keep your regular Windows volume where you prefer for media (e.g. `50%`) and set the limiter slider to your gaming ceiling (e.g. `30%`);
   - Open Settings → add your game `.exe` (e.g. `TslGame.exe`, `cs2.exe`) via **`+ 从运行程序中选择`** or **`+ 浏览 .exe`** → turn on **Dynamic Mode (Foreground Detection)**;
   - Loud shots are capped at `30%` while the game is in focus; Alt+Tab to watch videos or exit the game and full `50%` volume is restored immediately.

---

### Option 2: Build from Source

#### 1. Prerequisites
- **OS**: Windows 10 / Windows 11 (64-bit)
- **Toolchain**: **MinGW-w64 GCC** with **C++17** support (`g++.exe` and `windres.exe`; tested on GCC 13–15)
  - Recommended: [WinLibs](https://winlibs.com/) extracted to `C:\mingw64`, or [MSYS2](https://www.msys2.org/) / `winget` / `scoop`.
- **Dependencies**: Standard Windows system libraries only — **zero third-party dependencies**.

#### 2. Build Steps
1. Verify `g++.exe` and `windres.exe` exist in `C:\mingw64\bin` (adjust `set MINGW=...` in [build.bat](build.bat) if installed elsewhere).
2. Run from the repository root:
   ```cmd
   build.bat
   ```
3. Produces a standalone `Sound Lock.exe` in the project root (0 warnings, 0 errors).

---

## 📁 Project Structure

```text
SoundLock/
├── src/
│   ├── main.cpp            # Win32 / GDI+ UI, tray logic, foreground detection & main loop
│   ├── AudioEngine.h/.cpp  # WASAPI device management, peak metering & real-time limiter engine
│   ├── Settings.h/.cpp     # Registry persistence, Windows startup & clean uninstall
│   ├── resource.h          # Resource IDs
│   ├── SoundLock.rc        # Icons, string table & version info
│   └── SoundLock.manifest  # Common Controls v6 & manifest config
├── res/                    # Multi-resolution app icon & two-state tray icons (.ico)
├── docs/                   # README icon & UI screenshots
├── build.bat               # One-click MinGW-w64 build script
├── .gitignore
├── README.md               # Chinese Documentation (Default)
└── README_EN.md            # English Documentation
```

---

## ❓ FAQ

**Q: Will this conflict if I already have the original Sound Lock installed?**  
A: No. Registry keys, startup entries, mutexes, process name, and uninstall are fully isolated. Just avoid enabling both limiters at the same time.

**Q: Videos and music got quieter after setting the limit to 30%. How do I avoid that?**  
A: Switch to **Dynamic Mode (Foreground Detection)** and add your game `.exe` so limiting only activates while the game is in the foreground.

**Q: Does it work with FxSound or other audio enhancers?**  
A: Yes. Leave the output device on "Default Device" or select your FxSound endpoint directly.

**Q: How do I uninstall completely?**  
A: Click **Uninstall (`卸载软件`)** at the bottom-left of Settings and confirm — it restores original system volume, clears `HKCU\Software\SoundLockEnhanced` and the startup entry, and deletes the executable automatically.
