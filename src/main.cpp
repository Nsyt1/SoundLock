#include <windows.h>
#include <commctrl.h>
#include <commdlg.h>
#include <shellapi.h>
#include <tlhelp32.h>
#include <dwmapi.h>
#include <gdiplus.h>

#include <memory>
#include <string>
#include <vector>
#include <unordered_map>
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwctype>

#include "resource.h"
#include "AudioEngine.h"
#include "Settings.h"

using namespace Gdiplus;

#ifndef DWMWA_WINDOW_CORNER_PREFERENCE
#define DWMWA_WINDOW_CORNER_PREFERENCE 33
#endif
#ifndef DWMWA_BORDER_COLOR
#define DWMWA_BORDER_COLOR 34
#endif
#ifndef DWMWCP_ROUND
#define DWMWCP_ROUND 2
#endif

namespace {

// Apple macOS Control Center style popup geometry
constexpr int MAIN_WIN_W      = 166;
constexpr int MAIN_WIN_H      = 286;
constexpr int HEADER_H        = 40;
constexpr int FOOTER_Y        = 202;
constexpr int FOOTER_DIV_Y    = 244;

// Interactive hit zones (client coordinates)
constexpr RECT RC_GEAR        = { 108, 8, 132, 32 };
constexpr RECT RC_MAIN_CLOSE  = { 136, 8, 160, 32 };
constexpr RECT RC_SLIDER_HIT  = { 14, 52, 54, 194 };
constexpr int  SLIDER_CX      = 34;
constexpr int  SLIDER_TOP     = 64;
constexpr int  SLIDER_BOT     = 184;
constexpr int  SLIDER_H       = SLIDER_BOT - SLIDER_TOP; // 120px

constexpr RECT RC_METER_BOX   = { 62, 62, 150, 186 };
constexpr RECT RC_SWITCH      = { 106, 211, 150, 235 };
constexpr RECT RC_SWITCH_DYN  = { 106, 253, 150, 277 };

// Timing for floating percentage pill
constexpr DWORD PILL_HOLD_MS  = 1100;
constexpr DWORD PILL_FADE_MS  = 350;

// Smooth rounded rectangle GraphicsPath helper
void AddRoundedRectPath(GraphicsPath& path, REAL x, REAL y, REAL w, REAL h, REAL r) {
    if (w <= 0.0f || h <= 0.0f) return;
    REAL d = r * 2.0f;
    if (d > w) d = w;
    if (d > h) d = h;
    if (d <= 0.1f) {
        path.AddRectangle(RectF(x, y, w, h));
        return;
    }
    path.AddArc(x, y, d, d, 180.0f, 90.0f);
    path.AddArc(x + w - d, y, d, d, 270.0f, 90.0f);
    path.AddArc(x + w - d, y + h - d, d, d, 0.0f, 90.0f);
    path.AddArc(x, y + h - d, d, d, 90.0f, 90.0f);
    path.CloseFigure();
}

void ApplyAppleWindowCorners(HWND hwnd, bool setBorderColor) {
    DWORD pref = DWMWCP_ROUND;
    DwmSetWindowAttribute(hwnd, DWMWA_WINDOW_CORNER_PREFERENCE, &pref, sizeof(pref));
    if (setBorderColor) {
        COLORREF borderCol = RGB(210, 210, 218);
        DwmSetWindowAttribute(hwnd, DWMWA_BORDER_COLOR, &borderCol, sizeof(borderCol));
    }
}

bool PtInRectXY(const RECT& rc, int x, int y) {
    return x >= rc.left && x < rc.right && y >= rc.top && y < rc.bottom;
}

// Application global state
struct AppContext {
    HINSTANCE hInst          = nullptr;
    ULONG_PTR gdiplusToken   = 0;

    HWND      hwndMain       = nullptr;
    HWND      hwndSettings   = nullptr;
    HWND      hwndAbout      = nullptr;

    HDC       hdcBack        = nullptr;
    HBITMAP   hBmpBack       = nullptr;
    HBITMAP   hBmpBackOld    = nullptr;
    HBRUSH    hBrushDlgBg    = nullptr;

    HMENU     hMenuMain      = nullptr;
    HMENU     hMenuSettings  = nullptr;
    HMENU     hMenuMode      = nullptr;
    HMENU     hMenuChannels  = nullptr;
    HMENU     hMenuDevices   = nullptr;

    NOTIFYICONDATAW nid      = {};
    UINT      wmTaskbarCreated = 0;

    std::wstring appTitle;
    std::wstring windowClass;
    std::wstring balloonInfo;
    std::wstring versionStr;
    std::wstring baseTooltip;

    std::unique_ptr<AudioEngine> audio;
    AppSettings settings;

    bool      isVisible         = false;
    bool      justShown         = false;
    bool      uninstalling      = false;
    DWORD     lastHideTick      = 0;
    DWORD     reEnableTick      = 0;
    bool      propChangePending = false;
    DWORD     propChangeTick    = 0;
    bool      paintToggle       = false;

    // Interactive UI state
    bool      draggingSlider    = false;
    bool      hoverGear         = false;
    bool      pressGear         = false;
    bool      hoverClose        = false;
    bool      pressClose        = false;
    bool      hoverSwitch       = false;
    bool      hoverSwitchDyn    = false;
    bool      hoverSlider       = false;
    bool      trackingMouse     = false;

    // Live floating percentage pill state
    bool      showLevelPill     = false;
    DWORD     pillLastEditTick  = 0;

    // Smooth iOS/macOS switch knob animation (0.0 = OFF, 1.0 = ON)
    float     switchAnimPos     = 0.0f;
    float     dynSwitchAnimPos  = 0.0f;

    // Game / Dynamic foreground auto-enable state
    bool      dynamicActive     = false;
    DWORD     lastGameCheckTick = 0;
    bool      gameDetected      = false;
    std::wstring activeGameName;
    bool      userDraggedPos    = false;
};

AppContext g_app;

std::wstring LoadResString(UINT id) {
    wchar_t buf[256] = {};
    LoadStringW(g_app.hInst, id, buf, 256);
    return buf;
}

HICON LoadSmallIconRes(UINT id) {
    HICON hIcon = nullptr;
    if (SUCCEEDED(LoadIconMetric(g_app.hInst, MAKEINTRESOURCEW(id), LIM_SMALL, &hIcon))) {
        return hIcon;
    }
    return static_cast<HICON>(LoadImageW(
        g_app.hInst, MAKEINTRESOURCEW(id), IMAGE_ICON,
        GetSystemMetrics(SM_CXSMICON), GetSystemMetrics(SM_CYSMICON), LR_DEFAULTCOLOR));
}

HICON LoadLargeIconRes(UINT id) {
    HICON hIcon = nullptr;
    if (SUCCEEDED(LoadIconMetric(g_app.hInst, MAKEINTRESOURCEW(id), LIM_LARGE, &hIcon))) {
        return hIcon;
    }
    return static_cast<HICON>(LoadImageW(
        g_app.hInst, MAKEINTRESOURCEW(id), IMAGE_ICON,
        GetSystemMetrics(SM_CXICON), GetSystemMetrics(SM_CYICON), LR_DEFAULTCOLOR));
}

// Forward declarations
void PersistSettings();
void UpdateTrayTooltip();
void RebuildChannelsMenu();
void RebuildDevicesMenu();
void SyncSettingsWindowFromApp();
void OpenAboutDialog();
void OpenSettingsDialog();
void ToggleSoundLock();
void PauseSoundLockForExternalVolume();
LRESULT CALLBACK SettingsWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);
LRESULT CALLBACK AppleAlertWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

void PersistSettings() {
    if (!g_app.audio || g_app.uninstalling) return;
    g_app.settings.soundLevel = g_app.audio->GetSoundLevel();
    g_app.settings.mode       = static_cast<uint32_t>(g_app.audio->GetMode());
    g_app.settings.channels   = g_app.audio->GetChannelMask();
    g_app.settings.deviceId   = g_app.audio->UseDefaultDevice() ? L"" : g_app.audio->GetCurrentDeviceId();
    g_app.settings.firstRun   = 1;
    SettingsStore::Save(g_app.settings);
}

// Position popup cleanly near tray icon / cursor clamped to work area
void PositionPopupWindow(HWND hwnd, int px, int py) {
    int x = px - MAIN_WIN_W / 2;
    int y = py - MAIN_WIN_H;

    RECT work = {};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        GetWindowRect(GetDesktopWindow(), &work);
    }

    if (y < work.top + 8) {
        y = py + 24;
    }
    if (y + MAIN_WIN_H > work.bottom - 8) {
        y = work.bottom - MAIN_WIN_H - 8;
    }
    if (x < work.left + 8) {
        x = work.left + 8;
    }
    if (x + MAIN_WIN_W > work.right - 8) {
        x = work.right - MAIN_WIN_W - 8;
    }

    SetWindowPos(hwnd, HWND_TOPMOST, x, y, MAIN_WIN_W, MAIN_WIN_H, SWP_NOACTIVATE | SWP_FRAMECHANGED);
}

void UpdateTrayTooltip() {
    if (!g_app.audio) return;

    std::wstring tip = g_app.baseTooltip;
    if (g_app.audio->IsEnabled()) {
        wchar_t suffix[128] = {};
        if (g_app.dynamicActive) {
            if (g_app.gameDetected && !g_app.activeGameName.empty()) {
                swprintf(suffix, 128, L" - 动态已开 (%ls · %u%%)", g_app.activeGameName.c_str(), g_app.audio->GetSoundLevel());
            } else {
                swprintf(suffix, 128, L" - 动态已开 (%u%%)", g_app.audio->GetSoundLevel());
            }
        } else {
            swprintf(suffix, 128, L" - 全局已开 (%u%%)", g_app.audio->GetSoundLevel());
        }
        tip += suffix;
    } else if (g_app.dynamicActive) {
        tip += L" - 动态待机";
    } else {
        tip += L" - 已关闭";
    }

    if (g_app.nid.uFlags & NIF_INFO) {
        std::memset(g_app.nid.szInfo, 0, sizeof(g_app.nid.szInfo));
        std::memset(g_app.nid.szInfoTitle, 0, sizeof(g_app.nid.szInfoTitle));
        g_app.nid.uFlags &= ~NIF_INFO;
    }

    wcsncpy(g_app.nid.szTip, tip.c_str(), ARRAYSIZE(g_app.nid.szTip) - 1);
    g_app.nid.szTip[ARRAYSIZE(g_app.nid.szTip) - 1] = L'\0';
    Shell_NotifyIconW(NIM_MODIFY, &g_app.nid);
}

void AddTrayIcon(HWND hwnd) {
    std::memset(&g_app.nid, 0, sizeof(g_app.nid));
    g_app.nid.cbSize = sizeof(NOTIFYICONDATAW);
    g_app.nid.hWnd = hwnd;
    g_app.nid.uID = ID_TRAY_ICON;
    g_app.nid.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    g_app.nid.uCallbackMessage = WM_APP_TRAY_ICON;
    g_app.nid.hIcon = LoadSmallIconRes(
        (g_app.audio && g_app.audio->IsEnabled()) ? IDI_TRAY_LOCKED : IDI_TRAY_UNLOCKED);

    Shell_NotifyIconW(NIM_ADD, &g_app.nid);
    UpdateTrayTooltip();
}

void UpdateTrayIconGraphic() {
    if (g_app.nid.hIcon) {
        DestroyIcon(g_app.nid.hIcon);
    }
    g_app.nid.hIcon = LoadSmallIconRes(
        (g_app.audio && g_app.audio->IsEnabled()) ? IDI_TRAY_LOCKED : IDI_TRAY_UNLOCKED);
    Shell_NotifyIconW(NIM_MODIFY, &g_app.nid);
}

void TriggerLevelPill() {
    g_app.showLevelPill = true;
    g_app.pillLastEditTick = GetTickCount();
}

void SetSoundLevelFromSliderY(int mouseY) {
    int clamped = std::clamp(mouseY, SLIDER_TOP, SLIDER_BOT);
    int level = static_cast<int>(std::lround(100.0 * (SLIDER_BOT - clamped) / static_cast<double>(SLIDER_H)));
    level = std::clamp(level, 0, 100);
    if (g_app.audio) {
        g_app.audio->SetSoundLevel(static_cast<uint32_t>(level));
    }
    TriggerLevelPill();
    UpdateTrayTooltip();
    InvalidateRect(g_app.hwndMain, nullptr, FALSE);
}

void AdjustSoundLevelByDelta(int delta) {
    if (!g_app.audio) return;
    int level = static_cast<int>(g_app.audio->GetSoundLevel()) + delta;
    level = std::clamp(level, 0, 100);
    g_app.audio->SetSoundLevel(static_cast<uint32_t>(level));
    TriggerLevelPill();
    UpdateTrayTooltip();
    InvalidateRect(g_app.hwndMain, nullptr, FALSE);
    PersistSettings();
}

// Reusable authentic Apple iOS/macOS Switch Toggle renderer
void DrawAppleSwitch(Graphics& g, REAL sx, REAL sy, REAL sw, REAL sh, float animPos, bool hovered) {
    float t = std::clamp(animPos, 0.0f, 1.0f);

    // Interpolate pill color between Apple Slate Gray (#B4B4BE) and Apple Green (#30BE52)
    BYTE rOff = hovered ? 168 : 180;
    BYTE gOff = hovered ? 168 : 180;
    BYTE bOff = hovered ? 178 : 190;
    BYTE rOn  = hovered ? 42  : 48;
    BYTE gOn  = hovered ? 178 : 190;
    BYTE bOn  = hovered ? 74  : 82;

    BYTE cr = static_cast<BYTE>(rOff + (rOn - rOff) * t);
    BYTE cg = static_cast<BYTE>(gOff + (gOn - gOff) * t);
    BYTE cb = static_cast<BYTE>(bOff + (bOn - bOff) * t);

    GraphicsPath swPath;
    AddRoundedRectPath(swPath, sx, sy, sw, sh, sh * 0.5f);
    SolidBrush swBr(Color(255, cr, cg, cb));
    g.FillPath(&swBr, &swPath);

    REAL kDiam = sh - 4.0f;
    REAL kx = sx + 2.0f + (sw - kDiam - 4.0f) * t;
    REAL ky = sy + 2.0f;

    SolidBrush kShadow(Color(52, 0, 0, 0));
    g.FillEllipse(&kShadow, kx, ky + 1.0f, kDiam, kDiam);
    SolidBrush kWhite(Color(255, 248, 248, 250));
    g.FillEllipse(&kWhite, kx, ky, kDiam, kDiam);
}

// Draw crisp vector gear icon inside RC_GEAR
void DrawAppleGearIcon(Graphics& g, REAL cx, REAL cy, Color col) {
    Pen pen(col, 1.55f);
    SolidBrush brush(col);

    // 8 teeth
    const int teeth = 8;
    for (int i = 0; i < teeth; ++i) {
        double ang = i * (3.14159265358979323846 * 2.0 / teeth);
        REAL x1 = cx + static_cast<REAL>(std::cos(ang) * 5.2);
        REAL y1 = cy + static_cast<REAL>(std::sin(ang) * 5.2);
        REAL x2 = cx + static_cast<REAL>(std::cos(ang) * 7.2);
        REAL y2 = cy + static_cast<REAL>(std::sin(ang) * 7.2);
        Pen toothPen(col, 2.0f);
        toothPen.SetStartCap(LineCapRound);
        toothPen.SetEndCap(LineCapRound);
        g.DrawLine(&toothPen, x1, y1, x2, y2);
    }
    // Outer ring
    g.DrawEllipse(&pen, cx - 5.0f, cy - 5.0f, 10.0f, 10.0f);
    // Inner hole ring
    Pen innerPen(col, 1.3f);
    g.DrawEllipse(&innerPen, cx - 2.1f, cy - 2.1f, 4.2f, 4.2f);
}

// Full Apple macOS Control Center double-buffered render
void RenderMainWindow(HDC hdcTarget) {
    if (!g_app.hdcBack) {
        g_app.hdcBack = CreateCompatibleDC(hdcTarget);
        g_app.hBmpBack = CreateCompatibleBitmap(hdcTarget, MAIN_WIN_W, MAIN_WIN_H);
        g_app.hBmpBackOld = static_cast<HBITMAP>(SelectObject(g_app.hdcBack, g_app.hBmpBack));
    }

    Graphics g(g_app.hdcBack);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);

    bool isEnabled = g_app.audio && g_app.audio->IsEnabled();
    uint32_t soundLevel = g_app.audio ? g_app.audio->GetSoundLevel() : 100;

    // 1. Background surfaces (soft low-glare Apple macOS Light palette)
    SolidBrush bgBody(Color(255, 226, 226, 232));      // #E2E2E8 soft macOS gray
    SolidBrush bgBar(Color(255, 235, 235, 240));       // #EBEBF0 soft toolbar off-white
    g.FillRectangle(&bgBody, 0, 0, MAIN_WIN_W, MAIN_WIN_H);
    g.FillRectangle(&bgBar, 0, 0, MAIN_WIN_W, HEADER_H);
    g.FillRectangle(&bgBar, 0, FOOTER_Y, MAIN_WIN_W, MAIN_WIN_H - FOOTER_Y);

    // Subtle hairline dividers
    Pen hairline(Color(255, 206, 206, 214), 1.0f);     // #CECED6
    g.DrawLine(&hairline, 0.0f, static_cast<REAL>(HEADER_H), static_cast<REAL>(MAIN_WIN_W), static_cast<REAL>(HEADER_H));
    g.DrawLine(&hairline, 0.0f, static_cast<REAL>(FOOTER_Y), static_cast<REAL>(MAIN_WIN_W), static_cast<REAL>(FOOTER_Y));

    // Fonts
    FontFamily fontFam(L"Microsoft YaHei UI");
    Font fontTitle(&fontFam, 12.5f, FontStyleBold, UnitPixel);
    Font fontSmall(&fontFam, 10.5f, FontStyleRegular, UnitPixel);
    Font fontTiny(&fontFam, 9.5f, FontStyleBold, UnitPixel);
    Font fontFooter(&fontFam, 12.0f, FontStyleRegular, UnitPixel);
    Font fontPill(&fontFam, 11.5f, FontStyleBold, UnitPixel);

    // 2. Top Header: status indicator dot + title + Apple gear button
    Color dotCol = isEnabled ? Color(255, 48, 190, 82) : Color(255, 162, 162, 170);
    SolidBrush dotBrush(dotCol);
    g.FillEllipse(&dotBrush, 14.0f, 16.5f, 7.5f, 7.5f);

    SolidBrush textPrimary(Color(255, 28, 28, 30));    // #1C1C1E
    SolidBrush textSecondary(Color(255, 86, 86, 94));  // #56565E readable Apple gray
    StringFormat sfLeft;
    sfLeft.SetAlignment(StringAlignmentNear);
    sfLeft.SetLineAlignment(StringAlignmentCenter);

    g.DrawString(L"声音锁", -1, &fontTitle, RectF(26.0f, 0.0f, 80.0f, static_cast<REAL>(HEADER_H)), &sfLeft, &textPrimary);

    // Settings gear button hover/press circle
    if (g_app.pressGear) {
        SolidBrush pressBr(Color(255, 204, 204, 212));
        g.FillEllipse(&pressBr, static_cast<REAL>(RC_GEAR.left), static_cast<REAL>(RC_GEAR.top), 24.0f, 24.0f);
    } else if (g_app.hoverGear) {
        SolidBrush hoverBr(Color(255, 218, 218, 226));
        g.FillEllipse(&hoverBr, static_cast<REAL>(RC_GEAR.left), static_cast<REAL>(RC_GEAR.top), 24.0f, 24.0f);
    }
    DrawAppleGearIcon(g, (RC_GEAR.left + RC_GEAR.right) * 0.5f, (RC_GEAR.top + RC_GEAR.bottom) * 0.5f,
                      g_app.hoverGear ? Color(255, 28, 28, 30) : Color(255, 92, 92, 98));

    // Close / Hide button (also turns off "始终显示主窗口")
    {
        REAL cx = static_cast<REAL>(RC_MAIN_CLOSE.left);
        REAL cy = static_cast<REAL>(RC_MAIN_CLOSE.top);
        if (g_app.pressClose) {
            SolidBrush br(Color(255, 228, 196, 200));
            g.FillEllipse(&br, cx, cy, 24.0f, 24.0f);
        } else if (g_app.hoverClose) {
            SolidBrush br(Color(255, 238, 214, 218));
            g.FillEllipse(&br, cx, cy, 24.0f, 24.0f);
        }
        Pen xPen((g_app.hoverClose || g_app.pressClose) ? Color(255, 212, 46, 38) : Color(255, 102, 102, 110), 1.55f);
        xPen.SetStartCap(LineCapRound);
        xPen.SetEndCap(LineCapRound);
        g.DrawLine(&xPen, cx + 8.0f, cy + 8.0f, cx + 16.0f, cy + 16.0f);
        g.DrawLine(&xPen, cx + 16.0f, cy + 8.0f, cx + 8.0f, cy + 16.0f);
    }

    // 3. Subtle threshold caption above meter ("上限 30%")
    StringFormat sfCenter;
    sfCenter.SetAlignment(StringAlignmentCenter);
    sfCenter.SetLineAlignment(StringAlignmentCenter);
    wchar_t capBuf[32] = {};
    swprintf(capBuf, 32, L"上限 %u%%", soundLevel);
    g.DrawString(capBuf, -1, &fontSmall,
                 RectF(static_cast<REAL>(RC_METER_BOX.left), 44.0f,
                       static_cast<REAL>(RC_METER_BOX.right - RC_METER_BOX.left), 16.0f),
                 &sfCenter, &textSecondary);

    // 4. Custom Apple macOS Vertical Slider (higher contrast track & crisp ticks)
    REAL trackX = SLIDER_CX - 4.0f;
    REAL trackW = 8.0f;
    REAL knobY  = SLIDER_BOT - (static_cast<REAL>(soundLevel) * SLIDER_H / 100.0f);

    // Clear tick marks every 10% (major ticks at 0%, 50%, 100%)
    Pen majorTickPen(Color(255, 110, 110, 120), 1.4f);
    Pen minorTickPen(Color(255, 146, 146, 156), 1.0f);
    for (int pct = 0; pct <= 100; pct += 10) {
        REAL ty = SLIDER_BOT - (pct * SLIDER_H / 100.0f);
        bool isMajor = (pct == 0 || pct == 50 || pct == 100);
        REAL tw = isMajor ? 6.0f : 3.5f;
        g.DrawLine(isMajor ? &majorTickPen : &minorTickPen, SLIDER_CX + 11.0f, ty, SLIDER_CX + 11.0f + tw, ty);
    }

    // Unfilled capsule track (distinct medium-gray groove + subtle outline)
    {
        GraphicsPath trackPath;
        AddRoundedRectPath(trackPath, trackX, static_cast<REAL>(SLIDER_TOP), trackW, static_cast<REAL>(SLIDER_H), 4.0f);
        SolidBrush trackBg(Color(255, 184, 184, 194)); // #B8B8C2 clearly visible groove
        g.FillPath(&trackBg, &trackPath);
        Pen trackOutline(Color(255, 162, 162, 174), 1.0f);
        g.DrawPath(&trackOutline, &trackPath);

        // Filled lower portion (Apple System Blue when ON, muted slate when OFF)
        REAL fillH = SLIDER_BOT - knobY;
        if (fillH > 0.5f) {
            GraphicsPath fillPath;
            AddRoundedRectPath(fillPath, trackX, knobY, trackW, fillH, 4.0f);
            Color fillCol = isEnabled ? Color(255, 0, 122, 255) : Color(255, 132, 132, 140);
            SolidBrush fillBr(fillCol);
            g.FillPath(&fillBr, &fillPath);
        }
    }

    // Circular soft off-white knob with clear shadow & crisp ring
    REAL knobR = (g_app.draggingSlider || g_app.hoverSlider) ? 9.5f : 9.0f;
    {
        SolidBrush shadowBr(Color(52, 0, 0, 0));
        g.FillEllipse(&shadowBr, SLIDER_CX - knobR, knobY - knobR + 1.5f, knobR * 2.0f, knobR * 2.0f);

        SolidBrush knobFill(Color(255, 248, 248, 250)); // #F8F8FA soft off-white
        g.FillEllipse(&knobFill, SLIDER_CX - knobR, knobY - knobR, knobR * 2.0f, knobR * 2.0f);

        Pen knobBorder(g_app.draggingSlider ? Color(255, 0, 122, 255) : Color(255, 156, 156, 168),
                       g_app.draggingSlider ? 1.6f : 1.2f);
        g.DrawEllipse(&knobBorder, SLIDER_CX - knobR, knobY - knobR, knobR * 2.0f, knobR * 2.0f);
    }

    // 5. Sleek Rounded Dual-Channel Level Meter (clean original single-layer post-limited display)
    {
        REAL bx = static_cast<REAL>(RC_METER_BOX.left);
        REAL by = static_cast<REAL>(RC_METER_BOX.top);
        REAL bw = static_cast<REAL>(RC_METER_BOX.right - RC_METER_BOX.left);
        REAL bh = static_cast<REAL>(RC_METER_BOX.bottom - RC_METER_BOX.top);

        GraphicsPath boxPath;
        AddRoundedRectPath(boxPath, bx, by, bw, bh, 8.0f);
        SolidBrush meterBg(Color(255, 239, 239, 243)); // #EFEFF3 soft card background
        g.FillPath(&meterBg, &boxPath);
        Pen boxBorder(Color(255, 194, 194, 204), 1.0f);
        g.DrawPath(&boxBorder, &boxPath);

        const REAL pad = 5.0f;
        REAL ix = bx + pad;
        REAL iy = by + pad;
        REAL iw = bw - pad * 2.0f;
        REAL ih = bh - pad * 2.0f;

        std::vector<float> outPeaks;
        std::vector<float> inPeaks;
        bool hasData = g_app.audio && g_app.audio->GetDisplayMeterData(outPeaks, inPeaks);
        bool isMaster = g_app.audio && (g_app.audio->GetMode() == MODE_MASTER);

        std::vector<UINT> activeChs;
        if (isMaster) {
            activeChs.push_back(0);
        } else if (hasData) {
            for (UINT i = 0; i < outPeaks.size(); ++i) {
                if (g_app.audio->IsChannelEnabled(i)) activeChs.push_back(i);
            }
        }
        bool noChannelSelected = (!isMaster && hasData && activeChs.empty());
        if (activeChs.empty()) {
            activeChs.push_back(0);
        }

        UINT numBars = static_cast<UINT>(activeChs.size());
        REAL gap = (numBars <= 2) ? 4.0f : 2.0f;
        REAL barW = (iw - gap * (numBars - 1)) / static_cast<REAL>(numBars);
        if (barW < 2.0f) barW = 2.0f;
        REAL barRadius = (barW >= 10.0f) ? 3.5f : 1.5f;

        // Distinct recessed channel wells (#D2D2DA + subtle inner border)
        SolidBrush slotBg(Color(255, 210, 210, 218));
        Pen slotBorder(Color(255, 192, 192, 202), 1.0f);
        for (UINT idx = 0; idx < numBars; ++idx) {
            REAL cx = ix + idx * (barW + gap);
            GraphicsPath slotPath;
            AddRoundedRectPath(slotPath, cx, iy, barW, ih, barRadius);
            g.FillPath(&slotBg, &slotPath);
            g.DrawPath(&slotBorder, &slotPath);
        }

        if (!noChannelSelected && hasData && g_app.audio->HasActiveDevice() && !g_app.audio->IsMuted()) {
            LinearGradientBrush outGrad(
                PointF(ix, iy + ih), PointF(ix, iy),
                Color(255, 48, 190, 82), Color(255, 255, 59, 48));
            Color gradColors[4] = {
                Color(255, 48, 190, 82),   // 0%   Apple Green
                Color(255, 250, 198, 0),   // 55%  Apple Yellow
                Color(255, 255, 145, 0),   // 80%  Apple Orange
                Color(255, 255, 59, 48)    // 100% Apple Red
            };
            REAL gradPos[4] = { 0.0f, 0.55f, 0.80f, 1.0f };
            outGrad.SetInterpolationColors(gradColors, gradPos, 4);

            for (UINT idx = 0; idx < numBars; ++idx) {
                UINT ch = activeChs[idx];
                if (ch >= outPeaks.size()) continue;

                // Original-style display:
                // - L channel (and master/other channels): strictly post-limited output (never exceeds red line when ON)
                // - R channel (ch == 1 in per-channel mode): real-time loudness scaled by system volume (can exceed red line)
                float dispVal = 0.0f;
                if (!isMaster && ch == 1 && ch < inPeaks.size()) {
                    dispVal = inPeaks[ch];
                } else {
                    dispVal = outPeaks[ch];
                    if (isEnabled) {
                        dispVal = std::min(dispVal, static_cast<float>(soundLevel));
                    }
                }
                dispVal = std::clamp(dispVal, 0.0f, 100.0f);
                REAL cx = ix + idx * (barW + gap);

                if (dispVal > 0.5f) {
                    REAL barH = ih * (dispVal / 100.0f);
                    REAL barTop = iy + ih - barH;
                    GraphicsPath barPath;
                    AddRoundedRectPath(barPath, cx, barTop, barW, barH, barRadius);
                    g.FillPath(&outGrad, &barPath);
                }
            }
        }

        // Apple System Red threshold line
        REAL limitY = iy + ih - (ih * static_cast<REAL>(soundLevel) / 100.0f);
        Pen redPen(Color(255, 245, 48, 42), 1.8f);
        redPen.SetStartCap(LineCapRound);
        redPen.SetEndCap(LineCapRound);
        g.DrawLine(&redPen, ix - 1.0f, limitY, ix + iw + 1.0f, limitY);

        // Channel labels below meter ("主音量", "未选声道", or exact per-bar "L" / "R" / "3"..)
        if (isMaster) {
            g.DrawString(L"主音量", -1, &fontTiny, RectF(bx, by + bh + 1.0f, bw, 14.0f), &sfCenter, &textSecondary);
        } else if (noChannelSelected) {
            g.DrawString(L"未选声道", -1, &fontTiny, RectF(bx, by + bh + 1.0f, bw, 14.0f), &sfCenter, &textSecondary);
        } else if (numBars <= 6) {
            for (UINT idx = 0; idx < numBars; ++idx) {
                UINT ch = activeChs[idx];
                wchar_t lbl[16] = {};
                if (ch == 0)      wcscpy(lbl, L"L");
                else if (ch == 1) wcscpy(lbl, L"R");
                else              swprintf(lbl, 16, L"%u", ch + 1);
                REAL cx = ix + idx * (barW + gap);
                g.DrawString(lbl, -1, &fontTiny, RectF(cx, by + bh + 1.0f, barW, 14.0f), &sfCenter, &textSecondary);
            }
        } else {
            wchar_t lbl[32] = {};
            swprintf(lbl, 32, L"%u 声道", numBars);
            g.DrawString(lbl, -1, &fontTiny, RectF(bx, by + bh + 1.0f, bw, 14.0f), &sfCenter, &textSecondary);
        }
    }

    // 6. Floating Fading Percentage Pill while adjusting slider (auto-fades after release)
    if (g_app.showLevelPill) {
        DWORD elapsed = GetTickCount() - g_app.pillLastEditTick;
        float alphaFactor = 1.0f;
        if (!g_app.draggingSlider) {
            if (elapsed >= PILL_HOLD_MS + PILL_FADE_MS) {
                g_app.showLevelPill = false;
                alphaFactor = 0.0f;
            } else if (elapsed > PILL_HOLD_MS) {
                alphaFactor = 1.0f - static_cast<float>(elapsed - PILL_HOLD_MS) / static_cast<float>(PILL_FADE_MS);
            }
        }
        if (alphaFactor > 0.01f) {
            BYTE bgA  = static_cast<BYTE>(std::clamp(static_cast<int>(232.0f * alphaFactor), 0, 232));
            BYTE txtA = static_cast<BYTE>(std::clamp(static_cast<int>(255.0f * alphaFactor), 0, 255));
            BYTE shA  = static_cast<BYTE>(std::clamp(static_cast<int>(55.0f * alphaFactor), 0, 55));

            REAL pillW = 46.0f;
            REAL pillH = 22.0f;
            REAL pillX = 56.0f;
            REAL pillY = std::clamp(knobY - pillH * 0.5f, 52.0f, 174.0f);

            GraphicsPath shPath;
            AddRoundedRectPath(shPath, pillX, pillY + 2.0f, pillW, pillH, 11.0f);
            SolidBrush shBr(Color(shA, 0, 0, 0));
            g.FillPath(&shBr, &shPath);

            GraphicsPath pillPath;
            AddRoundedRectPath(pillPath, pillX, pillY, pillW, pillH, 11.0f);
            SolidBrush pillBr(Color(bgA, 28, 28, 30)); // macOS dark frosted pill
            g.FillPath(&pillBr, &pillPath);

            wchar_t pctBuf[16] = {};
            swprintf(pctBuf, 16, L"%u%%", soundLevel);
            SolidBrush pillTxt(Color(txtA, 255, 255, 255));
            g.DrawString(pctBuf, -1, &fontPill, RectF(pillX, pillY, pillW, pillH), &sfCenter, &pillTxt);
        }
    }

    // 7. Bottom Footer: Dual Apple iOS/macOS Switches (Global + Dynamic)
    const bool globalOn  = (!g_app.dynamicActive && isEnabled);
    const bool dynamicOn = g_app.dynamicActive;

    // Row 1: 全局开关
    const wchar_t* globalLabel = globalOn ? L"全局已开" : L"全局启用";
    g.DrawString(globalLabel, -1, &fontFooter,
                 RectF(16.0f, static_cast<REAL>(FOOTER_Y), 84.0f, static_cast<REAL>(FOOTER_DIV_Y - FOOTER_Y)),
                 &sfLeft, globalOn ? &textPrimary : &textSecondary);
    DrawAppleSwitch(g,
                    static_cast<REAL>(RC_SWITCH.left),
                    static_cast<REAL>(RC_SWITCH.top),
                    static_cast<REAL>(RC_SWITCH.right - RC_SWITCH.left),
                    static_cast<REAL>(RC_SWITCH.bottom - RC_SWITCH.top),
                    g_app.switchAnimPos,
                    g_app.hoverSwitch);

    // Subtle hairline divider between Global and Dynamic switches
    Pen footSubDiv(Color(255, 214, 214, 222), 1.0f);
    g.DrawLine(&footSubDiv, 14.0f, static_cast<REAL>(FOOTER_DIV_Y),
               static_cast<REAL>(MAIN_WIN_W - 14), static_cast<REAL>(FOOTER_DIV_Y));

    // Row 2: 动态开关
    const wchar_t* dynLabel = dynamicOn ? (isEnabled ? L"动态已开" : L"动态待机") : L"动态启用";
    SolidBrush dynStandbyBr(Color(255, 0, 108, 224));
    SolidBrush* dynBrush = dynamicOn ? (isEnabled ? &textPrimary : &dynStandbyBr) : &textSecondary;
    g.DrawString(dynLabel, -1, &fontFooter,
                 RectF(16.0f, static_cast<REAL>(FOOTER_DIV_Y), 84.0f, static_cast<REAL>(MAIN_WIN_H - FOOTER_DIV_Y)),
                 &sfLeft, dynBrush);
    DrawAppleSwitch(g,
                    static_cast<REAL>(RC_SWITCH_DYN.left),
                    static_cast<REAL>(RC_SWITCH_DYN.top),
                    static_cast<REAL>(RC_SWITCH_DYN.right - RC_SWITCH_DYN.left),
                    static_cast<REAL>(RC_SWITCH_DYN.bottom - RC_SWITCH_DYN.top),
                    g_app.dynSwitchAnimPos,
                    g_app.hoverSwitchDyn);

    // Subtle outer border for crisp framing
    Pen outerBorder(Color(255, 189, 189, 198), 1.0f);
    g.DrawRectangle(&outerBorder, 0.5f, 0.5f, MAIN_WIN_W - 1.0f, MAIN_WIN_H - 1.0f);

    // Single flicker-free blit to window
    BitBlt(hdcTarget, 0, 0, MAIN_WIN_W, MAIN_WIN_H, g_app.hdcBack, 0, 0, SRCCOPY);
}

// Clear all items from a HMENU
void ClearMenu(HMENU hMenu) {
    while (GetMenuItemCount(hMenu) > 0) {
        DeleteMenu(hMenu, 0, MF_BYPOSITION);
    }
}

void RebuildChannelsMenu() {
    ClearMenu(g_app.hMenuChannels);
    UINT chCount = g_app.audio ? g_app.audio->GetChannelCount() : 0;
    if (chCount == 0) {
        InsertMenuW(g_app.hMenuChannels, 0, MF_BYPOSITION | MF_GRAYED, 0, L"无输出设备");
        return;
    }
    if (chCount > MAX_CHANNELS) chCount = MAX_CHANNELS;
    for (UINT i = 0; i < chCount; ++i) {
        wchar_t label[64] = {};
        swprintf(label, 64, L"声道 %u", i);
        UINT flags = MF_BYPOSITION | (g_app.audio->IsChannelEnabled(i) ? MF_CHECKED : MF_UNCHECKED);
        InsertMenuW(g_app.hMenuChannels, i, flags, 0x74, label);
    }
}

void RebuildDevicesMenu() {
    ClearMenu(g_app.hMenuDevices);
    UINT devCount = g_app.audio ? g_app.audio->GetDeviceCount() : 0;
    bool useDefault = g_app.audio ? g_app.audio->UseDefaultDevice() : true;
    int32_t selIdx = g_app.audio ? g_app.audio->GetSelectedDeviceIndex() : -1;

    UINT pos = 0;
    if (devCount > 0) {
        for (UINT i = 0; i < devCount; ++i) {
            std::wstring name;
            if (g_app.audio->GetDeviceFriendlyName(i, name)) {
                UINT flags = MF_BYPOSITION | ((!useDefault && selIdx == static_cast<int32_t>(i)) ? MF_CHECKED : MF_UNCHECKED);
                InsertMenuW(g_app.hMenuDevices, pos, flags, 0x73, name.c_str());
                pos++;
            }
        }
    } else {
        InsertMenuW(g_app.hMenuDevices, 0, MF_BYPOSITION | MF_GRAYED, 0, L"无输出设备");
        pos = 1;
    }

    UINT defFlags = MF_BYPOSITION | ((useDefault || devCount == 0) ? MF_CHECKED : MF_UNCHECKED);
    InsertMenuW(g_app.hMenuDevices, pos, defFlags, 0, L"默认设备");
}

void CreateTrayMenus() {
    g_app.hMenuMain     = CreatePopupMenu();
    g_app.hMenuSettings = CreatePopupMenu();
    g_app.hMenuChannels = CreatePopupMenu();
    g_app.hMenuDevices  = CreatePopupMenu();
    g_app.hMenuMode     = CreatePopupMenu();

    RebuildChannelsMenu();
    RebuildDevicesMenu();

    FilterMode mode = g_app.audio ? g_app.audio->GetMode() : MODE_PER_CHANNEL;
    InsertMenuW(g_app.hMenuMode, 0, MF_BYPOSITION | (mode == MODE_PER_CHANNEL ? MF_CHECKED : MF_UNCHECKED),
                0x75, LoadResString(IDS_FILTER_PER_CHANNEL).c_str());
    InsertMenuW(g_app.hMenuMode, 1, MF_BYPOSITION | (mode == MODE_MASTER ? MF_CHECKED : MF_UNCHECKED),
                0x76, LoadResString(IDS_FILTER_MASTER).c_str());

    InsertMenuW(g_app.hMenuSettings, 0, MF_BYPOSITION | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_app.hMenuMode), LoadResString(IDS_MENU_FILTER_MODE).c_str());
    InsertMenuW(g_app.hMenuSettings, 1, MF_BYPOSITION | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_app.hMenuChannels), LoadResString(IDS_MENU_CHANNELS).c_str());
    InsertMenuW(g_app.hMenuSettings, 2, MF_BYPOSITION | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_app.hMenuDevices), LoadResString(IDS_MENU_DEVICE).c_str());
    InsertMenuW(g_app.hMenuSettings, 3, MF_BYPOSITION | (g_app.settings.alwaysOnTop ? MF_CHECKED : MF_UNCHECKED),
                0x7b, LoadResString(IDS_MENU_ALWAYSONTOP).c_str());

    InsertMenuW(g_app.hMenuMain, 0, MF_BYPOSITION | MF_POPUP,
                reinterpret_cast<UINT_PTR>(g_app.hMenuSettings), LoadResString(IDS_MENU_SETTINGS).c_str());
    InsertMenuW(g_app.hMenuMain, 1, MF_BYPOSITION, 0x7c, LoadResString(IDS_MENU_ABOUT).c_str());
    InsertMenuW(g_app.hMenuMain, 2, MF_BYPOSITION, 0x72, LoadResString(IDS_MENU_EXIT).c_str());

    MENUINFO mi = {};
    mi.cbSize = sizeof(MENUINFO);
    mi.fMask = MIM_STYLE | MIM_APPLYTOSUBMENUS;
    mi.dwStyle = MNS_NOTIFYBYPOS;
    SetMenuInfo(g_app.hMenuMain, &mi);
}

void SwitchFilterMode(FilterMode newMode) {
    if (!g_app.audio || g_app.audio->GetMode() == newMode) return;
    FilterMode oldMode = g_app.audio->GetMode();

    if (g_app.audio->IsEnabled()) {
        g_app.audio->RestoreSavedVolumes();
        g_app.audio->SaveCurrentVolumes();
    }
    CheckMenuItem(g_app.hMenuMode, static_cast<UINT>(oldMode), MF_BYPOSITION | MF_UNCHECKED);
    g_app.audio->SetMode(newMode);
    CheckMenuItem(g_app.hMenuMode, static_cast<UINT>(newMode), MF_BYPOSITION | MF_CHECKED);
    if (g_app.isVisible) {
        InvalidateRect(g_app.hwndMain, nullptr, FALSE);
    }
    PersistSettings();
}

bool SwitchOutputDeviceByIndex(UINT idx) {
    if (!g_app.audio) return false;
    UINT devCount = g_app.audio->GetDeviceCount();
    if (devCount == 0) return false;

    int32_t oldIdx = g_app.audio->GetSelectedDeviceIndex();
    bool wasDefault = g_app.audio->UseDefaultDevice();
    bool changed = false;

    if (idx == devCount) {
        if (!wasDefault) {
            g_app.audio->SetUseDefaultDevice(true);
            if (g_app.audio->SelectDefaultDevice()) {
                changed = true;
            }
        }
    } else if (idx < devCount) {
        if (static_cast<int32_t>(idx) != oldIdx) {
            if (g_app.audio->SelectDeviceByIndex(idx)) {
                g_app.audio->SetUseDefaultDevice(false);
                changed = true;
            }
        } else if (wasDefault) {
            g_app.audio->SetUseDefaultDevice(false);
            changed = true;
        }
    }

    RebuildDevicesMenu();
    if (changed) {
        RebuildChannelsMenu();
        PersistSettings();
    }
    return changed;
}

void ToggleChannelByIndex(UINT ch) {
    if (!g_app.audio || ch >= MAX_CHANNELS) return;
    bool cur = g_app.audio->IsChannelEnabled(ch);
    g_app.audio->SetChannelEnabled(ch, !cur);
    CheckMenuItem(g_app.hMenuChannels, ch, MF_BYPOSITION | (!cur ? MF_CHECKED : MF_UNCHECKED));
    if (g_app.isVisible) {
        InvalidateRect(g_app.hwndMain, nullptr, FALSE);
    }
    PersistSettings();
}

void ToggleMainPopupWindow(HWND hwnd) {
    if (g_app.settings.alwaysOnTop) {
        if (!g_app.isVisible) {
            g_app.justShown = true;
            SetForegroundWindow(hwnd);
            SetFocus(hwnd);
            ShowWindow(hwnd, SW_SHOW);
            UpdateWindow(hwnd);
            g_app.lastHideTick = 0;
            g_app.isVisible = true;
        }
        return;
    }

    if (g_app.isVisible) {
        ShowWindow(hwnd, SW_HIDE);
        g_app.isVisible = false;
        return;
    }

    if (g_app.justShown) return;
    if (g_app.lastHideTick != 0 && (GetTickCount() - g_app.lastHideTick) <= 200) {
        return;
    }

    g_app.justShown = true;
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    g_app.lastHideTick = 0;
    g_app.isVisible = true;
}

void HideMainPopupOnDeactivate(HWND hwnd) {
    if (g_app.isVisible && !g_app.settings.alwaysOnTop) {
        ShowWindow(hwnd, SW_HIDE);
        g_app.isVisible = false;
        g_app.lastHideTick = GetTickCount();
        g_app.justShown = false;
        g_app.draggingSlider = false;
    }
}

void ShowMainPopupAlwaysVisible() {
    if (!g_app.hwndMain || !IsWindow(g_app.hwndMain)) return;
    if (!g_app.isVisible) {
        SetWindowPos(g_app.hwndMain, HWND_TOPMOST, 0, 0, 0, 0,
                     SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
        g_app.isVisible = true;
        g_app.lastHideTick = 0;
        g_app.justShown = false;
        InvalidateRect(g_app.hwndMain, nullptr, FALSE);
        UpdateWindow(g_app.hwndMain);
    }
}

void ToggleSoundLock() {
    if (!g_app.audio) return;
    if (!g_app.audio->IsEnabled()) {
        g_app.audio->SaveCurrentVolumes();
        g_app.audio->SetEnabled(true);
    } else {
        g_app.audio->SetEnabled(false);
        g_app.audio->RestoreSavedVolumes();
    }
    UpdateTrayIconGraphic();
    UpdateTrayTooltip();
    if (g_app.isVisible) {
        InvalidateRect(g_app.hwndMain, nullptr, FALSE);
    }
}

// Pause limiting when the user manually adjusts Windows system volume WITHOUT
// overwriting their newly chosen volume back to the old saved baseline.
void PauseSoundLockForExternalVolume() {
    if (!g_app.audio || !g_app.audio->IsEnabled()) return;
    g_app.audio->SetEnabled(false);
    UpdateTrayIconGraphic();
    UpdateTrayTooltip();
    if (g_app.isVisible) {
        InvalidateRect(g_app.hwndMain, nullptr, FALSE);
    }
}

constexpr uint32_t ACTIVE_OFF     = 0;
constexpr uint32_t ACTIVE_GLOBAL  = 1;
constexpr uint32_t ACTIVE_DYNAMIC = 2;

void EvaluateGameAutoMode(bool forceSync);

void ApplyRuntimeActiveMode(uint32_t mode) {
    if (!g_app.audio) return;
    if (mode == ACTIVE_DYNAMIC) {
        g_app.dynamicActive = true;
        g_app.lastGameCheckTick = GetTickCount();
        EvaluateGameAutoMode(true);
    } else if (mode == ACTIVE_GLOBAL) {
        g_app.dynamicActive = false;
        g_app.gameDetected = false;
        g_app.activeGameName.clear();
        if (!g_app.audio->IsEnabled()) {
            ToggleSoundLock();
        } else {
            UpdateTrayIconGraphic();
            UpdateTrayTooltip();
            if (g_app.isVisible) InvalidateRect(g_app.hwndMain, nullptr, FALSE);
        }
    } else {
        // ACTIVE_OFF: both Global and Dynamic OFF, restore full volume
        g_app.dynamicActive = false;
        g_app.gameDetected = false;
        g_app.activeGameName.clear();
        if (g_app.audio->IsEnabled()) {
            ToggleSoundLock();
        } else {
            UpdateTrayIconGraphic();
            UpdateTrayTooltip();
            if (g_app.isVisible) InvalidateRect(g_app.hwndMain, nullptr, FALSE);
        }
    }
}

void ToggleGlobalSwitchFromMain() {
    if (!g_app.audio) return;
    const bool globalCurrentlyOn = (!g_app.dynamicActive && g_app.audio->IsEnabled());
    uint32_t nextMode = globalCurrentlyOn ? ACTIVE_OFF : ACTIVE_GLOBAL;
    g_app.settings.activeMode = nextMode;
    g_app.settings.gameAutoMode = (nextMode == ACTIVE_DYNAMIC);
    ApplyRuntimeActiveMode(nextMode);
    SyncSettingsWindowFromApp();
    PersistSettings();
}

void ToggleDynamicSwitchFromMain() {
    if (!g_app.audio) return;
    uint32_t nextMode = g_app.dynamicActive ? ACTIVE_OFF : ACTIVE_DYNAMIC;
    g_app.settings.activeMode = nextMode;
    g_app.settings.gameAutoMode = (nextMode == ACTIVE_DYNAMIC);
    ApplyRuntimeActiveMode(nextMode);
    SyncSettingsWindowFromApp();
    PersistSettings();
}

// ============================================================================
// Dynamic Foreground Process Detection & System Process Discovery Helpers
// ============================================================================
constexpr size_t MAX_GAME_APPS = 12;

std::wstring GetCurrentProcessExeName() {
    wchar_t pathBuf[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, pathBuf, MAX_PATH) > 0) {
        const wchar_t* base = wcsrchr(pathBuf, L'\\');
        return base ? (base + 1) : pathBuf;
    }
    return L"";
}

bool IsProcessExeRunning(const std::wstring& exeName) {
    if (exeName.empty()) return false;
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe = {};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(hSnap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, exeName.c_str()) == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(hSnap, &pe));
    }
    CloseHandle(hSnap);
    return found;
}

std::wstring GetExeNameByPid(DWORD pid) {
    if (pid == 0) return L"";
    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (hProc) {
        wchar_t pathBuf[MAX_PATH] = {};
        DWORD pathLen = MAX_PATH;
        bool ok = (QueryFullProcessImageNameW(hProc, 0, pathBuf, &pathLen) != FALSE);
        CloseHandle(hProc);
        if (ok) {
            const wchar_t* base = wcsrchr(pathBuf, L'\\');
            return base ? (base + 1) : pathBuf;
        }
    }
    // Fallback for elevated / anti-cheat protected foreground processes
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe = {};
        pe.dwSize = sizeof(pe);
        std::wstring res;
        if (Process32FirstW(hSnap, &pe)) {
            do {
                if (pe.th32ProcessID == pid) {
                    res = pe.szExeFile;
                    break;
                }
            } while (Process32NextW(hSnap, &pe));
        }
        CloseHandle(hSnap);
        return res;
    }
    return L"";
}

std::wstring GetForegroundMatchedApp(const std::vector<std::wstring>& apps, bool& isOwnForeground) {
    isOwnForeground = false;
    if (apps.empty()) return L"";

    HWND hFg = GetForegroundWindow();
    if (!hFg) return L"";

    DWORD pid = 0;
    GetWindowThreadProcessId(hFg, &pid);
    if (pid == 0) return L"";

    if (pid == GetCurrentProcessId()) {
        isOwnForeground = true;
        return L"";
    }

    std::wstring fgExe = GetExeNameByPid(pid);
    if (fgExe.empty()) return L"";

    // Handle UWP / ApplicationFrameHost wrapper windows by inspecting child CoreWindow PID
    if (_wcsicmp(fgExe.c_str(), L"ApplicationFrameHost.exe") == 0) {
        struct ChildPidCtx { DWORD hostPid; DWORD childPid; };
        ChildPidCtx ctx = { pid, 0 };
        EnumChildWindows(hFg, [](HWND hChild, LPARAM lp) -> BOOL {
            auto* c = reinterpret_cast<ChildPidCtx*>(lp);
            DWORD cpid = 0;
            GetWindowThreadProcessId(hChild, &cpid);
            if (cpid != 0 && cpid != c->hostPid) {
                c->childPid = cpid;
                return FALSE;
            }
            return TRUE;
        }, reinterpret_cast<LPARAM>(&ctx));
        if (ctx.childPid != 0) {
            std::wstring childExe = GetExeNameByPid(ctx.childPid);
            if (!childExe.empty()) fgExe = childExe;
        }
    }

    for (const auto& app : apps) {
        if (!app.empty() && _wcsicmp(fgExe.c_str(), app.c_str()) == 0) {
            return app;
        }
    }
    return L"";
}

void EvaluateGameAutoMode(bool forceSync) {
    if (!g_app.audio || g_app.uninstalling) return;

    if (!g_app.dynamicActive) {
        if (g_app.gameDetected || !g_app.activeGameName.empty()) {
            g_app.gameDetected = false;
            g_app.activeGameName.clear();
            UpdateTrayTooltip();
            if (g_app.isVisible) InvalidateRect(g_app.hwndMain, nullptr, FALSE);
        }
        return;
    }

    // Dynamic mode with no selected apps: ensure limiter is off in standby
    if (g_app.settings.gameApps.empty()) {
        g_app.gameDetected = false;
        g_app.activeGameName.clear();
        if (forceSync && g_app.audio->IsEnabled()) {
            ToggleSoundLock();
        } else {
            UpdateTrayTooltip();
            if (g_app.isVisible) InvalidateRect(g_app.hwndMain, nullptr, FALSE);
        }
        return;
    }

    // Do not fight the user's 3-second external volume adjustment pause
    if (g_app.reEnableTick > 0 && !forceSync) return;

    bool isOwnFg = false;
    std::wstring matched = GetForegroundMatchedApp(g_app.settings.gameApps, isOwnFg);
    bool wasDetected = g_app.gameDetected;

    // If the user clicked SoundLock's own popup/settings while an associated app was active,
    // keep the active state as long as that associated app is still running.
    if (isOwnFg && wasDetected && !g_app.activeGameName.empty()) {
        if (IsProcessExeRunning(g_app.activeGameName)) {
            if (!forceSync) return;
            matched = g_app.activeGameName;
        }
    }

    bool nowDetected = !matched.empty();
    g_app.gameDetected = nowDetected;
    g_app.activeGameName = matched;

    if (nowDetected && (!wasDetected || forceSync)) {
        if (!g_app.audio->IsEnabled()) {
            ToggleSoundLock();
        } else {
            UpdateTrayTooltip();
            if (g_app.isVisible) InvalidateRect(g_app.hwndMain, nullptr, FALSE);
        }
    } else if (!nowDetected && (wasDetected || forceSync)) {
        if (g_app.audio->IsEnabled()) {
            ToggleSoundLock();
        } else {
            UpdateTrayTooltip();
            if (g_app.isVisible) InvalidateRect(g_app.hwndMain, nullptr, FALSE);
        }
    }
}

struct SystemProcessItem {
    std::wstring exeName;
    std::wstring title;
    bool hasWindow = false;
    int  instanceCount = 1;
};

std::wstring ToLowerW(const std::wstring& s) {
    std::wstring out = s;
    for (wchar_t& ch : out) {
        ch = static_cast<wchar_t>(towlower(ch));
    }
    return out;
}

BOOL CALLBACK EnumWindowTitlesByExeProc(HWND hwnd, LPARAM lParam) {
    auto* titleMap = reinterpret_cast<std::unordered_map<std::wstring, std::wstring>*>(lParam);
    if (!IsWindowVisible(hwnd)) return TRUE;

    int titleLen = GetWindowTextLengthW(hwnd);
    if (titleLen <= 0) return TRUE;

    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (pid == 0 || pid == GetCurrentProcessId()) return TRUE;

    HANDLE hProc = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (!hProc) return TRUE;

    wchar_t pathBuf[MAX_PATH] = {};
    DWORD pathLen = MAX_PATH;
    bool ok = (QueryFullProcessImageNameW(hProc, 0, pathBuf, &pathLen) != FALSE);
    CloseHandle(hProc);
    if (!ok) return TRUE;

    const wchar_t* base = wcsrchr(pathBuf, L'\\');
    const wchar_t* exeName = base ? (base + 1) : pathBuf;
    if (!exeName || !exeName[0]) return TRUE;

    std::wstring key = ToLowerW(exeName);
    if (titleMap->find(key) != titleMap->end()) return TRUE;

    wchar_t titleBuf[128] = {};
    GetWindowTextW(hwnd, titleBuf, 127);
    std::wstring titleStr = titleBuf;
    if (!titleStr.empty()) {
        (*titleMap)[key] = titleStr;
    }
    return TRUE;
}

std::vector<SystemProcessItem> CollectAllSystemProcesses() {
    std::unordered_map<std::wstring, std::wstring> titleMap;
    EnumWindows(EnumWindowTitlesByExeProc, reinterpret_cast<LPARAM>(&titleMap));

    std::vector<SystemProcessItem> list;
    std::unordered_map<std::wstring, size_t> indexMap;

    std::wstring selfExe = GetCurrentProcessExeName();
    HANDLE hSnap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (hSnap != INVALID_HANDLE_VALUE) {
        PROCESSENTRY32W pe = {};
        pe.dwSize = sizeof(pe);
        if (Process32FirstW(hSnap, &pe)) {
            do {
                const wchar_t* exe = pe.szExeFile;
                if (!exe || !exe[0]) continue;
                // Skip self and kernel pseudo-entries without .exe
                if (!selfExe.empty() && _wcsicmp(exe, selfExe.c_str()) == 0) continue;
                std::wstring exeStr = exe;
                std::wstring lower = ToLowerW(exeStr);
                if (lower.size() < 4 || lower.substr(lower.size() - 4) != L".exe") continue;

                auto it = indexMap.find(lower);
                if (it != indexMap.end()) {
                    list[it->second].instanceCount++;
                } else {
                    SystemProcessItem item;
                    item.exeName = exeStr;
                    auto tit = titleMap.find(lower);
                    if (tit != titleMap.end()) {
                        item.title = tit->second;
                        item.hasWindow = true;
                    }
                    indexMap[lower] = list.size();
                    list.push_back(std::move(item));
                }
            } while (Process32NextW(hSnap, &pe));
        }
        CloseHandle(hSnap);
    }

    std::sort(list.begin(), list.end(), [](const SystemProcessItem& a, const SystemProcessItem& b) {
        if (a.hasWindow != b.hasWindow) return a.hasWindow > b.hasWindow;
        return _wcsicmp(a.exeName.c_str(), b.exeName.c_str()) < 0;
    });
    return list;
}

// ============================================================================
// Apple macOS System Settings Window (matches main popup palette & style)
// ============================================================================
constexpr wchar_t  SETTINGS_WIN_CLASS[] = L"SOUNDLOCK_ENHANCED_SETTINGS";
constexpr wchar_t  ALERT_WIN_CLASS[]    = L"SOUNDLOCK_ENHANCED_ALERT";
constexpr wchar_t  POPUP_WIN_CLASS[]    = L"SOUNDLOCK_ENHANCED_POPUP";
constexpr wchar_t  ABOUT_WIN_CLASS[]    = L"SOUNDLOCK_ENHANCED_ABOUT";
constexpr wchar_t  PROCPICK_WIN_CLASS[] = L"SOUNDLOCK_ENHANCED_PROCPICKER";
constexpr wchar_t  GITHUB_REPO_URL[]    = L"https://github.com/Nsyt1/SoundLock";
constexpr UINT_PTR IDT_SETTINGS_ANIM    = 2;
constexpr int      SET_WIN_W            = 400;
constexpr int      SET_HEADER_H         = 44;
constexpr int      SET_FOOTER_H         = 54;
constexpr DWORD    SAVE_TOAST_HOLD_MS   = 1500;
constexpr DWORD    SAVE_TOAST_FADE_MS   = 350;

enum SettingsHit : int {
    SHIT_NONE         = 0,
    SHIT_CLOSE        = 1,
    SHIT_DEV_DROP     = 2,
    SHIT_MODE_DROP    = 3,
    SHIT_MODE_GLOBAL  = 4,
    SHIT_MODE_DYNAMIC = 5,
    SHIT_GAME_PICK    = 6,
    SHIT_GAME_BROWSE  = 7,
    SHIT_OPT_0        = 10,
    SHIT_OPT_1        = 11,
    SHIT_OPT_2        = 12,
    SHIT_UNINSTALL    = 20,
    SHIT_GITHUB_LINK  = 23,
    SHIT_CH_BASE      = 100, // 100..113 for channels 0..13
    SHIT_GAME_BASE    = 200  // 200..211 for game tag × button ONLY
};

struct SettingsLayout {
    int winW = SET_WIN_W;
    int winH = 660;

    RECT rcClose         = {};
    RECT rcCard1         = {};
    RECT rcDevDrop       = {};
    RECT rcModeDrop      = {};
    int  div1Y           = 0;
    int  div2Y           = 0;
    int  chRowTop        = 0;
    std::vector<RECT> rcChannels;

    // Section 2 / Card 2: 启用模式（全局启用 vs 动态启用）
    int  secGameY        = 0;
    RECT rcCardGame      = {};
    RECT rcGlobalRow     = {};
    RECT rcGlobalSw      = {};
    int  globalDivY      = 0;
    RECT rcDynamicRow    = {};
    RECT rcDynamicSw     = {};
    int  gameDivY        = 0;
    RECT rcGamePick      = {};
    RECT rcGameBrowse    = {};
    int  gameTagsTop     = 0;
    std::vector<RECT> rcGameTags;
    std::vector<RECT> rcGameTagDel; // Strictly the right-side "×" delete button

    // Section 3 / Card 3: 常规与行为
    int  secOptY         = 0;
    RECT rcCardOpt       = {};
    RECT rcOptRows[3]    = {};
    RECT rcOptSw[3]      = {};

    int  footerY         = 0;
    RECT rcBtnUninstall  = {};
    RECT rcGithubLink    = {};
};

struct SettingsWinState {
    HDC     hdcBack     = nullptr;
    HBITMAP hBmpBack    = nullptr;
    HBITMAP hBmpBackOld = nullptr;
    int     backW       = 0;
    int     backH       = 0;

    // Draft values (applied only on Save)
    std::vector<std::wstring> deviceNames;
    UINT       draftDeviceIdx    = 0; // deviceNames.size() == "默认设备"
    FilterMode draftMode         = MODE_PER_CHANNEL;
    UINT       draftChannelCount = 0;
    bool       draftChannels[MAX_CHANNELS] = {};
    uint32_t   draftActiveMode   = ACTIVE_OFF; // 0=Off, 1=Global, 2=Dynamic
    std::vector<std::wstring> draftGameApps;
    bool       draftStartup      = false;
    bool       draftAutoEnable   = false;
    bool       draftAlwaysOnTop  = false;

    // Smooth UI animations
    float globalAnim = 0.0f;
    float dynAnim    = 0.0f;
    float optAnim[3] = { 0.0f, 0.0f, 0.0f };

    // Mouse interaction state
    int   hoverHit       = SHIT_NONE;
    int   pressHit       = SHIT_NONE;
    bool  trackingMouse  = false;
    bool  dropMenuOpen   = false;
    bool  modeMenuOpen   = false;
    DWORD savedToastTick = 0;

    SettingsLayout layout;
};

SettingsWinState g_setWin;

SettingsLayout ComputeSettingsLayout(UINT chCount, size_t gameCount) {
    SettingsLayout L;
    L.winW = SET_WIN_W;
    L.rcClose = { SET_WIN_W - 36, 10, SET_WIN_W - 12, 34 };

    const int cardL = 16;
    const int cardR = SET_WIN_W - 16; // 384 (width = 368)
    const int ctrlL = 108;
    const int ctrlR = cardR - 12;     // 372 (width = 264)

    // Card 1: 音频与限幅
    const int card1Top = 70;
    L.rcDevDrop  = { ctrlL, card1Top + 8,  ctrlR, card1Top + 36 };
    L.div1Y      = card1Top + 44;
    L.rcModeDrop = { ctrlL, L.div1Y + 8,   ctrlR, L.div1Y + 36 };
    L.div2Y      = L.div1Y + 44;
    L.chRowTop   = L.div2Y;

    UINT clampedCh = (chCount > MAX_CHANNELS) ? MAX_CHANNELS : chCount;
    int chRowH = 48;
    if (clampedCh == 0) {
        chRowH = 44;
    } else if (clampedCh == 1) {
        chRowH = 50;
        L.rcChannels.push_back({ ctrlL, L.chRowTop + 10, ctrlL + 128, L.chRowTop + 40 });
    } else if (clampedCh == 2) {
        chRowH = 52;
        const int chipW = 128;
        const int chipGap = 8;
        L.rcChannels.push_back({ ctrlL, L.chRowTop + 11, ctrlL + chipW, L.chRowTop + 41 });
        L.rcChannels.push_back({ ctrlL + chipW + chipGap, L.chRowTop + 11, ctrlL + chipW * 2 + chipGap, L.chRowTop + 41 });
    } else {
        const int cols = 3;
        const int chipW = 82;
        const int chipH = 26;
        const int gapX = 9;
        const int gapY = 6;
        int rows = static_cast<int>((clampedCh + cols - 1) / cols);
        chRowH = 10 + rows * chipH + (rows - 1) * gapY + 10;
        for (UINT i = 0; i < clampedCh; ++i) {
            int r = static_cast<int>(i / cols);
            int c = static_cast<int>(i % cols);
            int x = ctrlL + c * (chipW + gapX);
            int y = L.chRowTop + 10 + r * (chipH + gapY);
            L.rcChannels.push_back({ x, y, x + chipW, y + chipH });
        }
    }
    L.rcCard1 = { cardL, card1Top, cardR, L.chRowTop + chRowH };

    // Section 2 + Card 2: 启用模式（全局启用 & 动态启用 互斥双开关）
    L.secGameY = L.rcCard1.bottom + 12;
    int cardGameTop = L.secGameY + 19;
    L.rcGlobalRow  = { cardL, cardGameTop, cardR, cardGameTop + 44 };
    L.rcGlobalSw   = { cardR - 14 - 38, cardGameTop + 11, cardR - 14, cardGameTop + 33 };
    L.globalDivY   = cardGameTop + 44;

    L.rcDynamicRow = { cardL, L.globalDivY, cardR, L.globalDivY + 44 };
    L.rcDynamicSw  = { cardR - 14 - 38, L.globalDivY + 11, cardR - 14, L.globalDivY + 33 };
    L.gameDivY     = L.globalDivY + 44;

    int barTop = L.gameDivY + 10;
    L.rcGamePick   = { ctrlL, barTop, ctrlL + 158, barTop + 26 };
    L.rcGameBrowse = { ctrlL + 166, barTop, ctrlR, barTop + 26 };
    L.gameTagsTop  = barTop + 34;

    size_t shownGames = std::min(gameCount, MAX_GAME_APPS);
    int tagsH = 26;
    if (shownGames > 0) {
        const int cols = 2;
        const int chipW = 168;
        const int chipH = 26;
        const int gapX = 8;
        const int gapY = 6;
        int rows = static_cast<int>((shownGames + cols - 1) / cols);
        tagsH = rows * chipH + (rows - 1) * gapY;
        for (size_t i = 0; i < shownGames; ++i) {
            int r = static_cast<int>(i / cols);
            int c = static_cast<int>(i % cols);
            int x = cardL + 12 + c * (chipW + gapX);
            int y = L.gameTagsTop + r * (chipH + gapY);
            L.rcGameTags.push_back({ x, y, x + chipW, y + chipH });
            L.rcGameTagDel.push_back({ x + chipW - 22, y + 2, x + chipW - 2, y + chipH - 2 });
        }
    }
    L.rcCardGame = { cardL, cardGameTop, cardR, L.gameTagsTop + tagsH + 10 };

    // Section 3 + Card 3: 常规与行为 (Row 0 taller for multi-line startup note)
    L.secOptY = L.rcCardGame.bottom + 12;
    int cardOptTop = L.secOptY + 19;
    const int optRowH[3] = { 62, 42, 42 };
    int curOptY = cardOptTop;
    for (int i = 0; i < 3; ++i) {
        int rh = optRowH[i];
        L.rcOptRows[i] = { cardL, curOptY, cardR, curOptY + rh };
        int swTop = curOptY + (rh - 22) / 2;
        L.rcOptSw[i]   = { cardR - 14 - 38, swTop, cardR - 14, swTop + 22 };
        curOptY += rh;
    }
    L.rcCardOpt = { cardL, cardOptTop, cardR, curOptY };

    // Footer bar
    L.footerY = L.rcCardOpt.bottom + 12;
    L.winH    = L.footerY + SET_FOOTER_H;

    int btnTop = L.footerY + 13;
    int btnBot = btnTop + 28;
    L.rcBtnUninstall = { cardL, btnTop, cardL + 82, btnBot };
    L.rcGithubLink   = { cardL + 94, btnTop, cardL + 206, btnBot };

    return L;
}

void RelayoutSettingsWindow(HWND hwnd) {
    int oldH = g_setWin.layout.winH;
    g_setWin.layout = ComputeSettingsLayout(g_setWin.draftChannelCount, g_setWin.draftGameApps.size());
    if (hwnd && IsWindow(hwnd) && g_setWin.layout.winH != oldH) {
        SetWindowPos(hwnd, nullptr, 0, 0,
                     g_setWin.layout.winW, g_setWin.layout.winH,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    if (hwnd && IsWindow(hwnd)) {
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

void LoadSettingsDraftFromApp(bool snapAnimations) {
    g_setWin.deviceNames.clear();
    UINT devCount = g_app.audio ? g_app.audio->GetDeviceCount() : 0;
    bool useDefault = g_app.audio ? g_app.audio->UseDefaultDevice() : true;
    int32_t selIdx = g_app.audio ? g_app.audio->GetSelectedDeviceIndex() : -1;

    UINT draftSel = devCount;
    for (UINT i = 0; i < devCount; ++i) {
        std::wstring name;
        if (g_app.audio->GetDeviceFriendlyName(i, name)) {
            if (!useDefault && selIdx == static_cast<int32_t>(i)) {
                draftSel = static_cast<UINT>(g_setWin.deviceNames.size());
            }
            g_setWin.deviceNames.push_back(name);
        }
    }
    if (useDefault || g_setWin.deviceNames.empty() || draftSel > g_setWin.deviceNames.size()) {
        draftSel = static_cast<UINT>(g_setWin.deviceNames.size()); // 默认设备
    }
    g_setWin.draftDeviceIdx = draftSel;

    g_setWin.draftMode = g_app.audio ? g_app.audio->GetMode() : MODE_PER_CHANNEL;
    UINT chCount = g_app.audio ? g_app.audio->GetChannelCount() : 0;
    if (chCount > MAX_CHANNELS) chCount = MAX_CHANNELS;
    g_setWin.draftChannelCount = chCount;
    for (UINT i = 0; i < MAX_CHANNELS; ++i) {
        g_setWin.draftChannels[i] = g_app.audio ? g_app.audio->IsChannelEnabled(i) : true;
    }

    g_setWin.draftActiveMode   = g_app.settings.activeMode;
    g_setWin.draftGameApps     = g_app.settings.gameApps;
    g_setWin.draftStartup      = g_app.settings.runAtStartup;
    g_setWin.draftAutoEnable   = g_app.settings.autoEnable;
    g_setWin.draftAlwaysOnTop  = g_app.settings.alwaysOnTop;

    if (snapAnimations) {
        g_setWin.globalAnim = (g_setWin.draftActiveMode == ACTIVE_GLOBAL) ? 1.0f : 0.0f;
        g_setWin.dynAnim    = (g_setWin.draftActiveMode == ACTIVE_DYNAMIC) ? 1.0f : 0.0f;
        g_setWin.optAnim[0] = g_setWin.draftStartup ? 1.0f : 0.0f;
        g_setWin.optAnim[1] = g_setWin.draftAutoEnable ? 1.0f : 0.0f;
        g_setWin.optAnim[2] = g_setWin.draftAlwaysOnTop ? 1.0f : 0.0f;
    }

    g_setWin.layout = ComputeSettingsLayout(g_setWin.draftChannelCount, g_setWin.draftGameApps.size());
}

void SyncSettingsWindowFromApp() {
    if (!g_app.hwndSettings || !IsWindow(g_app.hwndSettings)) return;
    int oldH = g_setWin.layout.winH;
    LoadSettingsDraftFromApp(false);
    if (g_setWin.layout.winH != oldH) {
        SetWindowPos(g_app.hwndSettings, nullptr, 0, 0,
                     g_setWin.layout.winW, g_setWin.layout.winH,
                     SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE);
    }
    InvalidateRect(g_app.hwndSettings, nullptr, FALSE);
}

void AddDraftGameExe(HWND hwnd, const std::wstring& exeName) {
    if (exeName.empty() || g_setWin.draftGameApps.size() >= MAX_GAME_APPS) return;
    for (const auto& existing : g_setWin.draftGameApps) {
        if (_wcsicmp(existing.c_str(), exeName.c_str()) == 0) {
            return;
        }
    }
    g_setWin.draftGameApps.push_back(exeName);
    if (g_setWin.draftActiveMode != ACTIVE_DYNAMIC) {
        g_setWin.draftActiveMode = ACTIVE_DYNAMIC;
    }
    RelayoutSettingsWindow(hwnd);
}

void ApplySettingsDraft();

// ============================================================================
// Apple macOS Styled System Process Picker Window
// ============================================================================
struct AppleProcPickerState {
    static constexpr int WIN_W = 446;
    static constexpr int WIN_H = 486;
    static constexpr int HEADER_H = 44;
    static constexpr int FOOTER_H = 56;
    static constexpr int ROW_H = 32;

    RECT rcClose   = { WIN_W - 36, 10, WIN_W - 12, 34 };
    RECT rcRefresh = { WIN_W - 16 - 78, 54, WIN_W - 16, 80 };
    RECT rcList    = { 16, 90, WIN_W - 16, WIN_H - FOOTER_H - 12 };
    RECT rcSave    = { WIN_W - 16 - 76, WIN_H - FOOTER_H + 14, WIN_W - 16, WIN_H - FOOTER_H + 42 };
    RECT rcCancel  = { WIN_W - 16 - 76 - 8 - 70, WIN_H - FOOTER_H + 14, WIN_W - 16 - 76 - 8, WIN_H - FOOTER_H + 42 };

    std::vector<SystemProcessItem> procs;
    int   selectedIdx     = -1;
    int   hoverIdx        = -1;
    int   scrollY         = 0;
    int   hoverBtn        = 0; // 1=close, 2=refresh, 3=cancel, 4=save, 5=scrollbar
    int   pressBtn        = 0;
    bool  trackingMouse   = false;
    bool  draggingScroll  = false;
    int   scrollDragStartY = 0;
    int   scrollDragStartPos = 0;
    DWORD refreshToastTick = 0;
    bool  done            = false;
    bool  confirmed       = false;
    std::wstring chosenExe;

    int ListViewportH() const { return (rcList.bottom - rcList.top) - 8; }
    int ContentH() const { return static_cast<int>(procs.size()) * ROW_H; }
    int MaxScroll() const { return std::max(0, ContentH() - ListViewportH()); }
    void ClampScroll() {
        int m = MaxScroll();
        if (scrollY < 0) scrollY = 0;
        if (scrollY > m) scrollY = m;
    }
    void EnsureVisible(int idx) {
        if (idx < 0 || idx >= static_cast<int>(procs.size())) return;
        int topY = idx * ROW_H;
        int botY = topY + ROW_H;
        if (topY < scrollY) scrollY = topY;
        else if (botY > scrollY + ListViewportH()) scrollY = botY - ListViewportH();
        ClampScroll();
    }
    RECT ScrollbarTrackRect() const {
        return { rcList.right - 11, rcList.top + 6, rcList.right - 3, rcList.bottom - 6 };
    }
    RECT ScrollbarThumbRect() const {
        RECT tr = ScrollbarTrackRect();
        int th = tr.bottom - tr.top;
        int ch = ContentH();
        int vh = ListViewportH();
        if (ch <= vh || ch <= 0) return { 0, 0, 0, 0 };
        int thumbH = std::max(28, th * vh / ch);
        int maxS = MaxScroll();
        int thumbY = tr.top + (maxS > 0 ? (scrollY * (th - thumbH) / maxS) : 0);
        return { tr.left + 1, thumbY, tr.right - 1, thumbY + thumbH };
    }
    bool IsAlreadyAdded(const std::wstring& exe) const {
        for (const auto& g : g_setWin.draftGameApps) {
            if (_wcsicmp(g.c_str(), exe.c_str()) == 0) return true;
        }
        return false;
    }
    void RefreshList() {
        std::wstring prevSel;
        if (selectedIdx >= 0 && selectedIdx < static_cast<int>(procs.size())) {
            prevSel = procs[selectedIdx].exeName;
        }
        procs = CollectAllSystemProcesses();
        selectedIdx = -1;
        if (!prevSel.empty()) {
            for (size_t i = 0; i < procs.size(); ++i) {
                if (_wcsicmp(procs[i].exeName.c_str(), prevSel.c_str()) == 0) {
                    selectedIdx = static_cast<int>(i);
                    break;
                }
            }
        }
        hoverIdx = -1;
        ClampScroll();
    }
};

int HitTestProcPickerBtn(const AppleProcPickerState* st, int x, int y) {
    if (!st) return 0;
    if (PtInRectXY(st->rcClose, x, y))   return 1;
    if (PtInRectXY(st->rcRefresh, x, y)) return 2;
    if (PtInRectXY(st->rcCancel, x, y))  return 3;
    if (PtInRectXY(st->rcSave, x, y) && st->selectedIdx >= 0) return 4;
    if (st->MaxScroll() > 0 && PtInRectXY(st->ScrollbarTrackRect(), x, y)) return 5;
    return 0;
}

int HitTestProcPickerRow(const AppleProcPickerState* st, int x, int y) {
    if (!st) return -1;
    int listRight = (st->MaxScroll() > 0) ? (st->rcList.right - 12) : (st->rcList.right - 4);
    if (x < st->rcList.left + 4 || x >= listRight ||
        y < st->rcList.top + 4 || y >= st->rcList.bottom - 4) {
        return -1;
    }
    int relY = (y - (st->rcList.top + 4)) + st->scrollY;
    int idx = relY / AppleProcPickerState::ROW_H;
    if (idx >= 0 && idx < static_cast<int>(st->procs.size())) return idx;
    return -1;
}

void RenderAppleProcPickerWindow(HDC hdcTarget, const AppleProcPickerState& st) {
    const int W = AppleProcPickerState::WIN_W;
    const int H = AppleProcPickerState::WIN_H;
    const int headerH = AppleProcPickerState::HEADER_H;
    const int footerH = AppleProcPickerState::FOOTER_H;
    const int footerY = H - footerH;

    HDC hdcMem = CreateCompatibleDC(hdcTarget);
    HBITMAP hBmp = CreateCompatibleBitmap(hdcTarget, W, H);
    HBITMAP hOld = static_cast<HBITMAP>(SelectObject(hdcMem, hBmp));

    Graphics g(hdcMem);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);

    SolidBrush bgBody(Color(255, 226, 226, 232));
    SolidBrush bgBar(Color(255, 235, 235, 240));
    SolidBrush bgCard(Color(255, 244, 244, 248));
    Pen barDivider(Color(255, 206, 206, 214), 1.0f);
    Pen cardBorder(Color(255, 196, 196, 206), 1.0f);

    g.FillRectangle(&bgBody, 0, 0, W, H);
    g.FillRectangle(&bgBar, 0, 0, W, headerH);
    g.FillRectangle(&bgBar, 0, footerY, W, footerH);
    g.DrawLine(&barDivider, 0.0f, static_cast<REAL>(headerH), static_cast<REAL>(W), static_cast<REAL>(headerH));
    g.DrawLine(&barDivider, 0.0f, static_cast<REAL>(footerY), static_cast<REAL>(W), static_cast<REAL>(footerY));

    FontFamily fontFam(L"Microsoft YaHei UI");
    Font fontTitle(&fontFam, 13.0f, FontStyleBold, UnitPixel);
    Font fontSub(&fontFam, 11.0f, FontStyleRegular, UnitPixel);
    Font fontSubBold(&fontFam, 11.0f, FontStyleBold, UnitPixel);
    Font fontRow(&fontFam, 12.0f, FontStyleRegular, UnitPixel);
    Font fontRowBold(&fontFam, 12.0f, FontStyleBold, UnitPixel);
    Font fontBadge(&fontFam, 10.0f, FontStyleBold, UnitPixel);
    Font fontBtn(&fontFam, 11.5f, FontStyleRegular, UnitPixel);
    Font fontBtnBold(&fontFam, 11.5f, FontStyleBold, UnitPixel);

    SolidBrush textPrimary(Color(255, 28, 28, 30));
    SolidBrush textSecondary(Color(255, 84, 84, 94));
    SolidBrush textMuted(Color(255, 116, 116, 128));
    SolidBrush whiteBr(Color(255, 255, 255, 255));
    SolidBrush accentBlue(Color(255, 0, 122, 255));

    StringFormat sfLeft;
    sfLeft.SetAlignment(StringAlignmentNear);
    sfLeft.SetLineAlignment(StringAlignmentCenter);
    sfLeft.SetFormatFlags(StringFormatFlagsNoWrap);
    sfLeft.SetTrimming(StringTrimmingEllipsisCharacter);

    StringFormat sfCenter;
    sfCenter.SetAlignment(StringAlignmentCenter);
    sfCenter.SetLineAlignment(StringAlignmentCenter);

    // Header bar: Apple list glyph + title + close button
    {
        GraphicsPath iconBg;
        AddRoundedRectPath(iconBg, 16.0f, 12.0f, 20.0f, 20.0f, 5.5f);
        g.FillPath(&accentBlue, &iconBg);
        Pen listPen(Color(255, 255, 255, 255), 1.5f);
        listPen.SetStartCap(LineCapRound);
        listPen.SetEndCap(LineCapRound);
        g.DrawLine(&listPen, 20.5f, 17.5f, 31.5f, 17.5f);
        g.DrawLine(&listPen, 20.5f, 22.0f, 31.5f, 22.0f);
        g.DrawLine(&listPen, 20.5f, 26.5f, 28.5f, 26.5f);

        g.DrawString(L"从运行程序中选择", -1, &fontTitle,
                     RectF(44.0f, 0.0f, static_cast<REAL>(W - 84), static_cast<REAL>(headerH)),
                     &sfLeft, &textPrimary);

        REAL cx = static_cast<REAL>(st.rcClose.left);
        REAL cy = static_cast<REAL>(st.rcClose.top);
        if (st.pressBtn == 1) {
            SolidBrush br(Color(255, 200, 200, 210));
            g.FillEllipse(&br, cx, cy, 24.0f, 24.0f);
        } else if (st.hoverBtn == 1) {
            SolidBrush br(Color(255, 214, 214, 224));
            g.FillEllipse(&br, cx, cy, 24.0f, 24.0f);
        }
        Pen xPen(st.hoverBtn == 1 ? Color(255, 28, 28, 30) : Color(255, 96, 96, 106), 1.6f);
        xPen.SetStartCap(LineCapRound);
        xPen.SetEndCap(LineCapRound);
        g.DrawLine(&xPen, cx + 8.0f, cy + 8.0f, cx + 16.0f, cy + 16.0f);
        g.DrawLine(&xPen, cx + 16.0f, cy + 8.0f, cx + 8.0f, cy + 16.0f);
    }

    // Toolbar row: process count / hint + Refresh button
    {
        wchar_t infoBuf[128] = {};
        bool showRefreshed = (st.refreshToastTick != 0 && (GetTickCount() - st.refreshToastTick) < 1200);
        if (showRefreshed) {
            swprintf_s(infoBuf, L"✓ 已刷新，共 %u 个系统进程", static_cast<unsigned>(st.procs.size()));
            SolidBrush greenBr(Color(255, 36, 152, 66));
            g.DrawString(infoBuf, -1, &fontSubBold, RectF(18.0f, 54.0f, 320.0f, 26.0f), &sfLeft, &greenBr);
        } else {
            swprintf_s(infoBuf, L"共 %u 个系统进程 · 单击选择或双击直接保存", static_cast<unsigned>(st.procs.size()));
            g.DrawString(infoBuf, -1, &fontSub, RectF(18.0f, 54.0f, 326.0f, 26.0f), &sfLeft, &textSecondary);
        }

        // Apple Refresh button
        const RECT& rr = st.rcRefresh;
        REAL rx = static_cast<REAL>(rr.left);
        REAL ry = static_cast<REAL>(rr.top);
        REAL rw = static_cast<REAL>(rr.right - rr.left);
        REAL rh = static_cast<REAL>(rr.bottom - rr.top);
        Color fill = (st.pressBtn == 2) ? Color(255, 200, 200, 212)
                   : (st.hoverBtn == 2) ? Color(255, 214, 214, 226)
                   : Color(255, 236, 236, 242);
        GraphicsPath rp;
        AddRoundedRectPath(rp, rx, ry, rw, rh, 6.5f);
        SolidBrush rbr(fill);
        Pen rpen(Color(255, 186, 186, 198), 1.0f);
        g.FillPath(&rbr, &rp);
        g.DrawPath(&rpen, &rp);

        // Refresh circular arrow icon
        Pen arcPen(Color(255, 0, 110, 235), 1.55f);
        arcPen.SetStartCap(LineCapRound);
        arcPen.SetEndCap(LineCapRound);
        g.DrawArc(&arcPen, rx + 13.0f, ry + 7.5f, 11.0f, 11.0f, 35.0f, 285.0f);
        PointF arrow[3] = {
            PointF(rx + 21.8f, ry + 6.4f),
            PointF(rx + 24.4f, ry + 9.2f),
            PointF(rx + 20.8f, ry + 10.6f)
        };
        g.DrawLines(&arcPen, arrow, 3);

        SolidBrush blueTxt(Color(255, 0, 102, 224));
        g.DrawString(L"刷新", -1, &fontSubBold, RectF(rx + 27.0f, ry, rw - 30.0f, rh), &sfCenter, &blueTxt);
    }

    // Main scrollable process list card
    {
        REAL lx = static_cast<REAL>(st.rcList.left);
        REAL ly = static_cast<REAL>(st.rcList.top);
        REAL lw = static_cast<REAL>(st.rcList.right - st.rcList.left);
        REAL lh = static_cast<REAL>(st.rcList.bottom - st.rcList.top);

        GraphicsPath lp;
        AddRoundedRectPath(lp, lx, ly, lw, lh, 10.0f);
        g.FillPath(&bgCard, &lp);
        g.DrawPath(&cardBorder, &lp);

        bool hasScroll = (st.MaxScroll() > 0);
        REAL rowRightPad = hasScroll ? 14.0f : 6.0f;

        g.SetClip(RectF(lx + 1.0f, ly + 4.0f, lw - 2.0f, lh - 8.0f));
        if (st.procs.empty()) {
            g.DrawString(L"未获取到运行中的进程，请点击「刷新」重试", -1, &fontRow,
                         RectF(lx, ly, lw, lh), &sfCenter, &textMuted);
        } else {
            int firstIdx = std::max(0, st.scrollY / AppleProcPickerState::ROW_H);
            int lastIdx = std::min(static_cast<int>(st.procs.size()) - 1,
                                   (st.scrollY + st.ListViewportH()) / AppleProcPickerState::ROW_H + 1);
            for (int i = firstIdx; i <= lastIdx; ++i) {
                const auto& p = st.procs[i];
                REAL ry = ly + 4.0f + static_cast<REAL>(i * AppleProcPickerState::ROW_H - st.scrollY);
                REAL rh = static_cast<REAL>(AppleProcPickerState::ROW_H);
                bool selected = (i == st.selectedIdx);
                bool hovered = (i == st.hoverIdx && !selected);
                bool already = st.IsAlreadyAdded(p.exeName);

                if (selected) {
                    GraphicsPath sp;
                    AddRoundedRectPath(sp, lx + 6.0f, ry + 1.5f, lw - 6.0f - rowRightPad, rh - 3.0f, 6.5f);
                    g.FillPath(&accentBlue, &sp);
                } else if (hovered) {
                    GraphicsPath hp;
                    AddRoundedRectPath(hp, lx + 6.0f, ry + 1.5f, lw - 6.0f - rowRightPad, rh - 3.0f, 6.5f);
                    SolidBrush hbr(Color(255, 228, 228, 238));
                    g.FillPath(&hbr, &hp);
                }

                // Subtle divider between unselected rows
                if (!selected && i < static_cast<int>(st.procs.size()) - 1 && (i + 1) != st.selectedIdx) {
                    Pen rdiv(Color(255, 226, 226, 234), 1.0f);
                    g.DrawLine(&rdiv, lx + 26.0f, ry + rh, lx + lw - rowRightPad - 6.0f, ry + rh);
                }

                // Dot indicator: blue for foreground windowed apps, muted slate for background processes
                Color dotCol = selected ? Color(255, 255, 255, 255)
                             : (p.hasWindow ? Color(255, 0, 122, 255) : Color(255, 162, 162, 174));
                SolidBrush dotBr(dotCol);
                g.FillEllipse(&dotBr, lx + 14.0f, ry + (rh - 6.0f) * 0.5f, 6.0f, 6.0f);

                // Optional right-side "已添加" badge
                REAL rightEdge = lx + lw - rowRightPad - 8.0f;
                if (already) {
                    REAL bw = 44.0f, bh = 18.0f;
                    REAL bx = rightEdge - bw;
                    REAL by = ry + (rh - bh) * 0.5f;
                    GraphicsPath bp;
                    AddRoundedRectPath(bp, bx, by, bw, bh, 5.0f);
                    SolidBrush bFill(selected ? Color(70, 255, 255, 255) : Color(255, 220, 244, 226));
                    g.FillPath(&bFill, &bp);
                    SolidBrush bTxt(selected ? Color(255, 255, 255, 255) : Color(255, 34, 148, 64));
                    g.DrawString(L"已添加", -1, &fontBadge, RectF(bx, by, bw, bh), &sfCenter, &bTxt);
                    rightEdge = bx - 8.0f;
                }

                // Process exe name + optional window title or instance count
                std::wstring primaryTxt = p.exeName;
                if (p.instanceCount > 1) {
                    primaryTxt += L" (" + std::to_wstring(p.instanceCount) + L")";
                }

                REAL textX = lx + 26.0f;
                REAL availW = std::max(40.0f, rightEdge - textX);
                SolidBrush* mainBrush = selected ? &whiteBr : &textPrimary;
                Font* mainFont = (p.hasWindow || selected) ? &fontRowBold : &fontRow;

                if (p.hasWindow && !p.title.empty()) {
                    REAL exeW = std::min(168.0f, availW * 0.52f);
                    g.DrawString(primaryTxt.c_str(), -1, mainFont, RectF(textX, ry, exeW, rh), &sfLeft, mainBrush);
                    SolidBrush subBr(selected ? Color(220, 240, 248, 255) : Color(255, 112, 112, 124));
                    g.DrawString(p.title.c_str(), -1, &fontSub,
                                 RectF(textX + exeW + 6.0f, ry, std::max(10.0f, availW - exeW - 6.0f), rh),
                                 &sfLeft, &subBr);
                } else {
                    g.DrawString(primaryTxt.c_str(), -1, mainFont, RectF(textX, ry, availW, rh), &sfLeft, mainBrush);
                }
            }
        }
        g.ResetClip();

        // Slim Apple scrollbar
        if (hasScroll) {
            RECT thumb = st.ScrollbarThumbRect();
            GraphicsPath tp;
            AddRoundedRectPath(tp,
                               static_cast<REAL>(thumb.left),
                               static_cast<REAL>(thumb.top),
                               static_cast<REAL>(thumb.right - thumb.left),
                               static_cast<REAL>(thumb.bottom - thumb.top),
                               3.0f);
            SolidBrush sbr((st.draggingScroll || st.hoverBtn == 5)
                           ? Color(220, 126, 126, 140)
                           : Color(170, 158, 158, 172));
            g.FillPath(&sbr, &tp);
        }
    }

    // Footer: selected process hint + Cancel & Save buttons
    {
        if (st.selectedIdx >= 0 && st.selectedIdx < static_cast<int>(st.procs.size())) {
            std::wstring selTxt = L"已选：" + st.procs[st.selectedIdx].exeName;
            g.DrawString(selTxt.c_str(), -1, &fontSubBold,
                         RectF(18.0f, static_cast<REAL>(footerY), static_cast<REAL>(st.rcCancel.left - 28), static_cast<REAL>(footerH)),
                         &sfLeft, &textPrimary);
        } else {
            g.DrawString(L"请点击选择一个进程，或双击直接保存", -1, &fontSub,
                         RectF(18.0f, static_cast<REAL>(footerY), static_cast<REAL>(st.rcCancel.left - 28), static_cast<REAL>(footerH)),
                         &sfLeft, &textMuted);
        }

        auto drawBtn = [&](const RECT& rc, const wchar_t* txt, Color fill, Color brd, Color txtCol, bool bold) {
            REAL bx = static_cast<REAL>(rc.left);
            REAL by = static_cast<REAL>(rc.top);
            REAL bw = static_cast<REAL>(rc.right - rc.left);
            REAL bh = static_cast<REAL>(rc.bottom - rc.top);
            GraphicsPath p;
            AddRoundedRectPath(p, bx, by, bw, bh, 7.0f);
            SolidBrush br(fill);
            g.FillPath(&br, &p);
            if (brd.GetAlpha() > 0) {
                Pen pen(brd, 1.0f);
                g.DrawPath(&pen, &p);
            }
            SolidBrush tb(txtCol);
            g.DrawString(txt, -1, bold ? &fontBtnBold : &fontBtn, RectF(bx, by, bw, bh), &sfCenter, &tb);
        };

        // Cancel button
        {
            Color fill = (st.pressBtn == 3) ? Color(255, 198, 198, 208)
                       : (st.hoverBtn == 3) ? Color(255, 210, 210, 220)
                       : Color(255, 220, 220, 228);
            drawBtn(st.rcCancel, L"取消", fill, Color(255, 194, 194, 204), Color(255, 28, 28, 30), false);
        }

        // Save button
        {
            bool canSave = (st.selectedIdx >= 0 && st.selectedIdx < static_cast<int>(st.procs.size()));
            if (canSave) {
                Color fill = (st.pressBtn == 4) ? Color(255, 0, 92, 204)
                           : (st.hoverBtn == 4) ? Color(255, 14, 132, 255)
                           : Color(255, 0, 122, 255);
                drawBtn(st.rcSave, L"保存", fill, Color(0, 0, 0, 0), Color(255, 255, 255, 255), true);
            } else {
                drawBtn(st.rcSave, L"保存", Color(255, 178, 206, 240), Color(0, 0, 0, 0), Color(230, 255, 255, 255), true);
            }
        }
    }

    Pen outerBorder(Color(255, 189, 189, 198), 1.0f);
    g.DrawRectangle(&outerBorder, 0.5f, 0.5f, W - 1.0f, H - 1.0f);

    BitBlt(hdcTarget, 0, 0, W, H, hdcMem, 0, 0, SRCCOPY);
    SelectObject(hdcMem, hOld);
    DeleteObject(hBmp);
    DeleteDC(hdcMem);
}

LRESULT CALLBACK AppleProcPickerWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<AppleProcPickerState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_NCCREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    case WM_CREATE:
        ApplyAppleWindowCorners(hwnd, true);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdc = BeginPaint(hwnd, &ps);
        if (st) RenderAppleProcPickerWindow(hdc, *st);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE:
        if (st) {
            if (!st->trackingMouse) {
                TRACKMOUSEEVENT tme = {};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                st->trackingMouse = true;
            }
            int mx = static_cast<short>(LOWORD(lParam));
            int my = static_cast<short>(HIWORD(lParam));
            if (st->draggingScroll) {
                RECT tr = st->ScrollbarTrackRect();
                RECT th = st->ScrollbarThumbRect();
                int trackRange = (tr.bottom - tr.top) - (th.bottom - th.top);
                if (trackRange > 0) {
                    int dy = my - st->scrollDragStartY;
                    st->scrollY = st->scrollDragStartPos + dy * st->MaxScroll() / trackRange;
                    st->ClampScroll();
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
            int btn = HitTestProcPickerBtn(st, mx, my);
            int row = (btn == 0) ? HitTestProcPickerRow(st, mx, my) : -1;
            if (btn != st->hoverBtn || row != st->hoverIdx) {
                st->hoverBtn = btn;
                st->hoverIdx = row;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;

    case WM_MOUSELEAVE:
        if (st && !st->draggingScroll) {
            st->trackingMouse = false;
            st->hoverBtn = 0;
            st->hoverIdx = -1;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_SETCURSOR:
        if (st && LOWORD(lParam) == HTCLIENT) {
            POINT pt = {};
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            if (HitTestProcPickerBtn(st, pt.x, pt.y) != 0 || HitTestProcPickerRow(st, pt.x, pt.y) >= 0) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_MOUSEWHEEL:
        if (st && st->MaxScroll() > 0) {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            st->scrollY -= (delta / WHEEL_DELTA) * (AppleProcPickerState::ROW_H * 3);
            st->ClampScroll();
            POINT pt = {};
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            st->hoverIdx = HitTestProcPickerRow(st, pt.x, pt.y);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_LBUTTONDOWN:
        if (st) {
            SetFocus(hwnd);
            int mx = static_cast<short>(LOWORD(lParam));
            int my = static_cast<short>(HIWORD(lParam));
            int btn = HitTestProcPickerBtn(st, mx, my);
            if (btn == 0 && my < AppleProcPickerState::HEADER_H) {
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                return 0;
            }
            if (btn == 5) {
                RECT thumb = st->ScrollbarThumbRect();
                if (PtInRectXY(thumb, mx, my)) {
                    st->draggingScroll = true;
                    st->scrollDragStartY = my;
                    st->scrollDragStartPos = st->scrollY;
                    SetCapture(hwnd);
                } else {
                    RECT tr = st->ScrollbarTrackRect();
                    int thumbH = thumb.bottom - thumb.top;
                    int trackRange = (tr.bottom - tr.top) - thumbH;
                    if (trackRange > 0) {
                        int target = (my - tr.top - thumbH / 2) * st->MaxScroll() / trackRange;
                        st->scrollY = target;
                        st->ClampScroll();
                    }
                }
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (btn != 0) {
                st->pressBtn = btn;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            int row = HitTestProcPickerRow(st, mx, my);
            if (row >= 0) {
                st->selectedIdx = row;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;

    case WM_LBUTTONDBLCLK:
        if (st) {
            int mx = static_cast<short>(LOWORD(lParam));
            int my = static_cast<short>(HIWORD(lParam));
            int row = HitTestProcPickerRow(st, mx, my);
            if (row >= 0 && row < static_cast<int>(st->procs.size())) {
                st->selectedIdx = row;
                st->chosenExe = st->procs[row].exeName;
                st->confirmed = true;
                st->done = true;
                DestroyWindow(hwnd);
            }
        }
        return 0;

    case WM_LBUTTONUP:
        if (st) {
            if (st->draggingScroll) {
                st->draggingScroll = false;
                if (GetCapture() == hwnd) ReleaseCapture();
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            int mx = static_cast<short>(LOWORD(lParam));
            int my = static_cast<short>(HIWORD(lParam));
            int pressed = st->pressBtn;
            st->pressBtn = 0;
            if (GetCapture() == hwnd) ReleaseCapture();

            int btn = HitTestProcPickerBtn(st, mx, my);
            if (pressed != 0 && pressed == btn) {
                if (btn == 1 || btn == 3) {
                    st->confirmed = false;
                    st->done = true;
                    DestroyWindow(hwnd);
                    return 0;
                } else if (btn == 2) {
                    st->RefreshList();
                    st->refreshToastTick = GetTickCount();
                    SetTimer(hwnd, 99, 1250, nullptr);
                    InvalidateRect(hwnd, nullptr, FALSE);
                    return 0;
                } else if (btn == 4 && st->selectedIdx >= 0 && st->selectedIdx < static_cast<int>(st->procs.size())) {
                    st->chosenExe = st->procs[st->selectedIdx].exeName;
                    st->confirmed = true;
                    st->done = true;
                    DestroyWindow(hwnd);
                    return 0;
                }
            }
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_TIMER:
        if (wParam == 99) {
            KillTimer(hwnd, 99);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_KEYDOWN:
        if (st) {
            if (wParam == VK_ESCAPE) {
                st->confirmed = false;
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            } else if (wParam == VK_RETURN) {
                if (st->selectedIdx >= 0 && st->selectedIdx < static_cast<int>(st->procs.size())) {
                    st->chosenExe = st->procs[st->selectedIdx].exeName;
                    st->confirmed = true;
                    st->done = true;
                    DestroyWindow(hwnd);
                }
                return 0;
            } else if (wParam == VK_F5) {
                st->RefreshList();
                st->refreshToastTick = GetTickCount();
                SetTimer(hwnd, 99, 1250, nullptr);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            } else if (!st->procs.empty()) {
                int n = static_cast<int>(st->procs.size());
                int cur = st->selectedIdx;
                if (wParam == VK_DOWN) {
                    st->selectedIdx = (cur < 0) ? 0 : std::min(n - 1, cur + 1);
                    st->EnsureVisible(st->selectedIdx);
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else if (wParam == VK_UP) {
                    st->selectedIdx = (cur < 0) ? 0 : std::max(0, cur - 1);
                    st->EnsureVisible(st->selectedIdx);
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else if (wParam == VK_NEXT) {
                    st->selectedIdx = (cur < 0) ? 0 : std::min(n - 1, cur + 8);
                    st->EnsureVisible(st->selectedIdx);
                    InvalidateRect(hwnd, nullptr, FALSE);
                } else if (wParam == VK_PRIOR) {
                    st->selectedIdx = (cur < 0) ? 0 : std::max(0, cur - 8);
                    st->EnsureVisible(st->selectedIdx);
                    InvalidateRect(hwnd, nullptr, FALSE);
                }
                return 0;
            }
        }
        return 0;

    case WM_CLOSE:
        if (st) {
            st->confirmed = false;
            st->done = true;
        }
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        KillTimer(hwnd, 99);
        if (st) st->done = true;
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

void ShowRunningAppsPickerMenu(HWND hwndOwner) {
    AppleProcPickerState st;
    st.RefreshList();

    const int w = AppleProcPickerState::WIN_W;
    const int h = AppleProcPickerState::WIN_H;

    RECT ref = {};
    if (hwndOwner && IsWindow(hwndOwner)) {
        GetWindowRect(hwndOwner, &ref);
    } else if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &ref, 0)) {
        GetWindowRect(GetDesktopWindow(), &ref);
    }
    int x = ref.left + ((ref.right - ref.left) - w) / 2;
    int y = ref.top + ((ref.bottom - ref.top) - h) / 2;

    RECT work = {};
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        if (x < work.left + 8) x = work.left + 8;
        if (y < work.top + 8) y = work.top + 8;
        if (x + w > work.right - 8) x = work.right - w - 8;
        if (y + h > work.bottom - 8) y = work.bottom - h - 8;
    }

    if (hwndOwner && IsWindow(hwndOwner)) {
        EnableWindow(hwndOwner, FALSE);
    }

    HWND hPicker = CreateWindowExW(
        WS_EX_DLGMODALFRAME,
        PROCPICK_WIN_CLASS,
        L"从运行程序中选择",
        WS_POPUP | WS_SYSMENU | WS_CLIPCHILDREN,
        x, y, w, h,
        hwndOwner, nullptr, g_app.hInst, &st);

    if (hPicker) {
        ShowWindow(hPicker, SW_SHOW);
        UpdateWindow(hPicker);
        SetForegroundWindow(hPicker);
        SetFocus(hPicker);

        MSG msg = {};
        while (!st.done && IsWindow(hPicker)) {
            BOOL ret = GetMessageW(&msg, nullptr, 0, 0);
            if (ret <= 0) {
                if (ret == 0) PostQuitMessage(static_cast<int>(msg.wParam));
                break;
            }
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        if (IsWindow(hPicker)) DestroyWindow(hPicker);
    }

    if (hwndOwner && IsWindow(hwndOwner)) {
        EnableWindow(hwndOwner, TRUE);
        SetForegroundWindow(hwndOwner);
        SetFocus(hwndOwner);
    }

    if (st.confirmed && !st.chosenExe.empty()) {
        AddDraftGameExe(hwndOwner, st.chosenExe);
        g_setWin.draftActiveMode = ACTIVE_DYNAMIC;
        ApplySettingsDraft();
        g_setWin.savedToastTick = GetTickCount();
        RelayoutSettingsWindow(hwndOwner);
    }
}

void BrowseGameExeFile(HWND hwnd) {
    wchar_t fileBuf[MAX_PATH] = {};
    OPENFILENAMEW ofn = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = hwnd;
    ofn.lpstrFilter = L"应用程序 (*.exe)\0*.exe\0所有文件 (*.*)\0*.*\0";
    ofn.lpstrFile   = fileBuf;
    ofn.nMaxFile    = MAX_PATH;
    ofn.lpstrTitle  = L"选择要关联的程序 (.exe)";
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR;

    if (GetOpenFileNameW(&ofn)) {
        const wchar_t* base = wcsrchr(fileBuf, L'\\');
        const wchar_t* exeName = base ? (base + 1) : fileBuf;
        if (exeName && exeName[0]) {
            AddDraftGameExe(hwnd, exeName);
            ApplySettingsDraft();
            SyncSettingsWindowFromApp();
            g_setWin.savedToastTick = GetTickCount();
            RelayoutSettingsWindow(hwnd);
        }
    }
}

void ApplySettingsDraft() {
    if (g_setWin.draftStartup != g_app.settings.runAtStartup) {
        if (SettingsStore::SetRunAtStartup(g_setWin.draftStartup)) {
            g_app.settings.runAtStartup = g_setWin.draftStartup;
        }
    }

    g_app.settings.autoEnable   = g_setWin.draftAutoEnable;
    g_app.settings.activeMode   = g_setWin.draftActiveMode;
    g_app.settings.gameAutoMode = (g_setWin.draftActiveMode == ACTIVE_DYNAMIC);
    g_app.settings.gameApps     = g_setWin.draftGameApps;

    if (g_setWin.draftAlwaysOnTop != g_app.settings.alwaysOnTop) {
        g_app.settings.alwaysOnTop = g_setWin.draftAlwaysOnTop;
        CheckMenuItem(g_app.hMenuSettings, 3,
                      MF_BYPOSITION | (g_app.settings.alwaysOnTop ? MF_CHECKED : MF_UNCHECKED));
        if (g_app.settings.alwaysOnTop) {
            ShowMainPopupAlwaysVisible();
        }
    }

    if (g_app.audio) {
        SwitchFilterMode(g_setWin.draftMode);

        UINT curDevSelection = g_app.audio->UseDefaultDevice()
            ? g_app.audio->GetDeviceCount()
            : static_cast<UINT>(g_app.audio->GetSelectedDeviceIndex());
        bool devSwitched = false;
        if (g_setWin.draftDeviceIdx != curDevSelection) {
            SwitchOutputDeviceByIndex(g_setWin.draftDeviceIdx);
            devSwitched = true;
        }

        if (!devSwitched) {
            UINT chCount = std::min(g_setWin.draftChannelCount, g_app.audio->GetChannelCount());
            if (chCount > MAX_CHANNELS) chCount = MAX_CHANNELS;
            for (UINT i = 0; i < chCount; ++i) {
                if (g_setWin.draftChannels[i] != g_app.audio->IsChannelEnabled(i)) {
                    g_app.audio->SetChannelEnabled(i, g_setWin.draftChannels[i]);
                    CheckMenuItem(g_app.hMenuChannels, i,
                                  MF_BYPOSITION | (g_setWin.draftChannels[i] ? MF_CHECKED : MF_UNCHECKED));
                }
            }
        }
    }

    // Apply unified 3-state runtime mode (0=Off, 1=Global, 2=Dynamic)
    ApplyRuntimeActiveMode(g_app.settings.activeMode);
    UpdateTrayTooltip();

    if (g_app.isVisible) {
        InvalidateRect(g_app.hwndMain, nullptr, FALSE);
    }
    PersistSettings();
}

void CommitSettingsChange(HWND hwnd) {
    ApplySettingsDraft();
    SyncSettingsWindowFromApp();
    g_setWin.savedToastTick = GetTickCount();
    if (hwnd && IsWindow(hwnd)) {
        InvalidateRect(hwnd, nullptr, FALSE);
    }
}

int HitTestSettings(int x, int y) {
    const auto& L = g_setWin.layout;
    if (PtInRectXY(L.rcClose, x, y))        return SHIT_CLOSE;
    if (PtInRectXY(L.rcDevDrop, x, y))      return SHIT_DEV_DROP;
    if (PtInRectXY(L.rcModeDrop, x, y))     return SHIT_MODE_DROP;
    for (size_t i = 0; i < L.rcChannels.size(); ++i) {
        if (PtInRectXY(L.rcChannels[i], x, y)) {
            return SHIT_CH_BASE + static_cast<int>(i);
        }
    }
    if (PtInRectXY(L.rcGlobalRow, x, y))    return SHIT_MODE_GLOBAL;
    if (PtInRectXY(L.rcDynamicRow, x, y))   return SHIT_MODE_DYNAMIC;
    if (PtInRectXY(L.rcGamePick, x, y))     return SHIT_GAME_PICK;
    if (PtInRectXY(L.rcGameBrowse, x, y))   return SHIT_GAME_BROWSE;
    // ONLY the right-side "×" button deletes a saved program chip
    for (size_t i = 0; i < L.rcGameTagDel.size(); ++i) {
        if (PtInRectXY(L.rcGameTagDel[i], x, y)) {
            return SHIT_GAME_BASE + static_cast<int>(i);
        }
    }
    for (int i = 0; i < 3; ++i) {
        if (PtInRectXY(L.rcOptRows[i], x, y)) {
            return SHIT_OPT_0 + i;
        }
    }
    if (PtInRectXY(L.rcBtnUninstall, x, y)) return SHIT_UNINSTALL;
    if (PtInRectXY(L.rcGithubLink, x, y))   return SHIT_GITHUB_LINK;
    return SHIT_NONE;
}

// ============================================================================
// Apple macOS Styled Dropdown Popover Menu (for Output Device & Filter Mode)
// ============================================================================
struct AppleMenuItem {
    int id = -1;
    std::wstring text;
    bool checked = false;
    bool disabled = false;
    bool separator = false;
};

struct AppleDropdownState {
    std::vector<AppleMenuItem> items;
    std::vector<RECT> itemRects;
    int winW = 264;
    int winH = 80;
    int contentH = 80;
    int scrollY = 0;
    int hoverIdx = -1;
    bool trackingMouse = false;
    bool done = false;
    int selectedId = -1;
};

int HitTestAppleDropdown(const AppleDropdownState* st, int x, int y) {
    if (!st) return -1;
    int ly = y + st->scrollY;
    for (size_t i = 0; i < st->items.size() && i < st->itemRects.size(); ++i) {
        if (st->items[i].separator || st->items[i].disabled) continue;
        if (x >= st->itemRects[i].left && x < st->itemRects[i].right &&
            ly >= st->itemRects[i].top && ly < st->itemRects[i].bottom) {
            return static_cast<int>(i);
        }
    }
    return -1;
}

void RenderAppleDropdownWindow(HDC hdcTarget, const AppleDropdownState& st) {
    HDC hdcMem = CreateCompatibleDC(hdcTarget);
    HBITMAP hBmp = CreateCompatibleBitmap(hdcTarget, st.winW, st.winH);
    HBITMAP hOld = static_cast<HBITMAP>(SelectObject(hdcMem, hBmp));

    Graphics g(hdcMem);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);

    SolidBrush bgPop(Color(255, 245, 245, 249));
    g.FillRectangle(&bgPop, 0, 0, st.winW, st.winH);

    FontFamily fontFam(L"Microsoft YaHei UI");
    Font fontItem(&fontFam, 12.0f, FontStyleRegular, UnitPixel);
    Font fontItemBold(&fontFam, 12.0f, FontStyleBold, UnitPixel);

    SolidBrush textPrimary(Color(255, 28, 28, 30));
    SolidBrush textMuted(Color(255, 134, 134, 146));
    SolidBrush textWhite(Color(255, 255, 255, 255));
    SolidBrush accentBlue(Color(255, 0, 122, 255));
    Pen sepPen(Color(255, 214, 214, 224), 1.0f);

    StringFormat sfItem;
    sfItem.SetAlignment(StringAlignmentNear);
    sfItem.SetLineAlignment(StringAlignmentCenter);
    sfItem.SetFormatFlags(StringFormatFlagsNoWrap);
    sfItem.SetTrimming(StringTrimmingEllipsisCharacter);

    bool hasScroll = (st.contentH > st.winH);
    REAL rightMargin = hasScroll ? 12.0f : 6.0f;

    g.SetClip(RectF(1.0f, 3.0f, static_cast<REAL>(st.winW - 2), static_cast<REAL>(st.winH - 6)));
    for (size_t i = 0; i < st.items.size() && i < st.itemRects.size(); ++i) {
        const auto& item = st.items[i];
        const RECT& rc = st.itemRects[i];
        REAL ry = static_cast<REAL>(rc.top - st.scrollY);
        REAL rh = static_cast<REAL>(rc.bottom - rc.top);
        if (ry + rh < 0.0f || ry > static_cast<REAL>(st.winH)) continue;

        if (item.separator) {
            REAL midY = ry + rh * 0.5f;
            g.DrawLine(&sepPen, 12.0f, midY, static_cast<REAL>(st.winW) - 12.0f - (hasScroll ? 6.0f : 0.0f), midY);
            continue;
        }

        bool hovered = (static_cast<int>(i) == st.hoverIdx && !item.disabled);
        if (hovered) {
            GraphicsPath hp;
            AddRoundedRectPath(hp, 5.0f, ry + 1.0f, static_cast<REAL>(st.winW) - 5.0f - rightMargin, rh - 2.0f, 6.0f);
            g.FillPath(&accentBlue, &hp);
        }

        if (item.checked) {
            Pen ckPen(hovered ? Color(255, 255, 255, 255) : Color(255, 0, 122, 255), 1.85f);
            ckPen.SetStartCap(LineCapRound);
            ckPen.SetEndCap(LineCapRound);
            ckPen.SetLineJoin(LineJoinRound);
            REAL cy = ry + rh * 0.5f;
            PointF pts[3] = {
                PointF(12.5f, cy + 0.2f),
                PointF(15.6f, cy + 3.4f),
                PointF(21.4f, cy - 3.2f)
            };
            g.DrawLines(&ckPen, pts, 3);
        }

        SolidBrush* tb = item.disabled ? &textMuted : (hovered ? &textWhite : &textPrimary);
        Font* fnt = (item.checked && !item.disabled) ? &fontItemBold : &fontItem;
        g.DrawString(item.text.c_str(), -1, fnt,
                     RectF(28.0f, ry, static_cast<REAL>(st.winW) - 36.0f - (hasScroll ? 6.0f : 0.0f), rh),
                     &sfItem, tb);
    }
    g.ResetClip();

    if (hasScroll && st.contentH > 0) {
        REAL trackY = 6.0f;
        REAL trackH = static_cast<REAL>(st.winH - 12);
        REAL thumbH = std::max(24.0f, trackH * static_cast<REAL>(st.winH) / static_cast<REAL>(st.contentH));
        REAL maxScroll = static_cast<REAL>(st.contentH - st.winH);
        REAL ratio = (maxScroll > 0.0f) ? (static_cast<REAL>(st.scrollY) / maxScroll) : 0.0f;
        REAL thumbY = trackY + ratio * (trackH - thumbH);
        GraphicsPath sp;
        AddRoundedRectPath(sp, static_cast<REAL>(st.winW - 8), thumbY, 4.5f, thumbH, 2.25f);
        SolidBrush sbBr(Color(180, 150, 150, 164));
        g.FillPath(&sbBr, &sp);
    }

    Pen outerBorder(Color(255, 190, 190, 202), 1.0f);
    g.DrawRectangle(&outerBorder, 0.5f, 0.5f, st.winW - 1.0f, st.winH - 1.0f);

    BitBlt(hdcTarget, 0, 0, st.winW, st.winH, hdcMem, 0, 0, SRCCOPY);
    SelectObject(hdcMem, hOld);
    DeleteObject(hBmp);
    DeleteDC(hdcMem);
}

LRESULT CALLBACK AppleDropdownWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<AppleDropdownState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_NCCREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    case WM_CREATE:
        ApplyAppleWindowCorners(hwnd, true);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdc = BeginPaint(hwnd, &ps);
        if (st) RenderAppleDropdownWindow(hdc, *st);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE:
        if (st) {
            if (!st->trackingMouse) {
                TRACKMOUSEEVENT tme = {};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                st->trackingMouse = true;
            }
            int mx = static_cast<short>(LOWORD(lParam));
            int my = static_cast<short>(HIWORD(lParam));
            int hit = HitTestAppleDropdown(st, mx, my);
            if (hit != st->hoverIdx) {
                st->hoverIdx = hit;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;

    case WM_MOUSELEAVE:
        if (st) {
            st->trackingMouse = false;
            if (st->hoverIdx != -1) {
                st->hoverIdx = -1;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;

    case WM_SETCURSOR:
        if (st && LOWORD(lParam) == HTCLIENT) {
            POINT pt = {};
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            if (HitTestAppleDropdown(st, pt.x, pt.y) >= 0) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_MOUSEWHEEL:
        if (st && st->contentH > st->winH) {
            int delta = GET_WHEEL_DELTA_WPARAM(wParam);
            int maxScroll = st->contentH - st->winH;
            st->scrollY -= (delta / WHEEL_DELTA) * 30;
            if (st->scrollY < 0) st->scrollY = 0;
            if (st->scrollY > maxScroll) st->scrollY = maxScroll;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_LBUTTONUP:
        if (st) {
            int mx = static_cast<short>(LOWORD(lParam));
            int my = static_cast<short>(HIWORD(lParam));
            int hit = HitTestAppleDropdown(st, mx, my);
            if (hit >= 0 && hit < static_cast<int>(st->items.size())) {
                st->selectedId = st->items[hit].id;
                st->done = true;
                DestroyWindow(hwnd);
            }
        }
        return 0;

    case WM_KEYDOWN:
        if (st) {
            if (wParam == VK_ESCAPE) {
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            } else if (wParam == VK_RETURN) {
                if (st->hoverIdx >= 0 && st->hoverIdx < static_cast<int>(st->items.size()) &&
                    !st->items[st->hoverIdx].disabled && !st->items[st->hoverIdx].separator) {
                    st->selectedId = st->items[st->hoverIdx].id;
                }
                st->done = true;
                DestroyWindow(hwnd);
                return 0;
            } else if (wParam == VK_UP || wParam == VK_DOWN) {
                int step = (wParam == VK_DOWN) ? 1 : -1;
                int n = static_cast<int>(st->items.size());
                int cur = st->hoverIdx;
                for (int tries = 0; tries < n; ++tries) {
                    cur = (cur + step + n) % n;
                    if (!st->items[cur].separator && !st->items[cur].disabled) {
                        st->hoverIdx = cur;
                        // Ensure visible
                        if (st->itemRects[cur].top < st->scrollY + 4) {
                            st->scrollY = std::max(0, static_cast<int>(st->itemRects[cur].top) - 6);
                        } else if (st->itemRects[cur].bottom > st->scrollY + st->winH - 4) {
                            st->scrollY = std::min(std::max(0, st->contentH - st->winH),
                                                   static_cast<int>(st->itemRects[cur].bottom) - st->winH + 6);
                        }
                        InvalidateRect(hwnd, nullptr, FALSE);
                        break;
                    }
                }
                return 0;
            }
        }
        return 0;

    case WM_ACTIVATE:
        if (st && LOWORD(wParam) == WA_INACTIVE && !st->done) {
            st->done = true;
            DestroyWindow(hwnd);
        }
        return 0;

    case WM_DESTROY:
        if (st) st->done = true;
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

int ShowAppleDropdownMenu(HWND hwndOwner, const RECT& anchorClientRect, const std::vector<AppleMenuItem>& items) {
    AppleDropdownState st;
    st.items = items;

    int anchorW = anchorClientRect.right - anchorClientRect.left;
    int maxTextW = anchorW;
    {
        HDC hdc = GetDC(hwndOwner);
        Graphics g(hdc);
        FontFamily fontFam(L"Microsoft YaHei UI");
        Font fontItem(&fontFam, 12.0f, FontStyleBold, UnitPixel);
        for (const auto& item : items) {
            if (item.separator || item.text.empty()) continue;
            RectF bounds;
            g.MeasureString(item.text.c_str(), -1, &fontItem, PointF(0.0f, 0.0f), &bounds);
            int needW = static_cast<int>(std::ceil(bounds.Width)) + 48;
            if (needW > maxTextW) maxTextW = needW;
        }
        ReleaseDC(hwndOwner, hdc);
    }
    st.winW = std::min(344, std::max(anchorW, maxTextW));

    int curY = 6;
    st.itemRects.reserve(items.size());
    for (size_t i = 0; i < items.size(); ++i) {
        int h = items[i].separator ? 9 : 30;
        st.itemRects.push_back({ 0, curY, st.winW, curY + h });
        if (items[i].checked && !items[i].disabled && st.hoverIdx < 0) {
            st.hoverIdx = static_cast<int>(i);
        }
        curY += h;
    }
    st.contentH = curY + 6;
    st.winH = std::min(286, st.contentH);

    POINT pt = { anchorClientRect.left, anchorClientRect.bottom + 4 };
    ClientToScreen(hwndOwner, &pt);

    RECT work = {};
    HMONITOR hMon = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi = {};
    mi.cbSize = sizeof(mi);
    if (hMon && GetMonitorInfoW(hMon, &mi)) {
        work = mi.rcWork;
    } else if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        GetWindowRect(GetDesktopWindow(), &work);
    }

    int x = pt.x;
    int y = pt.y;
    if (x + st.winW > work.right - 8) x = work.right - st.winW - 8;
    if (x < work.left + 8) x = work.left + 8;
    if (y + st.winH > work.bottom - 8) {
        POINT ptTop = { anchorClientRect.left, anchorClientRect.top - 4 };
        ClientToScreen(hwndOwner, &ptTop);
        y = std::max(static_cast<int>(work.top) + 8, static_cast<int>(ptTop.y) - st.winH);
    }

    HWND hPop = CreateWindowExW(
        WS_EX_TOPMOST | WS_EX_TOOLWINDOW,
        POPUP_WIN_CLASS,
        L"",
        WS_POPUP | WS_CLIPCHILDREN,
        x, y, st.winW, st.winH,
        hwndOwner, nullptr, g_app.hInst, &st);
    if (!hPop) return -1;

    ShowWindow(hPop, SW_SHOW);
    UpdateWindow(hPop);
    SetForegroundWindow(hPop);
    SetFocus(hPop);

    MSG msg = {};
    while (!st.done && IsWindow(hPop)) {
        BOOL ret = GetMessageW(&msg, nullptr, 0, 0);
        if (ret <= 0) {
            if (ret == 0) PostQuitMessage(static_cast<int>(msg.wParam));
            break;
        }
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (IsWindow(hPop)) DestroyWindow(hPop);
    if (hwndOwner && IsWindow(hwndOwner)) {
        SetForegroundWindow(hwndOwner);
    }
    return st.selectedId;
}

void ShowModePopupMenu(HWND hwnd) {
    std::vector<AppleMenuItem> items;
    items.push_back({ 2000, L"分声道限幅（双通道/多声道）", g_setWin.draftMode == MODE_PER_CHANNEL, false, false });
    items.push_back({ 2001, L"主音量限幅（单通道）",       g_setWin.draftMode == MODE_MASTER,      false, false });

    g_setWin.modeMenuOpen = true;
    InvalidateRect(hwnd, nullptr, FALSE);

    int cmd = ShowAppleDropdownMenu(hwnd, g_setWin.layout.rcModeDrop, items);

    g_setWin.modeMenuOpen = false;
    if (cmd == 2000 && g_setWin.draftMode != MODE_PER_CHANNEL) {
        g_setWin.draftMode = MODE_PER_CHANNEL;
        CommitSettingsChange(hwnd);
        return;
    } else if (cmd == 2001 && g_setWin.draftMode != MODE_MASTER) {
        g_setWin.draftMode = MODE_MASTER;
        CommitSettingsChange(hwnd);
        return;
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

void ShowDevicePopupMenu(HWND hwnd) {
    std::vector<AppleMenuItem> items;
    const UINT devCount = static_cast<UINT>(g_setWin.deviceNames.size());
    if (devCount > 0) {
        for (UINT i = 0; i < devCount; ++i) {
            items.push_back({ static_cast<int>(1000 + i), g_setWin.deviceNames[i], g_setWin.draftDeviceIdx == i, false, false });
        }
        items.push_back({ -1, L"", false, true, true });
    } else {
        items.push_back({ -1, L"无可用输出设备", false, true, false });
    }
    items.push_back({ static_cast<int>(1000 + devCount), L"默认设备", g_setWin.draftDeviceIdx >= devCount, false, false });

    g_setWin.dropMenuOpen = true;
    InvalidateRect(hwnd, nullptr, FALSE);

    int cmd = ShowAppleDropdownMenu(hwnd, g_setWin.layout.rcDevDrop, items);

    g_setWin.dropMenuOpen = false;
    if (cmd >= 1000 && cmd <= static_cast<int>(1000 + devCount)) {
        UINT nextIdx = static_cast<UINT>(cmd - 1000);
        if (nextIdx != g_setWin.draftDeviceIdx) {
            g_setWin.draftDeviceIdx = nextIdx;
            CommitSettingsChange(hwnd);
            return;
        }
    }
    InvalidateRect(hwnd, nullptr, FALSE);
}

void ReleaseSettingsBackBuffer() {
    if (g_setWin.hdcBack) {
        if (g_setWin.hBmpBackOld) SelectObject(g_setWin.hdcBack, g_setWin.hBmpBackOld);
        DeleteDC(g_setWin.hdcBack);
        g_setWin.hdcBack = nullptr;
        g_setWin.hBmpBackOld = nullptr;
    }
    if (g_setWin.hBmpBack) {
        DeleteObject(g_setWin.hBmpBack);
        g_setWin.hBmpBack = nullptr;
    }
    g_setWin.backW = 0;
    g_setWin.backH = 0;
}

void RenderSettingsWindow(HDC hdcTarget) {
    const auto& L = g_setWin.layout;
    if (!g_setWin.hdcBack || g_setWin.backW != L.winW || g_setWin.backH != L.winH) {
        ReleaseSettingsBackBuffer();
        g_setWin.hdcBack = CreateCompatibleDC(hdcTarget);
        g_setWin.hBmpBack = CreateCompatibleBitmap(hdcTarget, L.winW, L.winH);
        g_setWin.hBmpBackOld = static_cast<HBITMAP>(SelectObject(g_setWin.hdcBack, g_setWin.hBmpBack));
        g_setWin.backW = L.winW;
        g_setWin.backH = L.winH;
    }

    Graphics g(g_setWin.hdcBack);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);

    // 1. Soft Apple macOS surfaces (matching main popup palette)
    SolidBrush bgBody(Color(255, 226, 226, 232));      // #E2E2E8
    SolidBrush bgBar(Color(255, 235, 235, 240));       // #EBEBF0
    SolidBrush bgCard(Color(255, 239, 239, 243));      // #EFEFF3
    Pen barDivider(Color(255, 206, 206, 214), 1.0f);   // #CECED6
    Pen cardBorder(Color(255, 196, 196, 206), 1.0f);   // #C4C4CE
    Pen rowDivider(Color(255, 214, 214, 222), 1.0f);   // #D6D6DE

    g.FillRectangle(&bgBody, 0, 0, L.winW, L.winH);
    g.FillRectangle(&bgBar, 0, 0, L.winW, SET_HEADER_H);
    g.FillRectangle(&bgBar, 0, L.footerY, L.winW, L.winH - L.footerY);
    g.DrawLine(&barDivider, 0.0f, static_cast<REAL>(SET_HEADER_H), static_cast<REAL>(L.winW), static_cast<REAL>(SET_HEADER_H));
    g.DrawLine(&barDivider, 0.0f, static_cast<REAL>(L.footerY), static_cast<REAL>(L.winW), static_cast<REAL>(L.footerY));

    // Typography
    FontFamily fontFam(L"Microsoft YaHei UI");
    Font fontTitle(&fontFam, 13.5f, FontStyleBold, UnitPixel);
    Font fontSection(&fontFam, 11.0f, FontStyleBold, UnitPixel);
    Font fontLabel(&fontFam, 12.0f, FontStyleRegular, UnitPixel);
    Font fontLabelBold(&fontFam, 12.0f, FontStyleBold, UnitPixel);
    Font fontSub(&fontFam, 10.5f, FontStyleRegular, UnitPixel);
    Font fontCtrl(&fontFam, 11.5f, FontStyleRegular, UnitPixel);
    Font fontCtrlBold(&fontFam, 11.5f, FontStyleBold, UnitPixel);

    SolidBrush textPrimary(Color(255, 28, 28, 30));    // #1C1C1E
    SolidBrush textSecondary(Color(255, 86, 86, 94));  // #56565E
    SolidBrush textMuted(Color(255, 114, 114, 124));   // #72727C

    StringFormat sfLeft;
    sfLeft.SetAlignment(StringAlignmentNear);
    sfLeft.SetLineAlignment(StringAlignmentCenter);

    StringFormat sfLeftEllipsis;
    sfLeftEllipsis.SetAlignment(StringAlignmentNear);
    sfLeftEllipsis.SetLineAlignment(StringAlignmentCenter);
    sfLeftEllipsis.SetFormatFlags(StringFormatFlagsNoWrap);
    sfLeftEllipsis.SetTrimming(StringTrimmingEllipsisCharacter);

    StringFormat sfCenter;
    sfCenter.SetAlignment(StringAlignmentCenter);
    sfCenter.SetLineAlignment(StringAlignmentCenter);

    // 2. Title Bar
    DrawAppleGearIcon(g, 24.0f, SET_HEADER_H * 0.5f, Color(255, 0, 122, 255));
    std::wstring setTitle = L"声音锁 v" + (g_app.versionStr.empty() ? std::wstring(L"1.6.0") : g_app.versionStr);
    g.DrawString(setTitle.c_str(), -1, &fontTitle,
                 RectF(38.0f, 0.0f, 240.0f, static_cast<REAL>(SET_HEADER_H)), &sfLeft, &textPrimary);

    // Close button (top right)
    {
        REAL cx = static_cast<REAL>(L.rcClose.left);
        REAL cy = static_cast<REAL>(L.rcClose.top);
        if (g_setWin.pressHit == SHIT_CLOSE) {
            SolidBrush br(Color(255, 200, 200, 210));
            g.FillEllipse(&br, cx, cy, 24.0f, 24.0f);
        } else if (g_setWin.hoverHit == SHIT_CLOSE) {
            SolidBrush br(Color(255, 214, 214, 224));
            g.FillEllipse(&br, cx, cy, 24.0f, 24.0f);
        }
        Pen xPen(g_setWin.hoverHit == SHIT_CLOSE ? Color(255, 28, 28, 30) : Color(255, 96, 96, 106), 1.6f);
        xPen.SetStartCap(LineCapRound);
        xPen.SetEndCap(LineCapRound);
        g.DrawLine(&xPen, cx + 8.0f, cy + 8.0f, cx + 16.0f, cy + 16.0f);
        g.DrawLine(&xPen, cx + 16.0f, cy + 8.0f, cx + 8.0f, cy + 16.0f);
    }

    // 3. Section 1: 音频与限幅
    g.DrawString(L"音频与限幅", -1, &fontSection, RectF(22.0f, 52.0f, 160.0f, 16.0f), &sfLeft, &textSecondary);
    {
        GraphicsPath c1Path;
        AddRoundedRectPath(c1Path,
                           static_cast<REAL>(L.rcCard1.left),
                           static_cast<REAL>(L.rcCard1.top),
                           static_cast<REAL>(L.rcCard1.right - L.rcCard1.left),
                           static_cast<REAL>(L.rcCard1.bottom - L.rcCard1.top),
                           10.0f);
        g.FillPath(&bgCard, &c1Path);
        g.DrawPath(&cardBorder, &c1Path);

        // Hairline row dividers
        REAL divRight = static_cast<REAL>(L.rcCard1.right - 12);
        g.DrawLine(&rowDivider, 28.0f, static_cast<REAL>(L.div1Y), divRight, static_cast<REAL>(L.div1Y));
        g.DrawLine(&rowDivider, 28.0f, static_cast<REAL>(L.div2Y), divRight, static_cast<REAL>(L.div2Y));

        // Shared Apple dropdown pill renderer (used identically by 输出设备 and 限幅模式)
        auto drawAppleDropdown = [&](const RECT& rc, const wchar_t* label, bool isOpen, bool isHover, bool isPress) {
            REAL dx = static_cast<REAL>(rc.left);
            REAL dy = static_cast<REAL>(rc.top);
            REAL dw = static_cast<REAL>(rc.right - rc.left);
            REAL dh = static_cast<REAL>(rc.bottom - rc.top);

            GraphicsPath dpPath;
            AddRoundedRectPath(dpPath, dx, dy, dw, dh, 7.0f);
            bool activeDrop = (isOpen || isPress);
            Color fillCol = activeDrop ? Color(255, 212, 212, 222)
                          : (isHover   ? Color(255, 220, 220, 228) : Color(255, 228, 228, 234));
            Color brdCol  = isOpen ? Color(255, 0, 122, 255) : Color(255, 186, 186, 198);

            SolidBrush dpFill(fillCol);
            Pen dpBorder(brdCol, isOpen ? 1.4f : 1.0f);
            g.FillPath(&dpFill, &dpPath);
            g.DrawPath(&dpBorder, &dpPath);

            g.DrawString(label, -1, &fontCtrl,
                         RectF(dx + 10.0f, dy, dw - 28.0f, dh), &sfLeftEllipsis, &textPrimary);

            Pen chevPen(Color(255, 86, 86, 94), 1.5f);
            chevPen.SetStartCap(LineCapRound);
            chevPen.SetEndCap(LineCapRound);
            chevPen.SetLineJoin(LineJoinRound);
            REAL cx = dx + dw - 14.0f;
            REAL cy = dy + dh * 0.5f;
            PointF pts[3] = { PointF(cx - 3.5f, cy - 1.5f), PointF(cx, cy + 2.2f), PointF(cx + 3.5f, cy - 1.5f) };
            g.DrawLines(&chevPen, pts, 3);
        };

        // Row 1: 输出设备
        g.DrawString(L"输出设备", -1, &fontLabel,
                     RectF(28.0f, static_cast<REAL>(L.rcCard1.top), 76.0f, 44.0f), &sfLeft, &textPrimary);
        {
            std::wstring devLabel = L"默认设备";
            if (g_setWin.draftDeviceIdx < g_setWin.deviceNames.size()) {
                devLabel = g_setWin.deviceNames[g_setWin.draftDeviceIdx];
            }
            drawAppleDropdown(L.rcDevDrop, devLabel.c_str(),
                              g_setWin.dropMenuOpen,
                              g_setWin.hoverHit == SHIT_DEV_DROP,
                              g_setWin.pressHit == SHIT_DEV_DROP);
        }

        // Row 2: 限幅模式 (identical Apple dropdown selector)
        g.DrawString(L"限幅模式", -1, &fontLabel,
                     RectF(28.0f, static_cast<REAL>(L.div1Y), 76.0f, 44.0f), &sfLeft, &textPrimary);
        {
            const wchar_t* modeLabel = (g_setWin.draftMode == MODE_PER_CHANNEL)
                ? L"分声道限幅（双通道/多声道）"
                : L"主音量限幅（单通道）";
            drawAppleDropdown(L.rcModeDrop, modeLabel,
                              g_setWin.modeMenuOpen,
                              g_setWin.hoverHit == SHIT_MODE_DROP,
                              g_setWin.pressHit == SHIT_MODE_DROP);
        }

        // Row 3: 输出声道
        bool isMaster = (g_setWin.draftMode == MODE_MASTER);
        if (isMaster) {
            g.DrawString(L"输出声道", -1, &fontLabel,
                         RectF(28.0f, static_cast<REAL>(L.chRowTop + 8), 76.0f, 20.0f), &sfLeft, &textPrimary);
            g.DrawString(L"全声道生效", -1, &fontSub,
                         RectF(28.0f, static_cast<REAL>(L.chRowTop + 27), 76.0f, 16.0f), &sfLeft, &textMuted);
        } else {
            REAL lblH = (L.rcChannels.size() <= 2) ? static_cast<REAL>(L.rcCard1.bottom - L.chRowTop) : 44.0f;
            g.DrawString(L"输出声道", -1, &fontLabel,
                         RectF(28.0f, static_cast<REAL>(L.chRowTop), 76.0f, lblH), &sfLeft, &textPrimary);
        }

        if (L.rcChannels.empty()) {
            g.DrawString(L"当前无可用输出设备", -1, &fontCtrl,
                         RectF(108.0f, static_cast<REAL>(L.chRowTop), 232.0f, 44.0f), &sfLeft, &textMuted);
        } else {
            for (size_t i = 0; i < L.rcChannels.size(); ++i) {
                const RECT& rc = L.rcChannels[i];
                REAL cx = static_cast<REAL>(rc.left);
                REAL cy = static_cast<REAL>(rc.top);
                REAL cw = static_cast<REAL>(rc.right - rc.left);
                REAL ch = static_cast<REAL>(rc.bottom - rc.top);

                bool checked = g_setWin.draftChannels[i];
                bool hovered = (g_setWin.hoverHit == SHIT_CH_BASE + static_cast<int>(i));

                Color fillCol, brdCol, txtCol, circleFill, circleBrd;
                if (isMaster) {
                    fillCol    = hovered ? Color(255, 224, 224, 232) : Color(255, 230, 230, 236);
                    brdCol     = Color(255, 200, 200, 210);
                    txtCol     = Color(255, 132, 132, 142);
                    circleFill = checked ? Color(255, 152, 152, 164) : Color(0, 0, 0, 0);
                    circleBrd  = Color(255, 162, 162, 174);
                } else if (checked) {
                    fillCol    = hovered ? Color(255, 208, 228, 255) : Color(255, 218, 234, 255);
                    brdCol     = Color(255, 74, 158, 255);
                    txtCol     = Color(255, 0, 82, 180);
                    circleFill = Color(255, 0, 122, 255);
                    circleBrd  = Color(255, 0, 122, 255);
                } else {
                    fillCol    = hovered ? Color(255, 218, 218, 226) : Color(255, 226, 226, 233);
                    brdCol     = Color(255, 186, 186, 198);
                    txtCol     = Color(255, 72, 72, 80);
                    circleFill = Color(0, 0, 0, 0);
                    circleBrd  = Color(255, 162, 162, 174);
                }

                GraphicsPath chipPath;
                AddRoundedRectPath(chipPath, cx, cy, cw, ch, 7.0f);
                SolidBrush chipBr(fillCol);
                Pen chipPen(brdCol, 1.0f);
                g.FillPath(&chipBr, &chipPath);
                g.DrawPath(&chipPen, &chipPath);

                // Circular Apple checkmark badge
                REAL badgeD = 14.0f;
                REAL bx = cx + (L.rcChannels.size() <= 2 ? 10.0f : 6.0f);
                REAL by = cy + (ch - badgeD) * 0.5f;
                if (checked) {
                    SolidBrush bFill(circleFill);
                    g.FillEllipse(&bFill, bx, by, badgeD, badgeD);
                    Pen chkPen(Color(255, 255, 255, 255), 1.6f);
                    chkPen.SetStartCap(LineCapRound);
                    chkPen.SetEndCap(LineCapRound);
                    chkPen.SetLineJoin(LineJoinRound);
                    PointF pts[3] = {
                        PointF(bx + 3.6f, by + 7.2f),
                        PointF(bx + 6.1f, by + 9.8f),
                        PointF(bx + 10.6f, by + 4.4f)
                    };
                    g.DrawLines(&chkPen, pts, 3);
                } else {
                    Pen bPen(circleBrd, 1.2f);
                    g.DrawEllipse(&bPen, bx, by, badgeD, badgeD);
                }

                wchar_t chLabel[32] = {};
                if (L.rcChannels.size() == 1) {
                    wcscpy(chLabel, L"单声道");
                } else if (L.rcChannels.size() == 2) {
                    wcscpy(chLabel, (i == 0) ? L"左声道 (L)" : L"右声道 (R)");
                } else {
                    if (i == 0)      wcscpy(chLabel, L"左 (L)");
                    else if (i == 1) wcscpy(chLabel, L"右 (R)");
                    else             swprintf(chLabel, 32, L"声道 %u", static_cast<unsigned>(i + 1));
                }
                SolidBrush chTxtBr(txtCol);
                REAL textLeft = bx + badgeD + (L.rcChannels.size() <= 2 ? 7.0f : 5.0f);
                g.DrawString(chLabel, -1, (checked && !isMaster) ? &fontCtrlBold : &fontCtrl,
                             RectF(textLeft, cy, cw - (textLeft - cx) - 4.0f, ch), &sfLeft, &chTxtBr);
            }
        }
    }

    // 4. Section 2: 启用模式（全局启用 vs 动态启用，互斥开关，亦可均关闭）
    g.DrawString(L"启用模式（全局与动态互斥）", -1, &fontSection,
                 RectF(22.0f, static_cast<REAL>(L.secGameY), 240.0f, 16.0f), &sfLeft, &textSecondary);
    {
        REAL divRight = static_cast<REAL>(L.rcCardGame.right - 12);
        GraphicsPath cgPath;
        AddRoundedRectPath(cgPath,
                           static_cast<REAL>(L.rcCardGame.left),
                           static_cast<REAL>(L.rcCardGame.top),
                           static_cast<REAL>(L.rcCardGame.right - L.rcCardGame.left),
                           static_cast<REAL>(L.rcCardGame.bottom - L.rcCardGame.top),
                           10.0f);
        g.FillPath(&bgCard, &cgPath);
        g.DrawPath(&cardBorder, &cgPath);

        // Row 1: 全局启用 switch
        bool hoverGlobal = (g_setWin.hoverHit == SHIT_MODE_GLOBAL);
        if (hoverGlobal) {
            SolidBrush rowHover(Color(90, 214, 214, 224));
            GraphicsPath hPath;
            AddRoundedRectPath(hPath, static_cast<REAL>(L.rcGlobalRow.left + 4), static_cast<REAL>(L.rcGlobalRow.top + 2),
                               static_cast<REAL>(L.rcGlobalRow.right - L.rcGlobalRow.left - 8),
                               static_cast<REAL>(L.rcGlobalRow.bottom - L.rcGlobalRow.top - 4), 7.0f);
            g.FillPath(&rowHover, &hPath);
        }
        g.DrawString(L"全局启用", -1, &fontLabel,
                     RectF(28.0f, static_cast<REAL>(L.rcGlobalRow.top + 5), 278.0f, 18.0f), &sfLeft, &textPrimary);
        g.DrawString(L"开启后全系统持续启用声音锁，不受前台窗口影响", -1, &fontSub,
                     RectF(28.0f, static_cast<REAL>(L.rcGlobalRow.top + 23), 278.0f, 16.0f), &sfLeft, &textMuted);
        DrawAppleSwitch(g,
                        static_cast<REAL>(L.rcGlobalSw.left),
                        static_cast<REAL>(L.rcGlobalSw.top),
                        static_cast<REAL>(L.rcGlobalSw.right - L.rcGlobalSw.left),
                        static_cast<REAL>(L.rcGlobalSw.bottom - L.rcGlobalSw.top),
                        g_setWin.globalAnim,
                        hoverGlobal);

        g.DrawLine(&rowDivider, 28.0f, static_cast<REAL>(L.globalDivY), divRight, static_cast<REAL>(L.globalDivY));

        // Row 2: 动态启用 switch
        bool hoverDyn = (g_setWin.hoverHit == SHIT_MODE_DYNAMIC);
        if (hoverDyn) {
            SolidBrush rowHover(Color(90, 214, 214, 224));
            GraphicsPath hPath;
            AddRoundedRectPath(hPath, static_cast<REAL>(L.rcDynamicRow.left + 4), static_cast<REAL>(L.rcDynamicRow.top + 1),
                               static_cast<REAL>(L.rcDynamicRow.right - L.rcDynamicRow.left - 8),
                               static_cast<REAL>(L.rcDynamicRow.bottom - L.rcDynamicRow.top - 2), 7.0f);
            g.FillPath(&rowHover, &hPath);
        }
        g.DrawString(L"动态启用（前台检测）", -1, &fontLabel,
                     RectF(28.0f, static_cast<REAL>(L.rcDynamicRow.top + 5), 278.0f, 18.0f), &sfLeft, &textPrimary);
        g.DrawString(L"选中程序在前台运行时自动开启，切出或关闭自动停用", -1, &fontSub,
                     RectF(28.0f, static_cast<REAL>(L.rcDynamicRow.top + 23), 278.0f, 16.0f), &sfLeft, &textMuted);
        DrawAppleSwitch(g,
                        static_cast<REAL>(L.rcDynamicSw.left),
                        static_cast<REAL>(L.rcDynamicSw.top),
                        static_cast<REAL>(L.rcDynamicSw.right - L.rcDynamicSw.left),
                        static_cast<REAL>(L.rcDynamicSw.bottom - L.rcDynamicSw.top),
                        g_setWin.dynAnim,
                        hoverDyn);

        g.DrawLine(&rowDivider, 28.0f, static_cast<REAL>(L.gameDivY), divRight, static_cast<REAL>(L.gameDivY));

        // Row 3: Action bar ("关联程序" + "+ 从运行程序中选择" + "+ 浏览 .exe")
        g.DrawString(L"关联程序", -1, &fontLabel,
                     RectF(28.0f, static_cast<REAL>(L.rcGamePick.top), 76.0f, 26.0f), &sfLeft, &textPrimary);

        auto drawSmallBtn = [&](const RECT& rc, const wchar_t* text, Color fill, Color brd, Color txtCol, bool bold) {
            REAL bx = static_cast<REAL>(rc.left);
            REAL by = static_cast<REAL>(rc.top);
            REAL bw = static_cast<REAL>(rc.right - rc.left);
            REAL bh = static_cast<REAL>(rc.bottom - rc.top);
            GraphicsPath p;
            AddRoundedRectPath(p, bx, by, bw, bh, 6.5f);
            SolidBrush br(fill);
            g.FillPath(&br, &p);
            Pen pen(brd, 1.0f);
            g.DrawPath(&pen, &p);
            SolidBrush tb(txtCol);
            g.DrawString(text, -1, bold ? &fontCtrlBold : &fontCtrl, RectF(bx, by, bw, bh), &sfCenter, &tb);
        };

        // "+ 从运行程序中选择" (soft Apple Blue tint)
        {
            Color fill = (g_setWin.pressHit == SHIT_GAME_PICK) ? Color(255, 196, 222, 255)
                       : (g_setWin.hoverHit == SHIT_GAME_PICK) ? Color(255, 208, 228, 255)
                       : Color(255, 220, 236, 255);
            drawSmallBtn(L.rcGamePick, L"+ 从运行程序中选择",
                         fill, Color(255, 92, 166, 255), Color(255, 0, 86, 192), true);
        }

        // "+ 浏览 .exe" (neutral Apple pill)
        {
            Color fill = (g_setWin.pressHit == SHIT_GAME_BROWSE) ? Color(255, 204, 204, 214)
                       : (g_setWin.hoverHit == SHIT_GAME_BROWSE) ? Color(255, 216, 216, 226)
                       : Color(255, 226, 226, 234);
            drawSmallBtn(L.rcGameBrowse, L"+ 浏览 .exe",
                         fill, Color(255, 186, 186, 198), Color(255, 28, 28, 30), false);
        }

        // Program tag chips list (ONLY the right-side "×" button deletes!)
        if (L.rcGameTags.empty()) {
            g.DrawString(L"暂未关联程序，点击上方按钮添加需要前台动态保护的程序", -1, &fontSub,
                         RectF(28.0f, static_cast<REAL>(L.gameTagsTop), divRight - 28.0f, 24.0f),
                         &sfCenter, &textMuted);
        } else {
            for (size_t i = 0; i < L.rcGameTags.size() && i < g_setWin.draftGameApps.size(); ++i) {
                const RECT& rc = L.rcGameTags[i];
                REAL tx = static_cast<REAL>(rc.left);
                REAL ty = static_cast<REAL>(rc.top);
                REAL tw = static_cast<REAL>(rc.right - rc.left);
                REAL th = static_cast<REAL>(rc.bottom - rc.top);

                bool delHover = (g_setWin.hoverHit == SHIT_GAME_BASE + static_cast<int>(i));
                bool delPress = (g_setWin.pressHit == SHIT_GAME_BASE + static_cast<int>(i));
                bool activeNow = g_app.gameDetected &&
                                 (_wcsicmp(g_app.activeGameName.c_str(), g_setWin.draftGameApps[i].c_str()) == 0);

                Color fill = activeNow ? Color(255, 222, 244, 228) : Color(255, 228, 228, 235);
                Color brd  = activeNow ? Color(255, 72, 194, 102) : Color(255, 192, 192, 204);

                GraphicsPath tp;
                AddRoundedRectPath(tp, tx, ty, tw, th, 6.5f);
                SolidBrush tbr(fill);
                Pen tpen(brd, 1.0f);
                g.FillPath(&tbr, &tp);
                g.DrawPath(&tpen, &tp);

                // Status dot (Apple Green if currently active in foreground, muted slate otherwise)
                SolidBrush dotBr(activeNow ? Color(255, 48, 190, 82) : Color(255, 150, 150, 162));
                g.FillEllipse(&dotBr, tx + 8.0f, ty + (th - 6.0f) * 0.5f, 6.0f, 6.0f);

                // Ellipsized exe name
                g.DrawString(g_setWin.draftGameApps[i].c_str(), -1, &fontSub,
                             RectF(tx + 19.0f, ty, tw - 42.0f, th), &sfLeftEllipsis,
                             activeNow ? &textPrimary : &textSecondary);

                // Dedicated right-side "×" circular hit target
                REAL rx = tx + tw - 12.0f;
                REAL ry = ty + th * 0.5f;
                if (delPress) {
                    SolidBrush xbg(Color(255, 228, 182, 186));
                    g.FillEllipse(&xbg, rx - 8.0f, ry - 8.0f, 16.0f, 16.0f);
                } else if (delHover) {
                    SolidBrush xbg(Color(255, 238, 204, 208));
                    g.FillEllipse(&xbg, rx - 8.0f, ry - 8.0f, 16.0f, 16.0f);
                }
                Pen rmPen((delHover || delPress) ? Color(255, 217, 48, 37) : Color(255, 126, 126, 138), 1.35f);
                rmPen.SetStartCap(LineCapRound);
                rmPen.SetEndCap(LineCapRound);
                g.DrawLine(&rmPen, rx - 3.0f, ry - 3.0f, rx + 3.0f, ry + 3.0f);
                g.DrawLine(&rmPen, rx + 3.0f, ry - 3.0f, rx - 3.0f, ry + 3.0f);
            }
        }
    }

    // 5. Section 3: 常规与行为
    g.DrawString(L"常规与行为", -1, &fontSection,
                 RectF(22.0f, static_cast<REAL>(L.secOptY), 160.0f, 16.0f), &sfLeft, &textSecondary);
    {
        REAL divRight = static_cast<REAL>(L.rcCardOpt.right - 12);
        GraphicsPath c2Path;
        AddRoundedRectPath(c2Path,
                           static_cast<REAL>(L.rcCardOpt.left),
                           static_cast<REAL>(L.rcCardOpt.top),
                           static_cast<REAL>(L.rcCardOpt.right - L.rcCardOpt.left),
                           static_cast<REAL>(L.rcCardOpt.bottom - L.rcCardOpt.top),
                           10.0f);
        g.FillPath(&bgCard, &c2Path);
        g.DrawPath(&cardBorder, &c2Path);

        const wchar_t* optTitles[3] = {
            L"开机自动启动",
            L"启动时自动开启限幅",
            L"始终显示主窗口"
        };
        const wchar_t* optSubs[3] = {
            L"注：放到固定文件夹后再开启开机自启；如移动位置开机自启会失效，在新目录重新运行一次软件即可恢复开机自启动。",
            L"启动时恢复上次保存的状态（全局 / 动态 / 停用）",
            L"保持主面板置顶且点击外部不隐藏"
        };

        Font fontSubNote(&fontFam, 10.0f, FontStyleRegular, UnitPixel);
        StringFormat sfSubWrap;
        sfSubWrap.SetAlignment(StringAlignmentNear);
        sfSubWrap.SetLineAlignment(StringAlignmentNear);

        for (int i = 0; i < 3; ++i) {
            const RECT& rowRc = L.rcOptRows[i];
            if (i > 0) {
                g.DrawLine(&rowDivider, 28.0f, static_cast<REAL>(rowRc.top), divRight, static_cast<REAL>(rowRc.top));
            }
            bool hovered = (g_setWin.hoverHit == SHIT_OPT_0 + i);
            if (hovered) {
                SolidBrush rowHover(Color(90, 214, 214, 224));
                REAL padY = (i == 0 || i == 2) ? 2.0f : 1.0f;
                GraphicsPath hPath;
                AddRoundedRectPath(hPath, static_cast<REAL>(rowRc.left + 4), static_cast<REAL>(rowRc.top) + padY,
                                   static_cast<REAL>(rowRc.right - rowRc.left - 8),
                                   static_cast<REAL>(rowRc.bottom - rowRc.top) - padY * 2.0f, 7.0f);
                g.FillPath(&rowHover, &hPath);
            }

            g.DrawString(optTitles[i], -1, &fontLabel,
                         RectF(28.0f, static_cast<REAL>(rowRc.top + 5), 292.0f, 18.0f), &sfLeft, &textPrimary);
            if (i == 0) {
                g.DrawString(optSubs[i], -1, &fontSubNote,
                             RectF(28.0f, static_cast<REAL>(rowRc.top + 24), 292.0f, 34.0f), &sfSubWrap, &textMuted);
            } else {
                g.DrawString(optSubs[i], -1, &fontSub,
                             RectF(28.0f, static_cast<REAL>(rowRc.top + 23), 278.0f, 16.0f), &sfLeft, &textMuted);
            }

            const RECT& swRc = L.rcOptSw[i];
            DrawAppleSwitch(g,
                            static_cast<REAL>(swRc.left),
                            static_cast<REAL>(swRc.top),
                            static_cast<REAL>(swRc.right - swRc.left),
                            static_cast<REAL>(swRc.bottom - swRc.top),
                            g_setWin.optAnim[i],
                            hovered);
        }
    }

    // 5. Footer Action Buttons
    auto drawPillButton = [&](const RECT& rc, const wchar_t* text, Color fill, Color border, Color txtCol, bool bold) {
        REAL bx = static_cast<REAL>(rc.left);
        REAL by = static_cast<REAL>(rc.top);
        REAL bw = static_cast<REAL>(rc.right - rc.left);
        REAL bh = static_cast<REAL>(rc.bottom - rc.top);

        GraphicsPath p;
        AddRoundedRectPath(p, bx, by, bw, bh, 7.0f);
        SolidBrush br(fill);
        g.FillPath(&br, &p);
        if (border.GetAlpha() > 0) {
            Pen pen(border, 1.0f);
            g.DrawPath(&pen, &p);
        }
        SolidBrush tb(txtCol);
        g.DrawString(text, -1, bold ? &fontCtrlBold : &fontCtrl, RectF(bx, by, bw, bh), &sfCenter, &tb);
    };

    // Left: 卸载软件 (soft Apple destructive pill)
    {
        Color fill = (g_setWin.pressHit == SHIT_UNINSTALL) ? Color(255, 223, 192, 197)
                   : (g_setWin.hoverHit == SHIT_UNINSTALL) ? Color(255, 232, 207, 211)
                   : Color(255, 239, 224, 226);
        drawPillButton(L.rcBtnUninstall, L"卸载软件",
                       fill, Color(255, 223, 182, 188), Color(255, 217, 48, 37), true);
    }

    // Middle-left: GitHub hyperlink ("GitHub 主页 ↗")
    {
        bool linkHot = (g_setWin.hoverHit == SHIT_GITHUB_LINK || g_setWin.pressHit == SHIT_GITHUB_LINK);
        Font fontLink(&fontFam, 11.5f, linkHot ? FontStyleUnderline : FontStyleRegular, UnitPixel);
        SolidBrush linkBr(g_setWin.pressHit == SHIT_GITHUB_LINK ? Color(255, 0, 82, 184) : Color(255, 0, 112, 240));
        g.DrawString(L"GitHub 主页 ↗", -1, &fontLink,
                     RectF(static_cast<REAL>(L.rcGithubLink.left),
                           static_cast<REAL>(L.rcGithubLink.top),
                           static_cast<REAL>(L.rcGithubLink.right - L.rcGithubLink.left),
                           static_cast<REAL>(L.rcGithubLink.bottom - L.rcGithubLink.top)),
                     &sfLeft, &linkBr);
    }

    // Right: Auto-save status indicator ("✓ 已自动保存" fading back to subtle hint)
    {
        StringFormat sfRight;
        sfRight.SetAlignment(StringAlignmentFar);
        sfRight.SetLineAlignment(StringAlignmentCenter);

        REAL tx = static_cast<REAL>(L.rcGithubLink.right + 6);
        REAL tw = static_cast<REAL>(L.winW - 18 - L.rcGithubLink.right - 6);
        REAL ty = static_cast<REAL>(L.rcBtnUninstall.top);
        REAL th = static_cast<REAL>(L.rcBtnUninstall.bottom - L.rcBtnUninstall.top);

        bool drewToast = false;
        if (g_setWin.savedToastTick != 0) {
            DWORD elapsed = GetTickCount() - g_setWin.savedToastTick;
            float alpha = 1.0f;
            if (elapsed >= SAVE_TOAST_HOLD_MS + SAVE_TOAST_FADE_MS) {
                g_setWin.savedToastTick = 0;
                alpha = 0.0f;
            } else if (elapsed > SAVE_TOAST_HOLD_MS) {
                alpha = 1.0f - static_cast<float>(elapsed - SAVE_TOAST_HOLD_MS) / static_cast<float>(SAVE_TOAST_FADE_MS);
            }
            if (alpha > 0.01f) {
                BYTE a = static_cast<BYTE>(std::clamp(static_cast<int>(255.0f * alpha), 0, 255));
                SolidBrush okBr(Color(a, 34, 154, 62));
                g.DrawString(L"✓ 已自动保存", -1, &fontCtrlBold, RectF(tx, ty, tw, th), &sfRight, &okBr);
                drewToast = true;
            }
        }
        if (!drewToast) {
            SolidBrush hintBr(Color(255, 130, 130, 142));
            g.DrawString(L"修改设置后将自动保存", -1, &fontSub, RectF(tx, ty, tw, th), &sfRight, &hintBr);
        }
    }

    // Crisp outer border
    Pen outerBorder(Color(255, 189, 189, 198), 1.0f);
    g.DrawRectangle(&outerBorder, 0.5f, 0.5f, L.winW - 1.0f, L.winH - 1.0f);

    BitBlt(hdcTarget, 0, 0, L.winW, L.winH, g_setWin.hdcBack, 0, 0, SRCCOPY);
}

// ============================================================================
// Apple macOS Styled About Window
// ============================================================================
struct AppleAboutState {
    static constexpr int WIN_W = 368;
    static constexpr int WIN_H = 366;
    static constexpr int HEADER_H = 44;
    static constexpr int FOOTER_H = 54;

    RECT rcClose  = { WIN_W - 36, 10, WIN_W - 12, 34 };
    RECT rcOk     = { (WIN_W - 96) / 2, WIN_H - FOOTER_H + 13, (WIN_W + 96) / 2, WIN_H - FOOTER_H + 41 };
    RECT rcGithub = { 132, HEADER_H + 124 + 97, WIN_W - 30, HEADER_H + 124 + 128 };

    HICON hHeroIcon    = nullptr;
    int   hoverHit     = 0; // 1=close, 2=ok, 3=github
    int   pressHit     = 0;
    bool  trackingMouse = false;
};

AppleAboutState g_aboutWin;

int HitTestAppleAbout(int x, int y) {
    if (PtInRectXY(g_aboutWin.rcClose, x, y))  return 1;
    if (PtInRectXY(g_aboutWin.rcOk, x, y))     return 2;
    if (PtInRectXY(g_aboutWin.rcGithub, x, y)) return 3;
    return 0;
}

void RenderAppleAboutWindow(HDC hdcTarget) {
    const int W = AppleAboutState::WIN_W;
    const int H = AppleAboutState::WIN_H;
    const int headerH = AppleAboutState::HEADER_H;
    const int footerH = AppleAboutState::FOOTER_H;
    const int footerY = H - footerH;

    HDC hdcMem = CreateCompatibleDC(hdcTarget);
    HBITMAP hBmp = CreateCompatibleBitmap(hdcTarget, W, H);
    HBITMAP hOld = static_cast<HBITMAP>(SelectObject(hdcMem, hBmp));

    Graphics g(hdcMem);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);

    SolidBrush bgBody(Color(255, 226, 226, 232));
    SolidBrush bgBar(Color(255, 235, 235, 240));
    SolidBrush bgCard(Color(255, 239, 239, 243));
    Pen barDivider(Color(255, 206, 206, 214), 1.0f);
    Pen cardBorder(Color(255, 196, 196, 206), 1.0f);
    Pen rowDivider(Color(255, 214, 214, 222), 1.0f);

    g.FillRectangle(&bgBody, 0, 0, W, H);
    g.FillRectangle(&bgBar, 0, 0, W, headerH);
    g.FillRectangle(&bgBar, 0, footerY, W, footerH);
    g.DrawLine(&barDivider, 0.0f, static_cast<REAL>(headerH), static_cast<REAL>(W), static_cast<REAL>(headerH));
    g.DrawLine(&barDivider, 0.0f, static_cast<REAL>(footerY), static_cast<REAL>(W), static_cast<REAL>(footerY));

    FontFamily fontFam(L"Microsoft YaHei UI");
    Font fontTitle(&fontFam, 13.0f, FontStyleBold, UnitPixel);
    Font fontHero(&fontFam, 17.0f, FontStyleBold, UnitPixel);
    Font fontSub(&fontFam, 11.0f, FontStyleRegular, UnitPixel);
    Font fontDesc(&fontFam, 11.5f, FontStyleRegular, UnitPixel);
    Font fontRow(&fontFam, 12.0f, FontStyleRegular, UnitPixel);
    Font fontRowBold(&fontFam, 12.0f, FontStyleBold, UnitPixel);
    Font fontBtnBold(&fontFam, 12.0f, FontStyleBold, UnitPixel);
    Font fontInfoI(&fontFam, 12.0f, FontStyleBold, UnitPixel);

    SolidBrush textPrimary(Color(255, 28, 28, 30));
    SolidBrush textSecondary(Color(255, 76, 76, 84));
    SolidBrush textMuted(Color(255, 108, 108, 118));
    SolidBrush whiteBr(Color(255, 255, 255, 255));

    StringFormat sfLeft;
    sfLeft.SetAlignment(StringAlignmentNear);
    sfLeft.SetLineAlignment(StringAlignmentCenter);

    StringFormat sfRight;
    sfRight.SetAlignment(StringAlignmentFar);
    sfRight.SetLineAlignment(StringAlignmentCenter);

    StringFormat sfCenter;
    sfCenter.SetAlignment(StringAlignmentCenter);
    sfCenter.SetLineAlignment(StringAlignmentCenter);

    // Header: Apple info badge + title + close button
    {
        SolidBrush badgeBr(Color(255, 0, 122, 255));
        g.FillEllipse(&badgeBr, 16.0f, 12.0f, 20.0f, 20.0f);
        g.DrawString(L"i", -1, &fontInfoI, RectF(16.0f, 11.5f, 20.0f, 21.0f), &sfCenter, &whiteBr);

        g.DrawString(L"关于 声音锁", -1, &fontTitle,
                     RectF(44.0f, 0.0f, static_cast<REAL>(W - 84), static_cast<REAL>(headerH)),
                     &sfLeft, &textPrimary);

        REAL cx = static_cast<REAL>(g_aboutWin.rcClose.left);
        REAL cy = static_cast<REAL>(g_aboutWin.rcClose.top);
        if (g_aboutWin.pressHit == 1) {
            SolidBrush br(Color(255, 200, 200, 210));
            g.FillEllipse(&br, cx, cy, 24.0f, 24.0f);
        } else if (g_aboutWin.hoverHit == 1) {
            SolidBrush br(Color(255, 214, 214, 224));
            g.FillEllipse(&br, cx, cy, 24.0f, 24.0f);
        }
        Pen xPen(g_aboutWin.hoverHit == 1 ? Color(255, 28, 28, 30) : Color(255, 96, 96, 106), 1.6f);
        xPen.SetStartCap(LineCapRound);
        xPen.SetEndCap(LineCapRound);
        g.DrawLine(&xPen, cx + 8.0f, cy + 8.0f, cx + 16.0f, cy + 16.0f);
        g.DrawLine(&xPen, cx + 16.0f, cy + 8.0f, cx + 8.0f, cy + 16.0f);
    }

    // Hero area: 56x56 5A icon + App Name + Version subtitle
    if (g_aboutWin.hHeroIcon) {
        DrawIconEx(hdcMem, (W - 56) / 2, headerH + 14, g_aboutWin.hHeroIcon, 56, 56, 0, nullptr, DI_NORMAL);
    }
    g.DrawString(L"声音锁", -1, &fontHero, RectF(0.0f, static_cast<REAL>(headerH + 74), static_cast<REAL>(W), 24.0f), &sfCenter, &textPrimary);
    std::wstring verSub = L"Sound Lock · 版本 " + (g_app.versionStr.empty() ? std::wstring(L"1.6.0") : g_app.versionStr);
    g.DrawString(verSub.c_str(), -1, &fontSub, RectF(0.0f, static_cast<REAL>(headerH + 98), static_cast<REAL>(W), 18.0f), &sfCenter, &textMuted);

    // Info card
    const REAL cardX = 18.0f;
    const REAL cardY = static_cast<REAL>(headerH + 124);
    const REAL cardW = static_cast<REAL>(W - 36);
    const REAL cardH = 130.0f;
    {
        GraphicsPath cp;
        AddRoundedRectPath(cp, cardX, cardY, cardW, cardH, 10.0f);
        g.FillPath(&bgCard, &cp);
        g.DrawPath(&cardBorder, &cp);

        StringFormat sfWrap;
        sfWrap.SetAlignment(StringAlignmentNear);
        sfWrap.SetLineAlignment(StringAlignmentCenter);
        g.DrawString(L"Windows 实时音频输出上限限制工具，支持分声道与主音量双模式限幅，以及全局/前台动态启用，有效防爆音、护听力。",
                     -1, &fontDesc, RectF(cardX + 14.0f, cardY + 8.0f, cardW - 28.0f, 52.0f), &sfWrap, &textSecondary);

        REAL d1 = cardY + 66.0f;
        g.DrawLine(&rowDivider, cardX + 14.0f, d1, cardX + cardW - 14.0f, d1);

        // Row 1: 软件名称
        g.DrawString(L"软件名称", -1, &fontRow, RectF(cardX + 14.0f, d1, 100.0f, 31.0f), &sfLeft, &textMuted);
        g.DrawString(L"声音锁 / Sound Lock", -1, &fontRowBold, RectF(cardX + 114.0f, d1, cardW - 128.0f, 31.0f), &sfRight, &textPrimary);

        REAL d2 = d1 + 31.0f;
        g.DrawLine(&rowDivider, cardX + 14.0f, d2, cardX + cardW - 14.0f, d2);

        // Row 2: GitHub hyperlink
        g.DrawString(L"开源主页", -1, &fontRow, RectF(cardX + 14.0f, d2, 86.0f, 31.0f), &sfLeft, &textMuted);
        bool ghHot = (g_aboutWin.hoverHit == 3 || g_aboutWin.pressHit == 3);
        Font fontLink(&fontFam, 11.5f, ghHot ? FontStyleUnderline : FontStyleRegular, UnitPixel);
        SolidBrush linkBr(g_aboutWin.pressHit == 3 ? Color(255, 0, 82, 184) : Color(255, 0, 112, 240));
        g.DrawString(L"github.com/Nsyt1/SoundLock ↗", -1, &fontLink,
                     RectF(cardX + 96.0f, d2, cardW - 110.0f, 31.0f), &sfRight, &linkBr);
    }

    // Footer: centered Apple Blue OK button
    {
        const RECT& rc = g_aboutWin.rcOk;
        REAL bx = static_cast<REAL>(rc.left);
        REAL by = static_cast<REAL>(rc.top);
        REAL bw = static_cast<REAL>(rc.right - rc.left);
        REAL bh = static_cast<REAL>(rc.bottom - rc.top);
        Color fill = (g_aboutWin.pressHit == 2) ? Color(255, 0, 92, 204)
                   : (g_aboutWin.hoverHit == 2) ? Color(255, 14, 132, 255)
                   : Color(255, 0, 122, 255);
        GraphicsPath bp;
        AddRoundedRectPath(bp, bx, by, bw, bh, 7.0f);
        SolidBrush br(fill);
        g.FillPath(&br, &bp);
        g.DrawString(L"确定", -1, &fontBtnBold, RectF(bx, by, bw, bh), &sfCenter, &whiteBr);
    }

    Pen outerBorder(Color(255, 189, 189, 198), 1.0f);
    g.DrawRectangle(&outerBorder, 0.5f, 0.5f, W - 1.0f, H - 1.0f);

    BitBlt(hdcTarget, 0, 0, W, H, hdcMem, 0, 0, SRCCOPY);
    SelectObject(hdcMem, hOld);
    DeleteObject(hBmp);
    DeleteDC(hdcMem);
}

LRESULT CALLBACK AppleAboutWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        ApplyAppleWindowCorners(hwnd, true);
        g_aboutWin.hHeroIcon = static_cast<HICON>(LoadImageW(
            g_app.hInst, MAKEINTRESOURCEW(IDI_APP_ICON), IMAGE_ICON, 64, 64, LR_DEFAULTCOLOR));
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdc = BeginPaint(hwnd, &ps);
        RenderAppleAboutWindow(hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE: {
        if (!g_aboutWin.trackingMouse) {
            TRACKMOUSEEVENT tme = {};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            g_aboutWin.trackingMouse = true;
        }
        int mx = static_cast<short>(LOWORD(lParam));
        int my = static_cast<short>(HIWORD(lParam));
        int hit = HitTestAppleAbout(mx, my);
        if (hit != g_aboutWin.hoverHit) {
            g_aboutWin.hoverHit = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        g_aboutWin.trackingMouse = false;
        g_aboutWin.hoverHit = 0;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT) {
            POINT pt = {};
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            if (HitTestAppleAbout(pt.x, pt.y) != 0) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_LBUTTONDOWN: {
        int mx = static_cast<short>(LOWORD(lParam));
        int my = static_cast<short>(HIWORD(lParam));
        int hit = HitTestAppleAbout(mx, my);
        if (hit == 0 && my < AppleAboutState::HEADER_H) {
            SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            return 0;
        }
        if (hit != 0) {
            g_aboutWin.pressHit = hit;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONUP: {
        int mx = static_cast<short>(LOWORD(lParam));
        int my = static_cast<short>(HIWORD(lParam));
        int pressed = g_aboutWin.pressHit;
        g_aboutWin.pressHit = 0;
        if (GetCapture() == hwnd) ReleaseCapture();
        int hit = HitTestAppleAbout(mx, my);
        if (pressed != 0 && pressed == hit) {
            if (hit == 3) {
                ShellExecuteW(hwnd, L"open", GITHUB_REPO_URL, nullptr, nullptr, SW_SHOWNORMAL);
            } else {
                DestroyWindow(hwnd);
                return 0;
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE || wParam == VK_RETURN) {
            DestroyWindow(hwnd);
            return 0;
        }
        return 0;

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        if (g_aboutWin.hHeroIcon) {
            DestroyIcon(g_aboutWin.hHeroIcon);
            g_aboutWin.hHeroIcon = nullptr;
        }
        g_aboutWin.hoverHit = 0;
        g_aboutWin.pressHit = 0;
        g_aboutWin.trackingMouse = false;
        g_app.hwndAbout = nullptr;
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

// ============================================================================
// Apple macOS Styled Modal Alert Dialog (Uninstall confirm & Unsaved prompt)
// ============================================================================
struct AppleAlertState {
    int winW = 356;
    int winH = 266;
    std::wstring title;
    std::vector<std::wstring> cardLines;
    std::wstring footnote;
    std::wstring btnDiscardText;     // Optional 3rd button on left (e.g. "不保存") -> result = 2
    std::wstring btnCancelText;      // Neutral cancel button -> result = 0
    std::wstring btnConfirmText;     // Primary right button -> result = 1
    bool solidDangerConfirm = false; // true = solid Apple Red pill
    bool primaryBlueConfirm = false; // true = solid Apple Blue pill (e.g. "保存")

    RECT rcClose   = {};
    RECT rcDiscard = {};
    RECT rcCancel  = {};
    RECT rcConfirm = {};

    int  hoverHit      = 0; // 1=close, 2=cancel, 3=confirm, 4=discard
    int  pressHit      = 0;
    bool trackingMouse = false;
    bool done          = false;
    int  result        = 0; // 0=cancel, 1=confirm, 2=discard
};

int HitTestAppleAlert(const AppleAlertState* st, int x, int y) {
    if (!st) return 0;
    if (PtInRectXY(st->rcClose, x, y))   return 1;
    if (PtInRectXY(st->rcCancel, x, y))  return 2;
    if (PtInRectXY(st->rcConfirm, x, y)) return 3;
    if (!st->btnDiscardText.empty() && PtInRectXY(st->rcDiscard, x, y)) return 4;
    return 0;
}

void RenderAppleAlertWindow(HDC hdcTarget, const AppleAlertState& st) {
    HDC hdcMem = CreateCompatibleDC(hdcTarget);
    HBITMAP hBmp = CreateCompatibleBitmap(hdcTarget, st.winW, st.winH);
    HBITMAP hOld = static_cast<HBITMAP>(SelectObject(hdcMem, hBmp));

    Graphics g(hdcMem);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.SetTextRenderingHint(TextRenderingHintClearTypeGridFit);
    g.SetPixelOffsetMode(PixelOffsetModeHighQuality);

    const int headerH = 44;
    const int footerH = 54;
    const int footerY = st.winH - footerH;

    SolidBrush bgBody(Color(255, 226, 226, 232));      // #E2E2E8
    SolidBrush bgBar(Color(255, 235, 235, 240));       // #EBEBF0
    SolidBrush bgCard(Color(255, 239, 239, 243));      // #EFEFF3
    Pen barDivider(Color(255, 206, 206, 214), 1.0f);
    Pen cardBorder(Color(255, 196, 196, 206), 1.0f);

    g.FillRectangle(&bgBody, 0, 0, st.winW, st.winH);
    g.FillRectangle(&bgBar, 0, 0, st.winW, headerH);
    g.FillRectangle(&bgBar, 0, footerY, st.winW, footerH);
    g.DrawLine(&barDivider, 0.0f, static_cast<REAL>(headerH), static_cast<REAL>(st.winW), static_cast<REAL>(headerH));
    g.DrawLine(&barDivider, 0.0f, static_cast<REAL>(footerY), static_cast<REAL>(st.winW), static_cast<REAL>(footerY));

    FontFamily fontFam(L"Microsoft YaHei UI");
    Font fontTitle(&fontFam, 13.0f, FontStyleBold, UnitPixel);
    Font fontBody(&fontFam, 11.5f, FontStyleRegular, UnitPixel);
    Font fontSub(&fontFam, 10.5f, FontStyleRegular, UnitPixel);
    Font fontBtn(&fontFam, 11.5f, FontStyleRegular, UnitPixel);
    Font fontBtnBold(&fontFam, 11.5f, FontStyleBold, UnitPixel);
    Font fontBang(&fontFam, 13.0f, FontStyleBold, UnitPixel);

    SolidBrush textPrimary(Color(255, 28, 28, 30));
    SolidBrush textSecondary(Color(255, 76, 76, 84));
    SolidBrush textMuted(Color(255, 106, 106, 116));

    StringFormat sfLeft;
    sfLeft.SetAlignment(StringAlignmentNear);
    sfLeft.SetLineAlignment(StringAlignmentCenter);

    StringFormat sfCenter;
    sfCenter.SetAlignment(StringAlignmentCenter);
    sfCenter.SetLineAlignment(StringAlignmentCenter);

    // Header: Apple badge + title + close button
    {
        Color badgeCol = st.solidDangerConfirm ? Color(255, 235, 56, 48)
                       : (st.primaryBlueConfirm ? Color(255, 0, 122, 255) : Color(255, 240, 140, 24));
        SolidBrush badgeBr(badgeCol);
        g.FillEllipse(&badgeBr, 16.0f, 12.0f, 20.0f, 20.0f);
        SolidBrush whiteBr(Color(255, 255, 255, 255));
        g.DrawString(L"!", -1, &fontBang, RectF(16.0f, 11.5f, 20.0f, 21.0f), &sfCenter, &whiteBr);

        g.DrawString(st.title.c_str(), -1, &fontTitle,
                     RectF(44.0f, 0.0f, static_cast<REAL>(st.winW - 84), static_cast<REAL>(headerH)),
                     &sfLeft, &textPrimary);

        REAL cx = static_cast<REAL>(st.rcClose.left);
        REAL cy = static_cast<REAL>(st.rcClose.top);
        if (st.pressHit == 1) {
            SolidBrush br(Color(255, 200, 200, 210));
            g.FillEllipse(&br, cx, cy, 24.0f, 24.0f);
        } else if (st.hoverHit == 1) {
            SolidBrush br(Color(255, 214, 214, 224));
            g.FillEllipse(&br, cx, cy, 24.0f, 24.0f);
        }
        Pen xPen(st.hoverHit == 1 ? Color(255, 28, 28, 30) : Color(255, 96, 96, 106), 1.6f);
        xPen.SetStartCap(LineCapRound);
        xPen.SetEndCap(LineCapRound);
        g.DrawLine(&xPen, cx + 8.0f, cy + 8.0f, cx + 16.0f, cy + 16.0f);
        g.DrawLine(&xPen, cx + 16.0f, cy + 8.0f, cx + 8.0f, cy + 16.0f);
    }

    // Body: Rounded Apple card with clear single-line rows
    const REAL cardX = 16.0f;
    const REAL cardY = static_cast<REAL>(headerH + 14);
    const REAL cardW = static_cast<REAL>(st.winW - 32);
    const REAL lineH = 24.0f;
    const REAL cardH = static_cast<REAL>(st.cardLines.size()) * lineH + 20.0f;
    StringFormat sfLine;
    sfLine.SetAlignment(StringAlignmentNear);
    sfLine.SetLineAlignment(StringAlignmentCenter);
    sfLine.SetFormatFlags(StringFormatFlagsNoWrap);
    sfLine.SetTrimming(StringTrimmingEllipsisCharacter);
    {
        GraphicsPath cardPath;
        AddRoundedRectPath(cardPath, cardX, cardY, cardW, cardH, 10.0f);
        g.FillPath(&bgCard, &cardPath);
        g.DrawPath(&cardBorder, &cardPath);

        for (size_t i = 0; i < st.cardLines.size(); ++i) {
            REAL ly = cardY + 10.0f + static_cast<REAL>(i) * lineH;
            g.DrawString(st.cardLines[i].c_str(), -1, &fontBody,
                         RectF(cardX + 14.0f, ly, cardW - 28.0f, lineH),
                         &sfLine, (i == 0 && st.solidDangerConfirm) ? &textPrimary : &textSecondary);
        }
    }

    // Optional footnote below card
    if (!st.footnote.empty()) {
        g.DrawString(st.footnote.c_str(), -1, &fontSub,
                     RectF(cardX + 4.0f, cardY + cardH + 8.0f, cardW - 8.0f, 22.0f),
                     &sfLine, &textMuted);
    }

    // Footer pill buttons
    auto drawBtn = [&](const RECT& rc, const std::wstring& txt, Color fill, Color brd, Color txtCol, bool bold) {
        REAL bx = static_cast<REAL>(rc.left);
        REAL by = static_cast<REAL>(rc.top);
        REAL bw = static_cast<REAL>(rc.right - rc.left);
        REAL bh = static_cast<REAL>(rc.bottom - rc.top);
        GraphicsPath p;
        AddRoundedRectPath(p, bx, by, bw, bh, 7.0f);
        SolidBrush br(fill);
        g.FillPath(&br, &p);
        if (brd.GetAlpha() > 0) {
            Pen pen(brd, 1.0f);
            g.DrawPath(&pen, &p);
        }
        SolidBrush tb(txtCol);
        g.DrawString(txt.c_str(), -1, bold ? &fontBtnBold : &fontBtn, RectF(bx, by, bw, bh), &sfCenter, &tb);
    };

    // Optional Discard button on left (e.g. "不保存")
    if (!st.btnDiscardText.empty()) {
        Color fill = (st.pressHit == 4) ? Color(255, 223, 192, 197)
                   : (st.hoverHit == 4) ? Color(255, 232, 207, 211)
                   : Color(255, 239, 224, 226);
        drawBtn(st.rcDiscard, st.btnDiscardText, fill, Color(255, 223, 182, 188), Color(255, 217, 48, 37), false);
    }

    // Cancel / No button
    {
        Color fill = (st.pressHit == 2) ? Color(255, 198, 198, 208)
                   : (st.hoverHit == 2) ? Color(255, 210, 210, 220)
                   : Color(255, 220, 220, 228);
        drawBtn(st.rcCancel, st.btnCancelText, fill, Color(255, 194, 194, 204), Color(255, 28, 28, 30), false);
    }

    // Confirm / Yes / Save button
    if (st.primaryBlueConfirm) {
        Color fill = (st.pressHit == 3) ? Color(255, 0, 92, 204)
                   : (st.hoverHit == 3) ? Color(255, 14, 132, 255)
                   : Color(255, 0, 122, 255);
        drawBtn(st.rcConfirm, st.btnConfirmText, fill, Color(0, 0, 0, 0), Color(255, 255, 255, 255), true);
    } else if (st.solidDangerConfirm) {
        Color fill = (st.pressHit == 3) ? Color(255, 196, 36, 30)
                   : (st.hoverHit == 3) ? Color(255, 220, 46, 38)
                   : Color(255, 238, 56, 48);
        drawBtn(st.rcConfirm, st.btnConfirmText, fill, Color(0, 0, 0, 0), Color(255, 255, 255, 255), true);
    } else {
        Color fill = (st.pressHit == 3) ? Color(255, 223, 192, 197)
                   : (st.hoverHit == 3) ? Color(255, 232, 207, 211)
                   : Color(255, 239, 224, 226);
        drawBtn(st.rcConfirm, st.btnConfirmText, fill, Color(255, 223, 182, 188), Color(255, 217, 48, 37), true);
    }

    Pen outerBorder(Color(255, 189, 189, 198), 1.0f);
    g.DrawRectangle(&outerBorder, 0.5f, 0.5f, st.winW - 1.0f, st.winH - 1.0f);

    BitBlt(hdcTarget, 0, 0, st.winW, st.winH, hdcMem, 0, 0, SRCCOPY);
    SelectObject(hdcMem, hOld);
    DeleteObject(hBmp);
    DeleteDC(hdcMem);
}

LRESULT CALLBACK AppleAlertWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    auto* st = reinterpret_cast<AppleAlertState*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    switch (msg) {
    case WM_NCCREATE: {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(cs->lpCreateParams));
        return TRUE;
    }
    case WM_CREATE:
        ApplyAppleWindowCorners(hwnd, true);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdc = BeginPaint(hwnd, &ps);
        if (st) RenderAppleAlertWindow(hdc, *st);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE:
        if (st) {
            if (!st->trackingMouse) {
                TRACKMOUSEEVENT tme = {};
                tme.cbSize = sizeof(tme);
                tme.dwFlags = TME_LEAVE;
                tme.hwndTrack = hwnd;
                TrackMouseEvent(&tme);
                st->trackingMouse = true;
            }
            int hit = HitTestAppleAlert(st, static_cast<short>(LOWORD(lParam)), static_cast<short>(HIWORD(lParam)));
            if (hit != st->hoverHit) {
                st->hoverHit = hit;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;

    case WM_MOUSELEAVE:
        if (st) {
            st->trackingMouse = false;
            st->hoverHit = 0;
            if (GetCapture() != hwnd) st->pressHit = 0;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_SETCURSOR:
        if (st && LOWORD(lParam) == HTCLIENT) {
            POINT pt = {};
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            if (HitTestAppleAlert(st, pt.x, pt.y) != 0) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_LBUTTONDOWN:
        if (st) {
            int mx = static_cast<short>(LOWORD(lParam));
            int my = static_cast<short>(HIWORD(lParam));
            SetFocus(hwnd);
            int hit = HitTestAppleAlert(st, mx, my);
            if (hit == 0 && my < 44) {
                SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
                return 0;
            }
            if (hit != 0) {
                st->pressHit = hit;
                SetCapture(hwnd);
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;

    case WM_LBUTTONUP:
        if (st) {
            int mx = static_cast<short>(LOWORD(lParam));
            int my = static_cast<short>(HIWORD(lParam));
            int pressed = st->pressHit;
            st->pressHit = 0;
            if (GetCapture() == hwnd) ReleaseCapture();
            int hit = HitTestAppleAlert(st, mx, my);
            if (pressed != 0 && pressed == hit) {
                if (hit == 1 || hit == 2) {
                    st->result = 0;
                    st->done = true;
                    DestroyWindow(hwnd);
                    return 0;
                } else if (hit == 3) {
                    st->result = 1;
                    st->done = true;
                    DestroyWindow(hwnd);
                    return 0;
                } else if (hit == 4) {
                    st->result = 2;
                    st->done = true;
                    DestroyWindow(hwnd);
                    return 0;
                }
            }
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;

    case WM_KEYDOWN:
        if (st && wParam == VK_ESCAPE) {
            st->result = 0;
            st->done = true;
            DestroyWindow(hwnd);
            return 0;
        }
        return 0;

    case WM_CLOSE:
        if (st) {
            st->result = 0;
            st->done = true;
        }
        DestroyWindow(hwnd);
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

int ShowAppleAlertResult(HWND hwndParent, AppleAlertState& st) {
    const int headerH = 44;
    const int footerH = 54;
    const int lineH   = 24;
    const int cardH   = static_cast<int>(st.cardLines.size()) * lineH + 20;
    const int footH   = st.footnote.empty() ? 0 : 30;
    st.winH = headerH + 14 + cardH + footH + 14 + footerH;

    const int footerY = st.winH - footerH;
    const int btnTop  = footerY + 13;
    const int btnBot  = btnTop + 28;
    const int btnW    = 82;

    st.rcClose   = { st.winW - 36, 10, st.winW - 12, 34 };
    st.rcConfirm = { st.winW - 16 - btnW, btnTop, st.winW - 16, btnBot };
    st.rcCancel  = { st.rcConfirm.left - 10 - btnW, btnTop, st.rcConfirm.left - 10, btnBot };
    if (!st.btnDiscardText.empty()) {
        st.rcDiscard = { 16, btnTop, 16 + btnW, btnBot };
    }

    // Center over parent window (clamped to work area)
    RECT work = {};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        GetWindowRect(GetDesktopWindow(), &work);
    }
    int x = work.left + ((work.right - work.left) - st.winW) / 2;
    int y = work.top  + ((work.bottom - work.top) - st.winH) / 2;
    if (hwndParent && IsWindow(hwndParent)) {
        RECT prc = {};
        GetWindowRect(hwndParent, &prc);
        x = (prc.left + prc.right - st.winW) / 2;
        y = (prc.top  + prc.bottom - st.winH) / 2;
    }
    x = std::clamp(x, static_cast<int>(work.left + 8), static_cast<int>(work.right - st.winW - 8));
    y = std::clamp(y, static_cast<int>(work.top + 8),  static_cast<int>(work.bottom - st.winH - 8));

    if (hwndParent && IsWindow(hwndParent)) {
        EnableWindow(hwndParent, FALSE);
    }

    HWND hwndAlert = CreateWindowExW(
        WS_EX_TOPMOST,
        ALERT_WIN_CLASS,
        st.title.c_str(),
        WS_POPUP | WS_SYSMENU,
        x, y, st.winW, st.winH,
        hwndParent, nullptr, g_app.hInst, &st);

    if (hwndAlert) {
        ShowWindow(hwndAlert, SW_SHOW);
        UpdateWindow(hwndAlert);
        SetForegroundWindow(hwndAlert);
        SetFocus(hwndAlert);

        MSG msg = {};
        while (!st.done && GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    if (hwndParent && IsWindow(hwndParent)) {
        EnableWindow(hwndParent, TRUE);
        SetForegroundWindow(hwndParent);
        SetFocus(hwndParent);
    }
    return st.result;
}

bool ShowAppleAlertDialog(HWND hwndParent, AppleAlertState& st) {
    return ShowAppleAlertResult(hwndParent, st) == 1;
}

void PerformFullUninstall(HWND hwndParent) {
    // Step 1: Apple-styled first confirmation dialog
    AppleAlertState step1;
    step1.winW = 412;
    step1.title = L"确定要卸载「声音锁」吗？";
    step1.cardLines = {
        L"1. 停止限幅并恢复系统原始音量",
        L"2. 清除本软件的全部注册表配置",
        L"3. 移除本软件的开机自启动项",
        L"4. 退出程序并删除当前程序本体"
    };
    step1.footnote = L"提示：仅删除当前程序本体，不会影响所在文件夹内的其他文件。";
    step1.btnCancelText = L"否";
    step1.btnConfirmText = L"是";
    step1.solidDangerConfirm = false;

    if (!ShowAppleAlertDialog(hwndParent, step1)) {
        return;
    }

    // Step 2: Apple-styled second (final) confirmation dialog
    AppleAlertState step2;
    step2.winW = 368;
    step2.title = L"再次确认卸载";
    step2.cardLines = {
        L"确认要彻底卸载「声音锁」并清除全部配置吗？",
        L"点击「确认卸载」后将自动删除程序，无法撤销。"
    };
    step2.btnCancelText = L"取消";
    step2.btnConfirmText = L"确认卸载";
    step2.solidDangerConfirm = true;

    if (!ShowAppleAlertDialog(hwndParent, step2)) {
        return;
    }

    g_app.uninstalling = true;

    // 1. Restore system volumes and disable limiter immediately
    if (g_app.audio && g_app.audio->IsEnabled()) {
        g_app.audio->SetEnabled(false);
        g_app.audio->RestoreSavedVolumes();
    }

    // 2. Wipe all registry keys and startup entry
    SettingsStore::CleanupAllRegistryData();

    // 3. Schedule clean self-deletion of SoundLock.exe after process exits
    wchar_t exePath[MAX_PATH] = {};
    if (GetModuleFileNameW(nullptr, exePath, MAX_PATH) > 0) {
        std::wstring cmd = L"/c ping 127.0.0.1 -n 3 >nul & del /f /q \"";
        cmd += exePath;
        cmd += L"\"";
        ShellExecuteW(nullptr, L"open", L"cmd.exe", cmd.c_str(), nullptr, SW_HIDE);
    }

    // 4. Close dialogs and exit main window cleanly (without re-saving registry)
    if (g_app.hwndSettings) {
        DestroyWindow(g_app.hwndSettings);
        g_app.hwndSettings = nullptr;
    }
    if (g_app.hwndAbout) {
        DestroyWindow(g_app.hwndAbout);
        g_app.hwndAbout = nullptr;
    }
    if (g_app.hwndMain) {
        DestroyWindow(g_app.hwndMain);
    }
}

LRESULT CALLBACK SettingsWndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    switch (msg) {
    case WM_CREATE:
        ApplyAppleWindowCorners(hwnd, true);
        SetTimer(hwnd, IDT_SETTINGS_ANIM, 16, nullptr);
        return 0;

    case WM_ERASEBKGND:
        return 1;

    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdc = BeginPaint(hwnd, &ps);
        RenderSettingsWindow(hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE: {
        int mx = static_cast<short>(LOWORD(lParam));
        int my = static_cast<short>(HIWORD(lParam));

        if (!g_setWin.trackingMouse) {
            TRACKMOUSEEVENT tme = {};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            g_setWin.trackingMouse = true;
        }

        int hit = HitTestSettings(mx, my);
        if (hit != g_setWin.hoverHit) {
            g_setWin.hoverHit = hit;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        g_setWin.trackingMouse = false;
        g_setWin.hoverHit = SHIT_NONE;
        if (GetCapture() != hwnd) {
            g_setWin.pressHit = SHIT_NONE;
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT) {
            POINT pt = {};
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            if (HitTestSettings(pt.x, pt.y) != SHIT_NONE) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_LBUTTONDOWN: {
        int mx = static_cast<short>(LOWORD(lParam));
        int my = static_cast<short>(HIWORD(lParam));
        SetFocus(hwnd);

        int hit = HitTestSettings(mx, my);
        if (hit == SHIT_NONE && my < SET_HEADER_H) {
            // Drag window by Apple title bar
            SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
            return 0;
        }

        if (hit == SHIT_DEV_DROP) {
            ShowDevicePopupMenu(hwnd);
            return 0;
        }
        if (hit == SHIT_MODE_DROP) {
            ShowModePopupMenu(hwnd);
            return 0;
        }

        if (hit != SHIT_NONE) {
            g_setWin.pressHit = hit;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_LBUTTONUP: {
        int mx = static_cast<short>(LOWORD(lParam));
        int my = static_cast<short>(HIWORD(lParam));
        int pressed = g_setWin.pressHit;
        g_setWin.pressHit = SHIT_NONE;
        if (GetCapture() == hwnd) {
            ReleaseCapture();
        }

        int hit = HitTestSettings(mx, my);
        if (pressed != SHIT_NONE && pressed == hit) {
            if (hit == SHIT_CLOSE) {
                DestroyWindow(hwnd);
                return 0;
            } else if (hit == SHIT_UNINSTALL) {
                PerformFullUninstall(hwnd);
                return 0;
            } else if (hit == SHIT_GITHUB_LINK) {
                ShellExecuteW(hwnd, L"open", GITHUB_REPO_URL, nullptr, nullptr, SW_SHOWNORMAL);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            } else if (hit == SHIT_MODE_GLOBAL) {
                g_setWin.draftActiveMode = (g_setWin.draftActiveMode == ACTIVE_GLOBAL) ? ACTIVE_OFF : ACTIVE_GLOBAL;
                CommitSettingsChange(hwnd);
                return 0;
            } else if (hit == SHIT_MODE_DYNAMIC) {
                g_setWin.draftActiveMode = (g_setWin.draftActiveMode == ACTIVE_DYNAMIC) ? ACTIVE_OFF : ACTIVE_DYNAMIC;
                CommitSettingsChange(hwnd);
                return 0;
            } else if (hit == SHIT_GAME_PICK) {
                InvalidateRect(hwnd, nullptr, FALSE);
                ShowRunningAppsPickerMenu(hwnd);
                return 0;
            } else if (hit == SHIT_GAME_BROWSE) {
                InvalidateRect(hwnd, nullptr, FALSE);
                BrowseGameExeFile(hwnd);
                return 0;
            } else if (hit >= SHIT_GAME_BASE && hit < SHIT_GAME_BASE + static_cast<int>(MAX_GAME_APPS)) {
                size_t idx = static_cast<size_t>(hit - SHIT_GAME_BASE);
                if (idx < g_setWin.draftGameApps.size()) {
                    g_setWin.draftGameApps.erase(g_setWin.draftGameApps.begin() + static_cast<ptrdiff_t>(idx));
                    CommitSettingsChange(hwnd);
                    RelayoutSettingsWindow(hwnd);
                    return 0;
                }
            } else if (hit == SHIT_OPT_0) {
                g_setWin.draftStartup = !g_setWin.draftStartup;
                CommitSettingsChange(hwnd);
                return 0;
            } else if (hit == SHIT_OPT_1) {
                g_setWin.draftAutoEnable = !g_setWin.draftAutoEnable;
                CommitSettingsChange(hwnd);
                return 0;
            } else if (hit == SHIT_OPT_2) {
                g_setWin.draftAlwaysOnTop = !g_setWin.draftAlwaysOnTop;
                CommitSettingsChange(hwnd);
                return 0;
            } else if (hit >= SHIT_CH_BASE && hit < SHIT_CH_BASE + static_cast<int>(MAX_CHANNELS)) {
                int ch = hit - SHIT_CH_BASE;
                g_setWin.draftChannels[ch] = !g_setWin.draftChannels[ch];
                CommitSettingsChange(hwnd);
                return 0;
            }
        }
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;
    }

    case WM_KEYDOWN:
        if (wParam == VK_ESCAPE) {
            DestroyWindow(hwnd);
            return 0;
        }
        return 0;

    case WM_TIMER:
        if (wParam == IDT_SETTINGS_ANIM) {
            bool moved = false;
            auto stepAnim = [&](float& cur, float target) {
                if (std::fabs(cur - target) > 0.005f) {
                    const float step = 0.20f;
                    if (cur < target) cur = std::min(target, cur + step);
                    else              cur = std::max(target, cur - step);
                    moved = true;
                }
            };
            stepAnim(g_setWin.globalAnim, (g_setWin.draftActiveMode == ACTIVE_GLOBAL) ? 1.0f : 0.0f);
            stepAnim(g_setWin.dynAnim,    (g_setWin.draftActiveMode == ACTIVE_DYNAMIC) ? 1.0f : 0.0f);
            stepAnim(g_setWin.optAnim[0], g_setWin.draftStartup ? 1.0f : 0.0f);
            stepAnim(g_setWin.optAnim[1], g_setWin.draftAutoEnable ? 1.0f : 0.0f);
            stepAnim(g_setWin.optAnim[2], g_setWin.draftAlwaysOnTop ? 1.0f : 0.0f);

            if (g_setWin.savedToastTick != 0) {
                DWORD elapsed = GetTickCount() - g_setWin.savedToastTick;
                if (elapsed >= SAVE_TOAST_HOLD_MS) {
                    moved = true;
                }
            }

            if (moved) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
        }
        return 0;

    case WM_CLOSE:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        KillTimer(hwnd, IDT_SETTINGS_ANIM);
        ReleaseSettingsBackBuffer();
        g_setWin.hoverHit = SHIT_NONE;
        g_setWin.pressHit = SHIT_NONE;
        g_setWin.trackingMouse = false;
        g_setWin.dropMenuOpen = false;
        g_setWin.modeMenuOpen = false;
        g_setWin.savedToastTick = 0;
        g_app.hwndSettings = nullptr;
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

void OpenAboutDialog() {
    if (g_app.hwndAbout && IsWindow(g_app.hwndAbout)) {
        ShowWindow(g_app.hwndAbout, SW_SHOW);
        SetForegroundWindow(g_app.hwndAbout);
        SetFocus(g_app.hwndAbout);
        return;
    }

    const int w = AppleAboutState::WIN_W;
    const int h = AppleAboutState::WIN_H;
    RECT work = {};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        GetWindowRect(GetDesktopWindow(), &work);
    }
    int x = work.left + ((work.right - work.left) - w) / 2;
    int y = work.top + ((work.bottom - work.top) - h) / 2;

    g_app.hwndAbout = CreateWindowExW(
        WS_EX_APPWINDOW,
        ABOUT_WIN_CLASS,
        L"关于 声音锁",
        WS_POPUP | WS_SYSMENU | WS_CLIPCHILDREN,
        x, y, w, h,
        nullptr, nullptr, g_app.hInst, nullptr);

    if (g_app.hwndAbout) {
        ShowWindow(g_app.hwndAbout, SW_SHOW);
        UpdateWindow(g_app.hwndAbout);
        SetForegroundWindow(g_app.hwndAbout);
        SetFocus(g_app.hwndAbout);
    }
}

void OpenSettingsDialog() {
    if (g_app.hwndSettings && IsWindow(g_app.hwndSettings)) {
        ShowWindow(g_app.hwndSettings, SW_SHOW);
        SetForegroundWindow(g_app.hwndSettings);
        SetFocus(g_app.hwndSettings);
        return;
    }

    LoadSettingsDraftFromApp(true);
    const int w = g_setWin.layout.winW;
    const int h = g_setWin.layout.winH;

    RECT work = {};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        GetWindowRect(GetDesktopWindow(), &work);
    }
    int x = work.left + ((work.right - work.left) - w) / 2;
    int y = work.top + ((work.bottom - work.top) - h) / 2;

    std::wstring winTitle = L"声音锁 v" + (g_app.versionStr.empty() ? std::wstring(L"1.6.0") : g_app.versionStr);
    g_app.hwndSettings = CreateWindowExW(
        WS_EX_APPWINDOW,
        SETTINGS_WIN_CLASS,
        winTitle.c_str(),
        WS_POPUP | WS_SYSMENU | WS_CLIPCHILDREN,
        x, y, w, h,
        nullptr, nullptr, g_app.hInst, nullptr);

    if (g_app.hwndSettings) {
        ShowWindow(g_app.hwndSettings, SW_SHOW);
        UpdateWindow(g_app.hwndSettings);
        SetForegroundWindow(g_app.hwndSettings);
        SetFocus(g_app.hwndSettings);
    }
}

void HandleAudioDeviceNotification(HWND hwnd, UINT msg, WPARAM wParam) {
    if (!g_app.audio) return;

    switch (msg) {
    case WM_APP_DEFAULT_CHANGED:
        if (!g_app.audio->SelectDefaultDevice()) return;
        break;

    case WM_APP_DEVICE_STATE:
        if (wParam == 1) {
            if (g_app.audio->IsEnabled()) {
                g_app.audio->RestoreSavedVolumes();
            }
            g_app.audio->ReleaseActiveDevice();
            if (!g_app.audio->UseDefaultDevice()) {
                g_app.audio->SetUseDefaultDevice(true);
                g_app.audio->SelectDefaultDevice();
            }
        }
        g_app.audio->RefreshDeviceList();
        break;

    case WM_APP_DEVICE_ADDED:
        g_app.audio->RefreshDeviceList();
        break;

    case WM_APP_DEVICE_REMOVED:
        if (wParam == 1) {
            if (g_app.audio->IsEnabled()) {
                g_app.audio->RestoreSavedVolumes();
            }
            g_app.audio->ReleaseActiveDevice();
        }
        g_app.audio->RefreshDeviceList();
        break;
    }

    SendMessageW(hwnd, WM_APP_REFRESH_DEVICES, 0, 0);
    SendMessageW(hwnd, WM_APP_REFRESH_CHANNELS, 0, 0);
}

void OnDestroyCleanup(HWND hwnd) {
    KillTimer(hwnd, IDT_MAIN_TIMER);

    if (g_app.hwndSettings && IsWindow(g_app.hwndSettings)) {
        DestroyWindow(g_app.hwndSettings);
        g_app.hwndSettings = nullptr;
    }
    if (g_app.hwndAbout && IsWindow(g_app.hwndAbout)) {
        DestroyWindow(g_app.hwndAbout);
        g_app.hwndAbout = nullptr;
    }

    if (g_app.audio && g_app.audio->IsEnabled()) {
        g_app.audio->RestoreSavedVolumes();
    }
    if (g_app.isVisible) {
        ShowWindow(hwnd, SW_HIDE);
        g_app.isVisible = false;
    }

    PersistSettings();

    Shell_NotifyIconW(NIM_DELETE, &g_app.nid);
    if (g_app.nid.hIcon) {
        DestroyIcon(g_app.nid.hIcon);
        g_app.nid.hIcon = nullptr;
    }

    if (g_app.hdcBack) {
        if (g_app.hBmpBackOld) SelectObject(g_app.hdcBack, g_app.hBmpBackOld);
        DeleteDC(g_app.hdcBack);
        g_app.hdcBack = nullptr;
    }
    if (g_app.hBmpBack)    { DeleteObject(g_app.hBmpBack);    g_app.hBmpBack = nullptr; }
    if (g_app.hBrushDlgBg) { DeleteObject(g_app.hBrushDlgBg); g_app.hBrushDlgBg = nullptr; }

    if (g_app.hMenuMain) {
        DestroyMenu(g_app.hMenuMain);
        g_app.hMenuMain = nullptr;
    }

    g_app.audio.reset();
    PostQuitMessage(0);
}

LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == g_app.wmTaskbarCreated && g_app.wmTaskbarCreated != 0) {
        AddTrayIcon(hwnd);
        return 0;
    }

    switch (msg) {
    case WM_CREATE: {
        ApplyAppleWindowCorners(hwnd, true);
        HICON hBig = LoadLargeIconRes(IDI_APP_ICON);
        HICON hSm  = LoadSmallIconRes(IDI_APP_ICON);
        if (hBig) SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(hBig));
        if (hSm)  SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(hSm));
        SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE);
        SetTimer(hwnd, IDT_MAIN_TIMER, 10, nullptr);
        return 0;
    }

    case WM_ERASEBKGND:
        return 1; // Fully double-buffered in WM_PAINT

    case WM_PAINT: {
        PAINTSTRUCT ps = {};
        HDC hdc = BeginPaint(hwnd, &ps);
        RenderMainWindow(hdc);
        EndPaint(hwnd, &ps);
        return 0;
    }

    case WM_MOUSEMOVE: {
        int mx = static_cast<short>(LOWORD(lParam));
        int my = static_cast<short>(HIWORD(lParam));

        if (!g_app.trackingMouse) {
            TRACKMOUSEEVENT tme = {};
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            TrackMouseEvent(&tme);
            g_app.trackingMouse = true;
        }

        if (g_app.draggingSlider) {
            SetSoundLevelFromSliderY(my);
            return 0;
        }

        bool newHoverGear      = PtInRectXY(RC_GEAR, mx, my);
        bool newHoverClose     = PtInRectXY(RC_MAIN_CLOSE, mx, my);
        bool newHoverSwitch    = PtInRectXY(RC_SWITCH, mx, my);
        bool newHoverSwitchDyn = PtInRectXY(RC_SWITCH_DYN, mx, my);
        bool newHoverSlider    = PtInRectXY(RC_SLIDER_HIT, mx, my);

        if (newHoverGear != g_app.hoverGear ||
            newHoverClose != g_app.hoverClose ||
            newHoverSwitch != g_app.hoverSwitch ||
            newHoverSwitchDyn != g_app.hoverSwitchDyn ||
            newHoverSlider != g_app.hoverSlider) {
            g_app.hoverGear = newHoverGear;
            g_app.hoverClose = newHoverClose;
            g_app.hoverSwitch = newHoverSwitch;
            g_app.hoverSwitchDyn = newHoverSwitchDyn;
            g_app.hoverSlider = newHoverSlider;
            InvalidateRect(hwnd, nullptr, FALSE);
        }
        return 0;
    }

    case WM_MOUSELEAVE:
        g_app.trackingMouse = false;
        g_app.hoverGear = false;
        g_app.pressGear = false;
        g_app.hoverClose = false;
        g_app.pressClose = false;
        g_app.hoverSwitch = false;
        g_app.hoverSwitchDyn = false;
        g_app.hoverSlider = false;
        InvalidateRect(hwnd, nullptr, FALSE);
        return 0;

    case WM_SETCURSOR:
        if (LOWORD(lParam) == HTCLIENT) {
            POINT pt = {};
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            if (PtInRectXY(RC_GEAR, pt.x, pt.y) ||
                PtInRectXY(RC_MAIN_CLOSE, pt.x, pt.y) ||
                PtInRectXY(RC_SWITCH, pt.x, pt.y) ||
                PtInRectXY(RC_SWITCH_DYN, pt.x, pt.y) ||
                PtInRectXY(RC_SLIDER_HIT, pt.x, pt.y)) {
                SetCursor(LoadCursorW(nullptr, IDC_HAND));
                return TRUE;
            }
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_LBUTTONDOWN: {
        int mx = static_cast<short>(LOWORD(lParam));
        int my = static_cast<short>(HIWORD(lParam));
        SetFocus(hwnd);

        if (PtInRectXY(RC_GEAR, mx, my)) {
            g_app.pressGear = true;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (PtInRectXY(RC_MAIN_CLOSE, mx, my)) {
            g_app.pressClose = true;
            SetCapture(hwnd);
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (PtInRectXY(RC_SLIDER_HIT, mx, my)) {
            g_app.draggingSlider = true;
            SetCapture(hwnd);
            SetSoundLevelFromSliderY(my);
            return 0;
        }
        if (PtInRectXY(RC_SWITCH, mx, my)) {
            ToggleGlobalSwitchFromMain();
            return 0;
        }
        if (PtInRectXY(RC_SWITCH_DYN, mx, my)) {
            ToggleDynamicSwitchFromMain();
            return 0;
        }
        // Allow dragging the main popup window smoothly from header or blank areas
        SendMessageW(hwnd, WM_NCLBUTTONDOWN, HTCAPTION, 0);
        return 0;
    }

    case WM_EXITSIZEMOVE:
        g_app.userDraggedPos = true;
        return 0;

    case WM_LBUTTONUP: {
        int mx = static_cast<short>(LOWORD(lParam));
        int my = static_cast<short>(HIWORD(lParam));
        if (g_app.draggingSlider) {
            g_app.draggingSlider = false;
            ReleaseCapture();
            TriggerLevelPill();
            PersistSettings();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        }
        if (g_app.pressGear) {
            g_app.pressGear = false;
            ReleaseCapture();
            InvalidateRect(hwnd, nullptr, FALSE);
            if (PtInRectXY(RC_GEAR, mx, my)) {
                OpenSettingsDialog();
            }
            return 0;
        }
        if (g_app.pressClose) {
            g_app.pressClose = false;
            ReleaseCapture();
            if (PtInRectXY(RC_MAIN_CLOSE, mx, my)) {
                // Turn off "始终显示主窗口" so user doesn't have to open Settings just to unpin
                if (g_app.settings.alwaysOnTop) {
                    g_app.settings.alwaysOnTop = false;
                    CheckMenuItem(g_app.hMenuSettings, 3, MF_BYPOSITION | MF_UNCHECKED);
                    SyncSettingsWindowFromApp();
                    PersistSettings();
                }
                ShowWindow(hwnd, SW_HIDE);
                g_app.isVisible = false;
                g_app.lastHideTick = GetTickCount();
                g_app.justShown = false;
                g_app.draggingSlider = false;
                g_app.hoverClose = false;
            } else {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        return 0;
    }

    case WM_MOUSEWHEEL: {
        int delta = GET_WHEEL_DELTA_WPARAM(wParam);
        int step = (delta > 0) ? 2 : -2;
        AdjustSoundLevelByDelta(step);
        return 0;
    }

    case WM_KEYDOWN:
        switch (wParam) {
        case VK_UP:     AdjustSoundLevelByDelta(1);  return 0;
        case VK_DOWN:   AdjustSoundLevelByDelta(-1); return 0;
        case VK_PRIOR:  AdjustSoundLevelByDelta(5);  return 0;
        case VK_NEXT:   AdjustSoundLevelByDelta(-5); return 0;
        case VK_SPACE:  ToggleGlobalSwitchFromMain(); return 0;
        case VK_ESCAPE:
            if (!g_app.settings.alwaysOnTop) {
                HideMainPopupOnDeactivate(hwnd);
            }
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_ACTIVATE:
        if (LOWORD(wParam) == WA_INACTIVE) {
            HideMainPopupOnDeactivate(hwnd);
        }
        return 0;

    case WM_COMMAND:
        if (LOWORD(wParam) == IDC_SETTINGS_BTN) {
            OpenSettingsDialog();
            return 0;
        }
        if (LOWORD(wParam) == IDC_TOGGLE_BTN) {
            ToggleGlobalSwitchFromMain();
            return 0;
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);

    case WM_TIMER:
        if (wParam == IDT_MAIN_TIMER) {
            // 300ms debounce for device format/property changes
            if (g_app.propChangePending && (GetTickCount() - g_app.propChangeTick) >= 300) {
                g_app.propChangePending = false;
                g_app.propChangeTick = 0;
                SendMessageW(hwnd, WM_APP_DEVICE_STATE, 0, 0);
            }

            // Core 10ms audio limiting tick
            if (g_app.audio) {
                g_app.audio->ProcessTick();
            }

            // Periodic 350ms foreground check for Dynamic Mode
            if (g_app.dynamicActive) {
                DWORD now = GetTickCount();
                if (now - g_app.lastGameCheckTick >= 350) {
                    g_app.lastGameCheckTick = now;
                    EvaluateGameAutoMode(false);
                }
            }

            // 3000ms auto re-enable after real external volume change
            if (g_app.reEnableTick > 0 && (GetTickCount() - g_app.reEnableTick) >= 3000) {
                g_app.reEnableTick = 0;
                if (g_app.dynamicActive) {
                    EvaluateGameAutoMode(true);
                } else if (g_app.audio && !g_app.audio->IsEnabled()) {
                    ToggleSoundLock();
                }
            }

            // Smooth Apple switch knob animation (Global & Dynamic switches)
            float targetGlobal = (!g_app.dynamicActive && g_app.audio && g_app.audio->IsEnabled()) ? 1.0f : 0.0f;
            float targetDyn    = g_app.dynamicActive ? 1.0f : 0.0f;
            bool animMoved = false;
            auto stepKnob = [&](float& pos, float target) {
                if (std::fabs(pos - target) > 0.005f) {
                    const float step = 0.16f;
                    if (pos < target) pos = std::min(target, pos + step);
                    else              pos = std::max(target, pos - step);
                    animMoved = true;
                }
            };
            stepKnob(g_app.switchAnimPos, targetGlobal);
            stepKnob(g_app.dynSwitchAnimPos, targetDyn);

            // Repaint at 50 FPS (every 20ms) or 100 FPS during active animations / fading pill
            if (g_app.isVisible && (animMoved || g_app.showLevelPill || g_app.paintToggle)) {
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            g_app.paintToggle = !g_app.paintToggle;
        }
        return 0;

    case WM_MENUCOMMAND: {
        HMENU hMenu = reinterpret_cast<HMENU>(lParam);
        UINT pos = static_cast<UINT>(wParam);

        if (hMenu == g_app.hMenuSettings && pos == 3) {
            g_app.settings.alwaysOnTop = !g_app.settings.alwaysOnTop;
            CheckMenuItem(hMenu, 3, MF_BYPOSITION | (g_app.settings.alwaysOnTop ? MF_CHECKED : MF_UNCHECKED));
            if (g_app.settings.alwaysOnTop) {
                ShowMainPopupAlwaysVisible();
            }
            SyncSettingsWindowFromApp();
            PersistSettings();
            return 0;
        }

        if (hMenu == g_app.hMenuDevices) {
            if (SwitchOutputDeviceByIndex(pos)) {
                SyncSettingsWindowFromApp();
            }
            return 0;
        }

        if (hMenu == g_app.hMenuChannels) {
            ToggleChannelByIndex(pos);
            SyncSettingsWindowFromApp();
            return 0;
        }

        if (hMenu == g_app.hMenuMode) {
            if (pos == 0 || pos == 1) {
                SwitchFilterMode(static_cast<FilterMode>(pos));
                SyncSettingsWindowFromApp();
            }
            return 0;
        }

        if (hMenu == g_app.hMenuMain) {
            if (pos == 1) {
                OpenAboutDialog();
                return 0;
            }
            if (pos == 2) {
                DestroyWindow(hwnd);
                return 0;
            }
        }
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }

    case WM_APP_SHOW_INSTANCE:
        if (!g_app.isVisible) {
            SetForegroundWindow(hwnd);
            SetFocus(hwnd);
            g_app.justShown = true;
            g_app.lastHideTick = 0;
            ShowWindow(hwnd, SW_SHOW);
        }
        UpdateWindow(hwnd);
        g_app.isVisible = true;
        return 0;

    case WM_APP_TRAY_ICON:
        if (lParam == WM_LBUTTONUP) {
            if (!g_app.userDraggedPos) {
                POINT pt = {};
                GetCursorPos(&pt);
                PositionPopupWindow(hwnd, pt.x, pt.y - 12);
            }
            ToggleMainPopupWindow(hwnd);
        } else if (lParam == WM_RBUTTONUP) {
            POINT pt = {};
            GetCursorPos(&pt);
            SetForegroundWindow(hwnd);
            TrackPopupMenu(g_app.hMenuMain, TPM_RIGHTALIGN | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd, nullptr);
            PostMessageW(hwnd, WM_NULL, 0, 0);
        }
        return 0;

    case WM_APP_REFRESH_CHANNELS:
        RebuildChannelsMenu();
        SyncSettingsWindowFromApp();
        return 0;

    case WM_APP_REFRESH_DEVICES:
        RebuildDevicesMenu();
        SyncSettingsWindowFromApp();
        return 0;

    case WM_APP_DEFAULT_CHANGED:
    case WM_APP_DEVICE_STATE:
    case WM_APP_DEVICE_ADDED:
    case WM_APP_DEVICE_REMOVED:
        HandleAudioDeviceNotification(hwnd, msg, wParam);
        return 0;

    case WM_APP_EXT_VOL_CHANGED:
        if (!g_app.uninstalling && g_app.audio && (g_app.audio->IsEnabled() || g_app.reEnableTick > 0)) {
            g_app.reEnableTick = GetTickCount();
            if (g_app.audio->IsEnabled()) {
                PauseSoundLockForExternalVolume();
            }
        }
        return 0;

    case WM_APP_PROP_CHANGED:
        if (!g_app.propChangePending) {
            g_app.propChangePending = true;
            g_app.propChangeTick = GetTickCount();
        }
        return 0;

    case WM_QUERYENDSESSION:
        return TRUE;

    case WM_CLOSE:
    case WM_ENDSESSION:
        DestroyWindow(hwnd);
        return 0;

    case WM_DESTROY:
        OnDestroyCleanup(hwnd);
        return 0;

    default:
        return DefWindowProcW(hwnd, msg, wParam, lParam);
    }
}

bool InitInstance(HINSTANCE hInst) {
    g_app.hInst = hInst;
    g_app.hBrushDlgBg = CreateSolidBrush(RGB(235, 235, 240)); // Soft Apple #EBEBF0

    HWND hwnd = CreateWindowExW(
        WS_EX_TOOLWINDOW, g_app.windowClass.c_str(), g_app.appTitle.c_str(),
        WS_POPUP, 0, 0, MAIN_WIN_W, MAIN_WIN_H,
        nullptr, nullptr, hInst, nullptr);
    if (!hwnd) return false;

    g_app.hwndMain = hwnd;

    g_app.audio = std::make_unique<AudioEngine>(hwnd);
    g_app.audio->RefreshDeviceList();
    SettingsStore::Load(g_app.settings);

    g_app.audio->SetSoundLevel(g_app.settings.soundLevel);
    g_app.audio->SetMode(static_cast<FilterMode>(g_app.settings.mode));
    g_app.audio->ApplyChannelMask(g_app.settings.channels);

    if (g_app.settings.deviceId.empty() || !g_app.audio->SelectDeviceById(g_app.settings.deviceId)) {
        g_app.audio->SetUseDefaultDevice(true);
        g_app.audio->SelectDefaultDevice();
    }

    g_app.wmTaskbarCreated = RegisterWindowMessageA("TaskbarCreated");

    RECT workArea = {};
    if (SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0)) {
        PositionPopupWindow(hwnd, workArea.right - MAIN_WIN_W / 2 - 12, workArea.bottom - 12);
    } else {
        PositionPopupWindow(hwnd, 0, 0);
    }

    g_app.baseTooltip = g_app.appTitle + L" " + g_app.versionStr;
    AddTrayIcon(hwnd);
    CreateTrayMenus();

    if (g_app.settings.firstRun == 0) {
        g_app.nid.uFlags |= NIF_INFO;
        wcsncpy(g_app.nid.szInfoTitle, g_app.appTitle.c_str(), ARRAYSIZE(g_app.nid.szInfoTitle) - 1);
        wcsncpy(g_app.nid.szInfo, g_app.balloonInfo.c_str(), ARRAYSIZE(g_app.nid.szInfo) - 1);
        Shell_NotifyIconW(NIM_MODIFY, &g_app.nid);
    }

    ShowWindow(hwnd, SW_HIDE);
    g_app.isVisible = false;
    UpdateWindow(hwnd);

    if (g_app.settings.autoEnable) {
        ApplyRuntimeActiveMode(g_app.settings.activeMode);
        g_app.switchAnimPos    = (g_app.settings.activeMode == ACTIVE_GLOBAL) ? 1.0f : 0.0f;
        g_app.dynSwitchAnimPos = (g_app.settings.activeMode == ACTIVE_DYNAMIC) ? 1.0f : 0.0f;
    } else {
        ApplyRuntimeActiveMode(ACTIVE_OFF);
        g_app.switchAnimPos = 0.0f;
        g_app.dynSwitchAnimPos = 0.0f;
    }

    if (g_app.settings.alwaysOnTop) {
        ShowMainPopupAlwaysVisible();
    }

    return true;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE /*hPrevInstance*/, LPWSTR /*lpCmdLine*/, int /*nCmdShow*/) {
    SetProcessDPIAware();

    GdiplusStartupInput gdiStartup;
    GdiplusStartup(&g_app.gdiplusToken, &gdiStartup, nullptr);

    INITCOMMONCONTROLSEX icex = {};
    icex.dwSize = sizeof(icex);
    icex.dwICC = ICC_BAR_CLASSES | ICC_LISTVIEW_CLASSES | ICC_STANDARD_CLASSES;
    InitCommonControlsEx(&icex);

    g_app.hInst       = hInstance;
    g_app.windowClass = LoadResString(IDS_WINDOW_CLASS);
    g_app.appTitle    = LoadResString(IDS_APP_TITLE);
    g_app.balloonInfo = LoadResString(IDS_BALLOON_INFO);
    g_app.versionStr  = LoadResString(IDS_VERSION);

    HANDLE hMutex = CreateMutexW(nullptr, FALSE, L"Local\\SoundLockEnhanced_SingleInstance");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND hExisting = FindWindowExW(nullptr, nullptr, g_app.windowClass.c_str(), nullptr);
        if (IsWindow(hExisting)) {
            SendMessageW(hExisting, WM_APP_SHOW_INSTANCE, 0, 0);
        }
        if (hMutex) CloseHandle(hMutex);
        GdiplusShutdown(g_app.gdiplusToken);
        return 0;
    }

    WNDCLASSEXW wcex = {};
    wcex.cbSize        = sizeof(WNDCLASSEXW);
    wcex.style         = CS_HREDRAW | CS_VREDRAW;
    wcex.lpfnWndProc   = WndProc;
    wcex.hInstance     = hInstance;
    wcex.hIcon         = LoadLargeIconRes(IDI_APP_ICON);
    wcex.hIconSm       = LoadSmallIconRes(IDI_APP_ICON);
    wcex.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wcex.hbrBackground = nullptr;
    wcex.lpszClassName = g_app.windowClass.c_str();
    RegisterClassExW(&wcex);

    WNDCLASSEXW wcexSet = {};
    wcexSet.cbSize        = sizeof(WNDCLASSEXW);
    wcexSet.style         = CS_HREDRAW | CS_VREDRAW;
    wcexSet.lpfnWndProc   = SettingsWndProc;
    wcexSet.hInstance     = hInstance;
    wcexSet.hIcon         = LoadLargeIconRes(IDI_APP_ICON);
    wcexSet.hIconSm       = LoadSmallIconRes(IDI_APP_ICON);
    wcexSet.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wcexSet.hbrBackground = nullptr;
    wcexSet.lpszClassName = SETTINGS_WIN_CLASS;
    RegisterClassExW(&wcexSet);

    WNDCLASSEXW wcexAlert = {};
    wcexAlert.cbSize        = sizeof(WNDCLASSEXW);
    wcexAlert.style         = CS_HREDRAW | CS_VREDRAW;
    wcexAlert.lpfnWndProc   = AppleAlertWndProc;
    wcexAlert.hInstance     = hInstance;
    wcexAlert.hIcon         = LoadLargeIconRes(IDI_APP_ICON);
    wcexAlert.hIconSm       = LoadSmallIconRes(IDI_APP_ICON);
    wcexAlert.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wcexAlert.hbrBackground = nullptr;
    wcexAlert.lpszClassName = ALERT_WIN_CLASS;
    RegisterClassExW(&wcexAlert);

    WNDCLASSEXW wcexPop = {};
    wcexPop.cbSize        = sizeof(WNDCLASSEXW);
    wcexPop.style         = CS_HREDRAW | CS_VREDRAW | CS_DROPSHADOW;
    wcexPop.lpfnWndProc   = AppleDropdownWndProc;
    wcexPop.hInstance     = hInstance;
    wcexPop.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wcexPop.hbrBackground = nullptr;
    wcexPop.lpszClassName = POPUP_WIN_CLASS;
    RegisterClassExW(&wcexPop);

    WNDCLASSEXW wcexAbout = {};
    wcexAbout.cbSize        = sizeof(WNDCLASSEXW);
    wcexAbout.style         = CS_HREDRAW | CS_VREDRAW;
    wcexAbout.lpfnWndProc   = AppleAboutWndProc;
    wcexAbout.hInstance     = hInstance;
    wcexAbout.hIcon         = LoadLargeIconRes(IDI_APP_ICON);
    wcexAbout.hIconSm       = LoadSmallIconRes(IDI_APP_ICON);
    wcexAbout.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wcexAbout.hbrBackground = nullptr;
    wcexAbout.lpszClassName = ABOUT_WIN_CLASS;
    RegisterClassExW(&wcexAbout);

    WNDCLASSEXW wcexPick = {};
    wcexPick.cbSize        = sizeof(WNDCLASSEXW);
    wcexPick.style         = CS_HREDRAW | CS_VREDRAW | CS_DBLCLKS;
    wcexPick.lpfnWndProc   = AppleProcPickerWndProc;
    wcexPick.hInstance     = hInstance;
    wcexPick.hIcon         = LoadLargeIconRes(IDI_APP_ICON);
    wcexPick.hIconSm       = LoadSmallIconRes(IDI_APP_ICON);
    wcexPick.hCursor       = LoadCursorW(nullptr, IDC_ARROW);
    wcexPick.hbrBackground = nullptr;
    wcexPick.lpszClassName = PROCPICK_WIN_CLASS;
    RegisterClassExW(&wcexPick);

    if (!InitInstance(hInstance)) {
        if (hMutex) CloseHandle(hMutex);
        GdiplusShutdown(g_app.gdiplusToken);
        return 0;
    }

    MSG msg = {};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }

    if (hMutex) CloseHandle(hMutex);
    GdiplusShutdown(g_app.gdiplusToken);
    return static_cast<int>(msg.wParam);
}
