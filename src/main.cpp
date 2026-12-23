// BetterAudioForWindows (beta) - tray app: stereo -> 5.1 upmix per app, with a live dashboard.
#include "server.h"
#include <objbase.h>
#include <shellapi.h>
#include <commctrl.h>

static const wchar_t* kVersion = L"0.4.0-beta";
static const wchar_t* kAppName = L"BetterAudioForWindows";
static const wchar_t* kWndClass = L"BetterAudioForWindowsTrayWnd";
static const wchar_t* kDevWndClass = L"BetterAudioForWindowsDevWnd";
// earlier name of this app (0.1.x); its autostart entry is moved over and a running copy is detected
static const wchar_t* kOldName = L"SurroundSwitch";
static bool g_dev = false;   // --dev: side-by-side test instance (own lock, no tray icon, no hotkey)
static const UINT WM_TRAY = WM_APP + 1, WM_SHOWDASH = WM_APP + 10;
static const UINT kTrayId = 1, kHotkeyId = 1;

static Engine g_engine;
static HttpServer g_server;
static HWND g_hwnd;
static UINT g_taskbarCreated;
static std::atomic<bool> g_dirty{false};
static bool g_hotkeyOk = false;
static int g_lastOnMode = MODE_AUTO;
static HICON g_iconOn, g_iconOff;
static std::wstring g_settingsPath;

// ------------------------------------------------------------------------------------------------
// settings file (data\settings.ini, next to the exe)
// ------------------------------------------------------------------------------------------------
static Settings LoadSettings() {
    Settings s;
    FILE* f = _wfopen(g_settingsPath.c_str(), L"r");
    if (!f) return s;
    char line[2048];
    bool seen[dsp::P_COUNT] = {}, haveVersion = false;
    while (fgets(line, sizeof line, f)) {
        std::string l = line; while (!l.empty() && (l.back() == '\n' || l.back() == '\r')) l.pop_back();
        size_t eq = l.find('='); if (eq == std::string::npos) continue;
        std::string k = l.substr(0, eq), v = l.substr(eq + 1);
        if (k == "mode") s.mode = std::max(0, std::min(2, atoi(v.c_str())));
        else if (k == "lastOnMode") g_lastOnMode = std::max(1, std::min(2, atoi(v.c_str())));
        else if (k == "preset") s.preset = v;
        else if (k == "target") s.targetId = U2W(v);
        else if (k == "sink") s.sinkId = U2W(v);
        else if (k == "hotkey") s.hotkey = v != "0";
        else if (k == "room") s.room.FromCsv(v);   // malformed text keeps the standard layout
        else if (k == "version") haveVersion = true;
        else if (k == "userpreset") {       // id|name|value,value,... in parameter order
            size_t a = v.find('|'), b = a == std::string::npos ? a : v.find('|', a + 1);
            if (b == std::string::npos || a == 0 || b == a + 1 || s.userPresets.size() >= kMaxUserPresets) continue;
            UserPreset u; u.id = v.substr(0, a); u.name = v.substr(a + 1, b - a - 1); dsp::DefaultParams(u.v);
            const char* p = v.c_str() + b + 1;
            for (int i = 0; i < dsp::P_COUNT && *p; i++) { char* e; float x = strtof(p, &e); if (e == p) break; u.v[i] = dsp::ClampParam(i, x); p = *e == ',' ? e + 1 : e; }
            s.userPresets.push_back(u);
        }
        else if (k.rfind("p.", 0) == 0) { for (int i = 0; i < dsp::P_COUNT; i++) if (k.substr(2) == dsp::kParams[i].id) { s.params[i] = dsp::ClampParam(i, (float)atof(v.c_str())); seen[i] = true; } }
        else if (k.rfind("rule.", 0) == 0) { int r = atoi(v.c_str()); if (r == RULE_ON || r == RULE_OFF) s.rules[Lower(k.substr(5))] = r; }
    }
    fclose(f);
    if (const dsp::Preset* pr = dsp::FindPreset(s.preset.c_str())) {
        // settings added in a later version start at the preset's value
        for (int i = 0; i < dsp::P_COUNT; i++) if (!seen[i]) s.params[i] = pr->v[i];
        // 0.1.x files (no version line): bass management changed in 0.2.0 (small fronts, subwoofer gets
        // the sum, flat presets), so the old bass values are replaced by the preset's new ones once
        if (!haveVersion) {
            for (int i : {dsp::P_LFE, dsp::P_BASS, dsp::P_BASSF, dsp::P_PUNCH, dsp::P_REDIRECT}) s.params[i] = pr->v[i];
            Log("app: settings from 0.1.x, bass settings reset to the %s preset's natural defaults", pr->name);
        }
    }
    return s;
}

static void SaveSettings() {
    Settings s = g_engine.GetSettings();
    std::wstring tmp = g_settingsPath + L".tmp";
    FILE* f = _wfopen(tmp.c_str(), L"w");
    if (!f) return;
    fprintf(f, "# BetterAudioForWindows settings (written automatically)\nversion=%s\nmode=%d\nlastOnMode=%d\npreset=%s\ntarget=%s\nsink=%s\nhotkey=%d\n",
            W2U(kVersion).c_str(), s.mode, g_lastOnMode, s.preset.c_str(), W2U(s.targetId).c_str(), W2U(s.sinkId).c_str(), s.hotkey ? 1 : 0);
    fprintf(f, "# room = width,depth,compensation,seatX,seatY, then x,y for FL FR C LFE RL RR (metres)\nroom=%s\n", s.room.ToCsv().c_str());
    for (int i = 0; i < dsp::P_COUNT; i++) fprintf(f, "p.%s=%g\n", dsp::kParams[i].id, s.params[i]);
    for (auto& u : s.userPresets) {
        fprintf(f, "userpreset=%s|%s|", u.id.c_str(), u.name.c_str());
        for (int i = 0; i < dsp::P_COUNT; i++) fprintf(f, "%s%g", i ? "," : "", u.v[i]);
        fputc('\n', f);
    }
    for (auto& r : s.rules) fprintf(f, "rule.%s=%d\n", r.first.c_str(), r.second);
    bool ok = !ferror(f);
    if (fclose(f) != 0 || !ok) { Log("app: could not write settings (disk full?), keeping the old file"); return; }
    MoveFileExW(tmp.c_str(), g_settingsPath.c_str(), MOVEFILE_REPLACE_EXISTING);
}

// ------------------------------------------------------------------------------------------------
// theme + autostart
// ------------------------------------------------------------------------------------------------
static std::string Hex(DWORD rgb) { char b[8]; snprintf(b, sizeof b, "#%02x%02x%02x", GetRValue(rgb), GetGValue(rgb), GetBValue(rgb)); return b; }

static std::string ThemeJson() {
    // AccentPalette: 8 RGBA entries (light3, light2, light1, accent, dark1, dark2, dark3, -)
    BYTE pal[32] = {}; DWORD sz = sizeof pal;
    bool havePal = RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent", L"AccentPalette", RRF_RT_REG_BINARY, nullptr, pal, &sz) == ERROR_SUCCESS && sz >= 28;
    auto c = [&](int i, DWORD fallback) { return havePal ? Hex(RGB(pal[4 * i], pal[4 * i + 1], pal[4 * i + 2])) : Hex(fallback); };
    DWORD light = 1; sz = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &sz);
    return "\"accent\":" + JStr(c(3, RGB(0, 120, 212))) + ",\"accentLight1\":" + JStr(c(2, RGB(0, 145, 248))) + ",\"accentLight2\":" + JStr(c(1, RGB(76, 194, 255))) +
           ",\"accentLight3\":" + JStr(c(0, RGB(153, 235, 255))) + ",\"accentDark1\":" + JStr(c(4, RGB(0, 95, 184))) + ",\"accentDark2\":" + JStr(c(5, RGB(0, 72, 158))) +
           ",\"dark\":" + (light ? "false" : "true");
}

static const wchar_t* kRunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
static bool AutostartEnabled() {
    wchar_t v[1024]; DWORD sz = sizeof v;
    return RegGetValueW(HKEY_CURRENT_USER, kRunKey, kAppName, RRF_RT_REG_SZ, nullptr, v, &sz) == ERROR_SUCCESS;
}
static void SetAutostart(bool on) {
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) != ERROR_SUCCESS) return;
    if (on) {
        wchar_t exe[MAX_PATH]; GetModuleFileNameW(nullptr, exe, MAX_PATH);
        std::wstring cmd = L"\"" + std::wstring(exe) + L"\" --no-dashboard";
        RegSetValueExW(k, kAppName, 0, REG_SZ, (const BYTE*)cmd.c_str(), (DWORD)((cmd.size() + 1) * sizeof(wchar_t)));
    } else RegDeleteValueW(k, kAppName);
    RegCloseKey(k);
}
// 0.1.x registered itself under the old name. If that entry exists, replace it with one for this exe.
static void MigrateAutostart() {
    wchar_t v[1024]; DWORD sz = sizeof v;
    if (RegGetValueW(HKEY_CURRENT_USER, kRunKey, kOldName, RRF_RT_REG_SZ, nullptr, v, &sz) != ERROR_SUCCESS) return;
    SetAutostart(true);
    HKEY k;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &k) == ERROR_SUCCESS) { RegDeleteValueW(k, kOldName); RegCloseKey(k); }
    Log("app: moved Start with Windows over from the old SurroundSwitch entry");
}

static std::string AppJson() {
    return "{\"version\":" + JStrW(kVersion) + "," + ThemeJson() + ",\"autostart\":" + (AutostartEnabled() ? "true" : "false") +
           ",\"hotkey\":\"Ctrl+Alt+U\",\"hotkeyOk\":" + (g_hotkeyOk ? "true" : "false") + "}";
}

// ------------------------------------------------------------------------------------------------
// tray icon (drawn at runtime: a listener ring with five satellites)
// ------------------------------------------------------------------------------------------------
// Logo colours: the blue-to-purple of the BetterAudioForWindows logo, darker on a light taskbar so
// the glyph keeps >= 3:1 contrast. Upmix on = full colour; off = dimmed grey.
static HICON MakeIcon(bool on) {
    const int S = std::max(16, GetSystemMetrics(SM_CXSMICON)), SS = 4;   // exact size: no blurry rescaling at 125/150 %
    DWORD light = 0, sz = sizeof light;
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", L"SystemUsesLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &sz);
    const float c0[3] = {light ? 0.f : 43.f, light ? 110.f : 176.f, light ? 200.f : 255.f};    // blue (left)
    const float c1[3] = {light ? 112.f : 160.f, light ? 52.f : 96.f, light ? 214.f : 255.f};   // purple (right)
    const float fg = light ? 32.f : 240.f;
    BITMAPV5HEADER bi = {}; bi.bV5Size = sizeof bi; bi.bV5Width = S; bi.bV5Height = -S; bi.bV5Planes = 1; bi.bV5BitCount = 32; bi.bV5Compression = BI_BITFIELDS;
    bi.bV5RedMask = 0x00FF0000; bi.bV5GreenMask = 0x0000FF00; bi.bV5BlueMask = 0x000000FF; bi.bV5AlphaMask = 0xFF000000;
    void* bits = nullptr; HDC dc = GetDC(nullptr);
    HBITMAP color = CreateDIBSection(dc, (BITMAPINFO*)&bi, DIB_RGB_COLORS, &bits, nullptr, 0);
    ReleaseDC(nullptr, dc);
    HBITMAP mask = CreateBitmap(S, S, 1, 1, nullptr);
    DWORD* px = (DWORD*)bits;
    const float sc = S / 32.f;
    struct Dot { float x, y, r; };
    // a listener ring with five satellites and a centre: the logo's speaker arc, reduced to what reads at 16 px
    const Dot dots[] = {{16, 4.5f, 3.2f}, {5, 9, 3.2f}, {27, 9, 3.2f}, {6, 25, 3.2f}, {26, 25, 3.2f}, {16, 17, 4.2f}};
    for (int y = 0; y < S; y++) for (int x = 0; x < S; x++) {
        float cov = 0;
        for (int sy = 0; sy < SS; sy++) for (int sx = 0; sx < SS; sx++) {
            float fx = (x + (sx + 0.5f) / SS) / sc, fy = (y + (sy + 0.5f) / SS) / sc;
            float d = sqrtf((fx - 16) * (fx - 16) + (fy - 17) * (fy - 17));
            bool hit = d > 8.f && d < 10.2f;
            for (auto& dd : dots) if (sqrtf((fx - dd.x) * (fx - dd.x) + (fy - dd.y) * (fy - dd.y)) < dd.r) hit = true;
            if (hit) cov += 1;
        }
        cov /= SS * SS;
        float t = (x + 0.5f) / S, col[3];
        for (int k = 0; k < 3; k++) col[k] = on ? c0[k] + (c1[k] - c0[k]) * t : fg;
        float a = cov * (on ? 1.f : 0.55f);
        BYTE A = (BYTE)(a * 255);
        // premultiplied
        px[y * S + x] = ((DWORD)A << 24) | ((DWORD)std::min(255.f, col[0] * a) << 16) | ((DWORD)std::min(255.f, col[1] * a) << 8) | (DWORD)std::min(255.f, col[2] * a);
    }
    ICONINFO ii = {}; ii.fIcon = TRUE; ii.hbmColor = color; ii.hbmMask = mask;
    HICON ic = CreateIconIndirect(&ii);
    DeleteObject(color); DeleteObject(mask);
    return ic;
}

static void UpdateTray(bool add = false) {
    if (g_dev) return;
    NOTIFYICONDATAW nid = {}; nid.cbSize = sizeof nid; nid.hWnd = g_hwnd; nid.uID = kTrayId;
    nid.uFlags = NIF_ICON | NIF_TIP | NIF_MESSAGE; nid.uCallbackMessage = WM_TRAY;
    int mode = g_engine.Mode();
    nid.hIcon = mode == MODE_OFF ? g_iconOff : g_iconOn;
    static const wchar_t* kModes[] = {L"Off", L"Auto", L"Always"};
    int n = g_engine.UpmixingCount();
    std::wstring tip = std::wstring(kAppName) + L" - " + kModes[mode] + L" \u00b7 " + U2W(g_engine.PresetName());
    if (mode != MODE_OFF) tip += L" \u00b7 " + std::to_wstring(n) + (n == 1 ? L" app upmixing" : L" apps upmixing");
    wcsncpy_s(nid.szTip, tip.c_str(), _TRUNCATE);
    static std::wstring shownTip; static HICON shownIcon;
    if (!add && tip == shownTip && nid.hIcon == shownIcon) return;
    shownTip = tip; shownIcon = nid.hIcon;
    Shell_NotifyIconW(add ? NIM_ADD : NIM_MODIFY, &nid);
}

// Taskbar theme changed: redraw the glyph in the matching colours.
static void RefreshIcons() {
    HICON on = g_iconOn, off = g_iconOff;
    g_iconOn = MakeIcon(true); g_iconOff = MakeIcon(false);
    UpdateTray();
    if (on) DestroyIcon(on);
    if (off) DestroyIcon(off);
}

static void Balloon(const std::wstring& title, const std::wstring& text) {
    NOTIFYICONDATAW nid = {}; nid.cbSize = sizeof nid; nid.hWnd = g_hwnd; nid.uID = kTrayId;
    nid.uFlags = NIF_INFO; nid.dwInfoFlags = NIIF_INFO | NIIF_NOSOUND;
    wcsncpy_s(nid.szInfoTitle, title.c_str(), _TRUNCATE); wcsncpy_s(nid.szInfo, text.c_str(), _TRUNCATE);
    Shell_NotifyIconW(NIM_MODIFY, &nid);
}

// ------------------------------------------------------------------------------------------------
// dashboard window (Edge in app mode, separate profile, so it looks like a native window)
// ------------------------------------------------------------------------------------------------
static BOOL CALLBACK FindDash(HWND h, LPARAM lp) {
    wchar_t cls[64], title[128];
    GetClassNameW(h, cls, 64); GetWindowTextW(h, title, 128);
    // the app window's title is exactly the page title; browser tabs have more text after it
    if (wcscmp(cls, L"Chrome_WidgetWin_1") || wcscmp(title, kAppName) || !IsWindowVisible(h)) return TRUE;
    DWORD pid = 0; GetWindowThreadProcessId(h, &pid);
    wchar_t exe[MAX_PATH] = {}; DWORD n = MAX_PATH;
    HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
    if (p) { QueryFullProcessImageNameW(p, 0, exe, &n); CloseHandle(p); }
    std::wstring e = LowerW(exe);
    if (e.size() < 10 || e.compare(e.size() - 10, 10, L"msedge.exe") != 0) return TRUE;
    *(HWND*)lp = h; return FALSE;
}

static void OpenDashboard() {
    static ULONGLONG lastOpen = 0;
    ULONGLONG now = GetTickCount64();
    HWND found = nullptr; EnumWindows(FindDash, (LPARAM)&found);
    if (found && (g_engine.Viewers() > 0 || now - lastOpen < 5000)) { if (IsIconic(found)) ShowWindow(found, SW_RESTORE); SetForegroundWindow(found); return; }
    // left over from an earlier run: its access token is no longer valid, so replace it
    if (found) PostMessageW(found, WM_CLOSE, 0, 0);
    lastOpen = now;
    std::wstring url = U2W(g_server.Url());
    wchar_t edge[MAX_PATH] = {}; DWORD sz = sizeof edge;
    bool haveEdge = RegGetValueW(HKEY_LOCAL_MACHINE, L"SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\App Paths\\msedge.exe", nullptr, RRF_RT_REG_SZ, nullptr, edge, &sz) == ERROR_SUCCESS
                    && GetFileAttributesW(edge) != INVALID_FILE_ATTRIBUTES;
    if (haveEdge) {
        std::wstring profile = DataDir() + L"\\dashboard-profile";
        std::wstring args = L"--app=" + url + L" --user-data-dir=\"" + profile + L"\" --window-size=1320,880 --no-first-run --no-default-browser-check --disable-sync --disable-extensions";
        if ((INT_PTR)ShellExecuteW(nullptr, L"open", edge, args.c_str(), nullptr, SW_SHOWNORMAL) > 32) return;
    }
    ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

// ------------------------------------------------------------------------------------------------
// window procedure
// ------------------------------------------------------------------------------------------------
enum { ID_OPEN = 100, ID_MODE0 = 110, ID_MODE1, ID_MODE2, ID_BYPASS = 120, ID_AUTOSTART = 130, ID_EXIT = 140, ID_PRESET0 = 200, ID_USERPRESET0 = 300 };

static void SetModeUi(int m) {
    if (m != MODE_OFF) g_lastOnMode = m;
    g_engine.SetMode(m);
    UpdateTray();
}

static void ShowMenu() {
    Settings s = g_engine.GetSettings();
    HMENU m = CreatePopupMenu(), pm = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, ID_OPEN, L"Open dashboard");
    SetMenuDefaultItem(m, ID_OPEN, FALSE);
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (s.mode == MODE_OFF ? MF_CHECKED : 0), ID_MODE0, L"Upmix off");
    AppendMenuW(m, MF_STRING | (s.mode == MODE_AUTO ? MF_CHECKED : 0), ID_MODE1, L"Auto (media apps)");
    AppendMenuW(m, MF_STRING | (s.mode == MODE_ALWAYS ? MF_CHECKED : 0), ID_MODE2, L"Always (every app)");
    const std::string cur = s.preset;
    for (int i = 0; i < dsp::kPresetCount; i++) AppendMenuW(pm, MF_STRING | (s.preset == dsp::kPresets[i].id ? MF_CHECKED : 0), ID_PRESET0 + i, U2W(dsp::kPresets[i].name).c_str());
    if (!s.userPresets.empty()) AppendMenuW(pm, MF_SEPARATOR, 0, nullptr);
    for (size_t i = 0; i < s.userPresets.size(); i++) {
        std::wstring label; for (wchar_t c : U2W(s.userPresets[i].name)) { label += c; if (c == L'&') label += c; }
        AppendMenuW(pm, MF_STRING | (cur == s.userPresets[i].id ? MF_CHECKED : 0), ID_USERPRESET0 + (UINT)i, label.c_str());
    }
    AppendMenuW(m, MF_POPUP, (UINT_PTR)pm, L"Preset");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (AutostartEnabled() ? MF_CHECKED : 0), ID_AUTOSTART, L"Start with Windows");
    AppendMenuW(m, MF_STRING, ID_EXIT, L"Exit");
    POINT pt; GetCursorPos(&pt);
    SetForegroundWindow(g_hwnd);
    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, g_hwnd, nullptr);
    PostMessageW(g_hwnd, WM_NULL, 0, 0);
    DestroyMenu(m);
    if (cmd == ID_OPEN) OpenDashboard();
    else if (cmd >= ID_MODE0 && cmd <= ID_MODE2) SetModeUi(cmd - ID_MODE0);
    else if (cmd >= ID_PRESET0 && cmd < ID_PRESET0 + dsp::kPresetCount) { g_engine.ApplyPreset(dsp::kPresets[cmd - ID_PRESET0].id); UpdateTray(); }
    else if (cmd >= ID_USERPRESET0 && cmd < ID_USERPRESET0 + (int)s.userPresets.size()) { g_engine.ApplyPreset(s.userPresets[cmd - ID_USERPRESET0].id); UpdateTray(); }
    else if (cmd == ID_AUTOSTART) SetAutostart(!AutostartEnabled());
    else if (cmd == ID_EXIT) DestroyWindow(g_hwnd);
}

static LRESULT CALLBACK WndProc(HWND h, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == g_taskbarCreated && g_taskbarCreated) { UpdateTray(true); return 0; }
    switch (msg) {
    case WM_TRAY:
        if (LOWORD(lp) == WM_LBUTTONUP) OpenDashboard();
        else if (LOWORD(lp) == WM_RBUTTONUP || LOWORD(lp) == WM_CONTEXTMENU) ShowMenu();
        return 0;
    case WM_SHOWDASH: OpenDashboard(); return 0;
    case WM_HOTKEY:
        if (wp == kHotkeyId) {
            int m = g_engine.Mode();
            SetModeUi(m == MODE_OFF ? g_lastOnMode : MODE_OFF);
            Balloon(kAppName, g_engine.Mode() == MODE_OFF ? L"Upmix off" : (g_engine.Mode() == MODE_AUTO ? L"Upmix on (Auto)" : L"Upmix on (Always)"));
        }
        return 0;
    case WM_TIMER:
        UpdateTray();
        if (g_dirty.exchange(false)) SaveSettings();
        return 0;
    case WM_SETTINGCHANGE:
        if (lp && !wcscmp((const wchar_t*)lp, L"ImmersiveColorSet")) { RefreshIcons(); g_engine.stateVersion++; }
        break;
    case WM_DPICHANGED: case WM_DISPLAYCHANGE: RefreshIcons(); break;
    case WM_ENDSESSION:      // sign-out or shutdown: Windows ends the process without WM_DESTROY
        if (wp) { SaveSettings(); Log("app: Windows session ending"); }
        return 0;
    case WM_DESTROY:
        KillTimer(h, 1);
        if (g_hotkeyOk) UnregisterHotKey(h, kHotkeyId);
        { NOTIFYICONDATAW nid = {}; nid.cbSize = sizeof nid; nid.hWnd = h; nid.uID = kTrayId; Shell_NotifyIconW(NIM_DELETE, &nid); }
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(h, msg, wp, lp);
}

int WINAPI wWinMain(HINSTANCE inst, HINSTANCE, LPWSTR, int) {
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    int argc = 0; LPWSTR* argv = CommandLineToArgvW(GetCommandLineW(), &argc);
    for (int i = 1; i < argc; i++) if (std::wstring(argv[i]) == L"--dev") g_dev = true;
    const wchar_t* wndClass = g_dev ? kDevWndClass : kWndClass;
    // a running 0.1.x copy (old name) would upmix the same apps a second time
    if (!g_dev) {
        HANDLE old = OpenMutexW(SYNCHRONIZE, FALSE, L"Local\\SurroundSwitch.Beta");
        if (old) {
            CloseHandle(old); LocalFree(argv);
            MessageBoxW(nullptr, L"The previous version (SurroundSwitch) is still running.\n\nQuit it from its tray icon (Exit), then start BetterAudioForWindows again.", kAppName, MB_ICONINFORMATION);
            return 0;
        }
    }
    HANDLE mtx = CreateMutexW(nullptr, TRUE, g_dev ? L"Local\\BetterAudioForWindows.Dev" : L"Local\\BetterAudioForWindows");
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        HWND other = FindWindowW(wndClass, nullptr);
        if (other) PostMessageW(other, WM_SHOWDASH, 0, 0);
        LocalFree(argv);
        return 0;
    }
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);

    bool openDash = true; int port = 47811;
    std::wstring targetMatch, sinkMatch; bool out71 = false;
    for (int i = 1; i < argc; i++) {
        std::wstring a = argv[i];
        if (a == L"--no-dashboard") openDash = false;
        else if (a == L"--target" && i + 1 < argc) targetMatch = argv[++i];
        else if (a == L"--sink" && i + 1 < argc) sinkMatch = argv[++i];
        else if (a == L"--out71") out71 = true;
        else if (a == L"--port" && i + 1 < argc) port = _wtoi(argv[++i]);
    }
    LocalFree(argv);

    g_settingsPath = DataDir() + L"\\settings.ini";
    Settings s = LoadSettings();
    s.targetMatch = targetMatch; s.sinkMatch = sinkMatch; s.force71 = out71; s.sinkTest = g_dev;
    if (s.mode != MODE_OFF) g_lastOnMode = s.mode;
    Log("app: starting %s", W2U(kVersion).c_str());

    if (!g_dev) MigrateAutostart();
    g_engine.onSettingsChanged = [] { g_dirty = true; };
    g_engine.SetDemoDir(ExeDir() + L"\\demo");
    g_engine.Start(s);

    g_server.appJson = AppJson;
    g_server.onCommand = [](const std::map<std::string, std::string>& q) {
        auto it = q.find("op"); if (it == q.end()) return false;
        if (it->second == "autostart") { auto v = q.find("v"); SetAutostart(v != q.end() && v->second == "1"); g_engine.stateVersion++; return true; }
        if (it->second == "mode") { auto v = q.find("v"); int m = v == q.end() ? 1 : atoi(v->second.c_str()); if (m != MODE_OFF) g_lastOnMode = m; return false; }
        return false;
    };
    std::wstring ui = ExeDir() + L"\\ui";
    if (!g_server.Start(&g_engine, ui, port)) {
        MessageBoxW(nullptr, L"BetterAudioForWindows could not start its local dashboard server.", kAppName, MB_ICONERROR);
    } else {
        FILE* f = _wfopen((DataDir() + L"\\dashboard-url.txt").c_str(), L"w");
        if (f) { fprintf(f, "%s\n", g_server.Url().c_str()); fclose(f); }
    }

    WNDCLASSW wc = {}; wc.lpfnWndProc = WndProc; wc.hInstance = inst; wc.lpszClassName = wndClass;
    RegisterClassW(&wc);
    g_hwnd = CreateWindowW(wndClass, kAppName, 0, 0, 0, 0, 0, nullptr, nullptr, inst, nullptr);
    g_taskbarCreated = RegisterWindowMessageW(L"TaskbarCreated");
    g_iconOn = MakeIcon(true); g_iconOff = MakeIcon(false);
    UpdateTray(true);
    if (!g_dev) g_hotkeyOk = RegisterHotKey(g_hwnd, kHotkeyId, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, 'U') != 0;
    if (g_dev) Log("app: --dev instance (no tray icon, no hotkey)");
    SetTimer(g_hwnd, 1, 1000, nullptr);
    if (openDash) OpenDashboard();

    MSG msg;
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) { TranslateMessage(&msg); DispatchMessageW(&msg); }

    SaveSettings();
    g_server.Stop();
    g_engine.Stop();
    Log("app: exited cleanly");
    CoUninitialize();
    ReleaseMutex(mtx); CloseHandle(mtx);
    return 0;
}
