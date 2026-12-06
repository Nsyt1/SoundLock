#pragma once

#include <windows.h>
#include <cstdint>
#include <string>
#include <vector>

class AudioEngine;

struct AppSettings {
    uint32_t     soundLevel   = 100;
    uint32_t     mode         = 0;      // 0 = per channel, 1 = master
    uint32_t     firstRun     = 0;      // 0 = show tray balloon once
    std::wstring deviceId;              // empty = Default device
    uint32_t     channels     = 0x3FFF; // 14 channels enabled
    bool         autoEnable   = false;
    bool         alwaysOnTop  = false;
    bool         runAtStartup = false;
    uint32_t     activeMode   = 1;      // 0 = Off, 1 = Global, 2 = Dynamic foreground
    bool         gameAutoMode = false;  // Legacy mirror (activeMode == 2)
    std::vector<std::wstring> gameApps; // e.g. {"cs2.exe", "TslGame.exe"}
};

namespace SettingsStore {
    bool Load(AppSettings& settings);
    bool Save(const AppSettings& settings);
    bool IsRunAtStartupEnabled();
    bool SetRunAtStartup(bool enable);
    bool SyncStartupPathIfNeeded();
    bool CleanupAllRegistryData();
}
