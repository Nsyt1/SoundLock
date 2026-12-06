#include "Settings.h"

namespace {
    // Completely isolated from original 3appes Sound Lock (HKCU\Software\3appes\SoundLock & Run\SoundLock)
    constexpr const wchar_t* REG_SUBKEY      = L"Software\\SoundLockEnhanced";
    constexpr const wchar_t* REG_RUN_KEY     = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    constexpr const wchar_t* REG_RUN_VAL     = L"SoundLockEnhanced";
    constexpr const wchar_t* REG_RUN_VAL_OLD = L"LevelLock";

    bool ReadOrInitDword(HKEY hKey, const wchar_t* name, DWORD& value) {
        DWORD sz = sizeof(DWORD);
        LONG rc = RegGetValueW(hKey, nullptr, name, RRF_RT_REG_DWORD, nullptr, &value, &sz);
        if (rc != ERROR_SUCCESS) {
            rc = RegSetValueExW(hKey, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(DWORD));
        }
        return rc == ERROR_SUCCESS;
    }

    bool ReadOrInitString(HKEY hKey, const wchar_t* name, std::wstring& value) {
        wchar_t buf[2048] = {};
        DWORD sz = sizeof(buf);
        LONG rc = RegGetValueW(hKey, nullptr, name, RRF_RT_REG_SZ, nullptr, buf, &sz);
        if (rc == ERROR_SUCCESS) {
            value = buf;
            return true;
        }
        DWORD bytes = static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t));
        rc = RegSetValueExW(hKey, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), bytes);
        return rc == ERROR_SUCCESS;
    }

    std::vector<std::wstring> SplitAppList(const std::wstring& raw) {
        std::vector<std::wstring> out;
        size_t start = 0;
        while (start < raw.size()) {
            size_t pos = raw.find(L';', start);
            std::wstring item = (pos == std::wstring::npos) ? raw.substr(start) : raw.substr(start, pos - start);
            // Trim whitespace
            while (!item.empty() && (item.front() == L' ' || item.front() == L'\t')) item.erase(item.begin());
            while (!item.empty() && (item.back() == L' ' || item.back() == L'\t')) item.pop_back();
            if (!item.empty()) {
                bool dup = false;
                for (const auto& existing : out) {
                    if (_wcsicmp(existing.c_str(), item.c_str()) == 0) {
                        dup = true;
                        break;
                    }
                }
                if (!dup) out.push_back(item);
            }
            if (pos == std::wstring::npos) break;
            start = pos + 1;
        }
        return out;
    }

    std::wstring JoinAppList(const std::vector<std::wstring>& apps) {
        std::wstring res;
        for (size_t i = 0; i < apps.size(); ++i) {
            if (apps[i].empty()) continue;
            if (!res.empty()) res += L';';
            res += apps[i];
        }
        return res;
    }
}

namespace SettingsStore {

bool Load(AppSettings& settings) {
    HKEY hKey = nullptr;
    LONG rc = RegCreateKeyExW(
        HKEY_CURRENT_USER, REG_SUBKEY, 0, nullptr,
        REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, nullptr, &hKey, nullptr);
    if (rc != ERROR_SUCCESS || !hKey) {
        settings.runAtStartup = IsRunAtStartupEnabled();
        return false;
    }

    DWORD soundLevel   = 100;
    DWORD mode         = 0;
    DWORD firstRun     = 0;
    DWORD channels     = 0x3FFF;
    DWORD autoEnable   = 0;
    DWORD alwaysOnTop  = 0;
    DWORD gameAutoMode = 0;
    std::wstring deviceId;
    std::wstring gameAppsRaw;

    ReadOrInitDword(hKey, L"SoundLevel", soundLevel);
    ReadOrInitDword(hKey, L"Mode", mode);
    ReadOrInitDword(hKey, L"FirstRun", firstRun);
    ReadOrInitString(hKey, L"Device", deviceId);
    ReadOrInitDword(hKey, L"Channels", channels);
    ReadOrInitDword(hKey, L"AutoEnable", autoEnable);
    ReadOrInitDword(hKey, L"AlwaysOnTop", alwaysOnTop);
    ReadOrInitDword(hKey, L"GameAutoMode", gameAutoMode);
    ReadOrInitString(hKey, L"GameApps", gameAppsRaw);

    // Load ActiveMode (0 = Off, 1 = Global, 2 = Dynamic); migrate from GameAutoMode if absent
    DWORD activeMode = (gameAutoMode == 1) ? 2u : 1u;
    ReadOrInitDword(hKey, L"ActiveMode", activeMode);
    if (activeMode > 2) activeMode = (gameAutoMode == 1) ? 2u : 1u;

    RegCloseKey(hKey);

    settings.soundLevel   = (soundLevel <= 100) ? soundLevel : 100;
    settings.mode         = (mode == 1) ? 1 : 0;
    settings.firstRun     = (firstRun == 0 || firstRun == 1) ? firstRun : 0;
    settings.deviceId     = deviceId;
    settings.channels     = channels;
    settings.autoEnable   = (autoEnable == 1);
    settings.alwaysOnTop  = (alwaysOnTop == 1);
    settings.activeMode   = activeMode;
    settings.gameAutoMode = (activeMode == 2);
    settings.gameApps     = SplitAppList(gameAppsRaw);
    settings.runAtStartup = IsRunAtStartupEnabled();
    if (settings.runAtStartup) {
        SyncStartupPathIfNeeded();
    }
    return true;
}

bool Save(const AppSettings& settings) {
    HKEY hKey = nullptr;
    LONG rc = RegCreateKeyExW(
        HKEY_CURRENT_USER, REG_SUBKEY, 0, nullptr,
        REG_OPTION_NON_VOLATILE, KEY_ALL_ACCESS, nullptr, &hKey, nullptr);
    if (rc != ERROR_SUCCESS || !hKey) return false;

    DWORD soundLevel   = settings.soundLevel;
    DWORD mode         = settings.mode;
    DWORD firstRun     = 1;
    DWORD channels     = settings.channels;
    DWORD autoEnable   = settings.autoEnable ? 1 : 0;
    DWORD alwaysOnTop  = settings.alwaysOnTop ? 1 : 0;
    DWORD activeMode   = (settings.activeMode <= 2) ? settings.activeMode : 0;
    DWORD gameAutoMode = (activeMode == 2) ? 1 : 0;
    std::wstring gameAppsJoined = JoinAppList(settings.gameApps);
    DWORD devBytes     = static_cast<DWORD>((settings.deviceId.size() + 1) * sizeof(wchar_t));
    DWORD appsBytes    = static_cast<DWORD>((gameAppsJoined.size() + 1) * sizeof(wchar_t));

    RegSetValueExW(hKey, L"SoundLevel", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&soundLevel), sizeof(DWORD));
    RegSetValueExW(hKey, L"Mode", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&mode), sizeof(DWORD));
    RegSetValueExW(hKey, L"FirstRun", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&firstRun), sizeof(DWORD));
    RegSetValueExW(hKey, L"Device", 0, REG_SZ, reinterpret_cast<const BYTE*>(settings.deviceId.c_str()), devBytes);
    RegSetValueExW(hKey, L"Channels", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&channels), sizeof(DWORD));
    RegSetValueExW(hKey, L"AutoEnable", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&autoEnable), sizeof(DWORD));
    RegSetValueExW(hKey, L"AlwaysOnTop", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&alwaysOnTop), sizeof(DWORD));
    RegSetValueExW(hKey, L"ActiveMode", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&activeMode), sizeof(DWORD));
    RegSetValueExW(hKey, L"GameAutoMode", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&gameAutoMode), sizeof(DWORD));
    RegSetValueExW(hKey, L"GameApps", 0, REG_SZ, reinterpret_cast<const BYTE*>(gameAppsJoined.c_str()), appsBytes);

    RegCloseKey(hKey);
    return true;
}

bool IsRunAtStartupEnabled() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_RUN_KEY, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    LONG rc = RegGetValueW(hKey, nullptr, REG_RUN_VAL, RRF_RT_REG_SZ, nullptr, nullptr, nullptr);
    if (rc != ERROR_SUCCESS) {
        rc = RegGetValueW(hKey, nullptr, REG_RUN_VAL_OLD, RRF_RT_REG_SZ, nullptr, nullptr, nullptr);
    }
    RegCloseKey(hKey);
    return rc == ERROR_SUCCESS;
}

bool SetRunAtStartup(bool enable) {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_RUN_KEY, 0, KEY_SET_VALUE, &hKey) != ERROR_SUCCESS) {
        return false;
    }
    // Always remove any legacy Run entry so there are never duplicates
    RegDeleteValueW(hKey, REG_RUN_VAL_OLD);
    LONG rc = ERROR_SUCCESS;
    if (enable) {
        wchar_t exePath[MAX_PATH] = {};
        GetModuleFileNameW(nullptr, exePath, MAX_PATH);
        std::wstring quotedPath = std::wstring(L"\"") + exePath + L"\"";
        DWORD bytes = static_cast<DWORD>((quotedPath.size() + 1) * sizeof(wchar_t));
        rc = RegSetValueExW(hKey, REG_RUN_VAL, 0, REG_SZ, reinterpret_cast<const BYTE*>(quotedPath.c_str()), bytes);
    } else {
        rc = RegDeleteValueW(hKey, REG_RUN_VAL);
        if (rc == ERROR_FILE_NOT_FOUND) rc = ERROR_SUCCESS;
    }
    RegCloseKey(hKey);
    return rc == ERROR_SUCCESS;
}

bool SyncStartupPathIfNeeded() {
    HKEY hKey = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, REG_RUN_KEY, 0, KEY_READ, &hKey) != ERROR_SUCCESS) {
        return false;
    }

    wchar_t curVal[MAX_PATH * 2] = {};
    DWORD sz = sizeof(curVal);
    LONG rc = RegGetValueW(hKey, nullptr, REG_RUN_VAL, RRF_RT_REG_SZ, nullptr, curVal, &sz);
    bool hadLegacy = false;
    if (rc != ERROR_SUCCESS) {
        sz = sizeof(curVal);
        rc = RegGetValueW(hKey, nullptr, REG_RUN_VAL_OLD, RRF_RT_REG_SZ, nullptr, curVal, &sz);
        hadLegacy = (rc == ERROR_SUCCESS);
    }
    RegCloseKey(hKey);

    if (rc != ERROR_SUCCESS) return false;

    wchar_t exePath[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) == 0) return false;
    std::wstring expected = std::wstring(L"\"") + exePath + L"\"";

    if (hadLegacy || _wcsicmp(curVal, expected.c_str()) != 0) {
        return SetRunAtStartup(true);
    }
    return true;
}

bool CleanupAllRegistryData() {
    // 1. Remove startup Run entry if present
    SetRunAtStartup(false);

    // 2. Delete HKCU\Software\SoundLockEnhanced and all its values (never touches original 3appes Sound Lock)
    LONG rc1 = RegDeleteKeyW(HKEY_CURRENT_USER, REG_SUBKEY);

    return (rc1 == ERROR_SUCCESS || rc1 == ERROR_FILE_NOT_FOUND);
}

} // namespace SettingsStore
