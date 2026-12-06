#pragma once

// Icons
#define IDI_APP_ICON            103
#define IDI_TRAY_UNLOCKED       104
#define IDI_TRAY_LOCKED         120
#define IDI_LOGO_3APPES         153

// Bitmaps
#define IDB_GEAR                149
#define IDB_HEADER              150
#define IDB_TOGGLE_ON           151
#define IDB_TOGGLE_OFF          152

// Dialogs
#define IDD_ABOUT               136
#define IDD_SETTINGS            141

// Main window child control IDs
#define IDC_TRACKBAR            106
#define IDC_TOGGLE_BTN          107
#define IDC_SETTINGS_BTN        140

// About dialog control IDs
#define IDC_ABOUT_DEVLINK       137
#define IDC_ABOUT_PRODLINK      138
#define IDC_ABOUT_EULALINK      139

// Settings dialog control IDs
#define IDC_COMBO_MODE          142
#define IDC_COMBO_DEVICE        143
#define IDC_LIST_CHANNELS       144
#define IDC_CHK_STARTUP         146
#define IDC_CHK_AUTOENABLE      147
#define IDC_CHK_ALWAYSONTOP     148
#define IDC_BTN_UNINSTALL       155

// String table IDs
#define IDS_APP_TITLE           101
#define IDS_WINDOW_CLASS        102
#define IDS_BALLOON_INFO        110
#define IDS_ENABLED             111
#define IDS_SOUND_LEVEL         112
#define IDS_VERSION             119
#define IDS_FILTER_PER_CHANNEL  125
#define IDS_FILTER_MASTER       126
#define IDS_MENU_FILTER_MODE    127
#define IDS_MENU_CHANNELS       128
#define IDS_MENU_DEVICE         129
#define IDS_MENU_STARTUP        130
#define IDS_MENU_AUTOENABLE     131
#define IDS_MENU_ALWAYSONTOP    132
#define IDS_MENU_SETTINGS       133
#define IDS_MENU_ABOUT          134
#define IDS_MENU_EXIT           135

// Custom window messages (exact match to original)
#define WM_APP_SHOW_INSTANCE    (WM_USER + 1)   // 0x401
#define WM_APP_TRAY_ICON        (WM_USER + 2)   // 0x402
#define WM_APP_REFRESH_CHANNELS (WM_USER + 3)   // 0x403
#define WM_APP_REFRESH_DEVICES  (WM_USER + 4)   // 0x404
#define WM_APP_DEFAULT_CHANGED  (WM_USER + 5)   // 0x405
#define WM_APP_DEVICE_STATE     (WM_USER + 6)   // 0x406
#define WM_APP_DEVICE_ADDED     (WM_USER + 7)   // 0x407
#define WM_APP_DEVICE_REMOVED   (WM_USER + 8)   // 0x408
#define WM_APP_EXT_VOL_CHANGED  (WM_USER + 9)   // 0x409
#define WM_APP_PROP_CHANGED     (WM_USER + 10)  // 0x40a

// Tray icon ID
#define ID_TRAY_ICON            113             // 0x71

// Timer ID
#define IDT_MAIN_TIMER          1
