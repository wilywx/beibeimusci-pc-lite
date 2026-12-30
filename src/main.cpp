// 入口：窗口、消息循环、托盘、快捷键。
#include "common.h"

#include <windowsx.h>
#include <shellapi.h>
#include <cstdio>
#include <cwchar>

#define WM_APP_TRAY (WM_APP + 2)
#define ID_TRAY_SHOW 1
#define ID_TRAY_QUIT 2

static NOTIFYICONDATAW g_nid;
static bool g_trayAdded = false;
static bool g_trayPlaying = false;
static bool g_quitting = false;   // true：WM_CLOSE 直接退出（托盘菜单退出 / 自测模式）
static HICON g_trayIcon = nullptr;

// 32x32 自绘托盘图标：圆 + 白色播放三角，圆外透明；playing=true 亮蓝，否则暗蓝
static HICON MakeTrayIcon(bool playing) {
    const int S = 32;
    HDC scr = GetDC(NULL);
    HDC cdc = CreateCompatibleDC(scr);
    HBITMAP color = CreateCompatibleBitmap(scr, S, S);
    HDC mdc = CreateCompatibleDC(scr);
    HBITMAP mask = CreateBitmap(S, S, 1, 1, NULL);
    ReleaseDC(NULL, scr);
    if (!cdc || !color || !mdc || !mask) {
        if (cdc) DeleteDC(cdc);
        if (color) DeleteObject(color);
        if (mdc) DeleteDC(mdc);
        if (mask) DeleteObject(mask);
        return nullptr;
    }
    RECT r = {0, 0, S, S};
    SelectObject(cdc, color);
    HBRUSH bg = CreateSolidBrush(playing ? RGB(45, 104, 230) : RGB(140, 150, 168));
    FillRect(cdc, &r, bg);
    DeleteObject(bg);
    HBRUSH wb = CreateSolidBrush(RGB(255, 255, 255));
    HGDIOBJ ob = SelectObject(cdc, wb);
    HGDIOBJ op = SelectObject(cdc, GetStockObject(NULL_PEN));
    POINT pts[3] = {{12, 8}, {12, 24}, {25, 16}};
    Polygon(cdc, pts, 3);
    SelectObject(cdc, ob);
    SelectObject(cdc, op);
    DeleteObject(wb);
    // 遮罩：白=透明，黑=显示
    SelectObject(mdc, mask);
    HBRUSH mb = CreateSolidBrush(RGB(255, 255, 255));
    FillRect(mdc, &r, mb);
    DeleteObject(mb);
    HBRUSH kb = CreateSolidBrush(RGB(0, 0, 0));
    HGDIOBJ ob2 = SelectObject(mdc, kb);
    HGDIOBJ op2 = SelectObject(mdc, GetStockObject(NULL_PEN));
    Ellipse(mdc, 0, 0, S, S);
    SelectObject(mdc, ob2);
    SelectObject(mdc, op2);
    DeleteObject(kb);
    ICONINFO ii;
    memset(&ii, 0, sizeof(ii));
    ii.fIcon = TRUE;
    ii.hbmMask = mask;
    ii.hbmColor = color;
    HICON icon = CreateIconIndirect(&ii);
    DeleteObject(color);
    DeleteObject(mask);
    DeleteDC(cdc);
    DeleteDC(mdc);
    return icon;
}

static void TrayAdd(HWND hwnd) {
    if (g_trayAdded) return;
    if (!g_trayIcon) g_trayIcon = MakeTrayIcon(false);
    memset(&g_nid, 0, sizeof(g_nid));
    g_nid.cbSize = sizeof(g_nid);
    g_nid.hWnd = hwnd;
    g_nid.uID = 1;
    g_nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    g_nid.uCallbackMessage = WM_APP_TRAY;
    g_nid.hIcon = g_trayIcon ? g_trayIcon : LoadIconW(NULL, (LPCWSTR)IDI_APPLICATION);
    lstrcpynW(g_nid.szTip, L"贝贝音乐 · 轻量版", 128);
    g_trayAdded = Shell_NotifyIconW(NIM_ADD, &g_nid) != FALSE;
}

static void TrayRemove() {
    if (g_trayAdded) {
        Shell_NotifyIconW(NIM_DELETE, &g_nid);
        g_trayAdded = false;
    }
    if (g_trayIcon) {
        DestroyIcon(g_trayIcon);
        g_trayIcon = nullptr;
    }
}

// 播放状态变化：换亮/暗图标
void TraySetPlaying(bool playing) {
    if (!g_trayAdded) return;
    if (!g_trayIcon || g_trayPlaying == playing) return;
    g_trayPlaying = playing;
    DestroyIcon(g_trayIcon);
    g_trayIcon = MakeTrayIcon(playing);
    g_nid.hIcon = g_trayIcon;
    Shell_NotifyIconW(NIM_MODIFY, &g_nid);
}

static void ShowMainWindow(HWND hwnd) {
    ShowWindow(hwnd, SW_SHOWNORMAL);
    SetForegroundWindow(hwnd);
}

static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    switch (msg) {
        case WM_CREATE:
            g_hwnd = hwnd;
            return 0;
        case WM_SIZE:
            UiOnSize(LOWORD(l), HIWORD(l));
            InvalidateRect(hwnd, NULL, FALSE);
            return 0;
        case WM_GETMINMAXINFO: {
            MINMAXINFO* mm = (MINMAXINFO*)l;
            mm->ptMinTrackSize.x = 900;
            mm->ptMinTrackSize.y = 520;
            return 0;
        }
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps;
            BeginPaint(hwnd, &ps);
            UiPaint(ps);
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_TIMER:
            if (w == 1) UiOnTimer();
            return 0;
        case WM_APP_JOB: {
            struct Job {
                std::function<void()> fn;
            };
            Job* j = (Job*)l;
            if (j) {
                UiOnJob(std::move(j->fn));
                delete j;
            }
            return 0;
        }
        case WM_KEYDOWN:
            if ((GetKeyState(VK_CONTROL) & 0x8000) && w == 'F') {
                UiFocusSearch();
                return 0;
            }
            if ((GetKeyState(VK_CONTROL) & 0x8000) && w == 'L') {
                UiOpenDownloadDir();
                return 0;
            }
            if (w == VK_SPACE || w == VK_LEFT || w == VK_RIGHT || w == VK_UP || w == VK_DOWN) {
                UiHandleHotkey((int)w);
                return 0;
            }
            break;
        case WM_SYSKEYDOWN:
            if ((GetKeyState(VK_MENU) & 0x8000) && (w == VK_LEFT || w == VK_RIGHT)) {
                UiHandleHotkey((int)w);
                return 0;
            }
            break;
        case WM_RBUTTONDOWN:
            UiOnRightClick(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            return 0;
        case WM_LBUTTONDOWN:
            UiOnClick(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            return 0;
        case WM_MOUSEMOVE: {
            TRACKMOUSEEVENT tme;
            tme.cbSize = sizeof(tme);
            tme.dwFlags = TME_LEAVE;
            tme.hwndTrack = hwnd;
            tme.dwHoverTime = 0;
            TrackMouseEvent(&tme);
            UiOnMouseMove(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            return 0;
        }
        case WM_MOUSELEAVE:
            UiOnMouseLeave();
            return 0;
        case WM_LBUTTONUP:
            UiOnMouseUp(GET_X_LPARAM(l), GET_Y_LPARAM(l));
            return 0;
        case WM_CAPTURECHANGED:
            UiOnCaptureLost();
            return 0;
        case WM_MOUSEWHEEL:
            UiOnWheel(GET_WHEEL_DELTA_WPARAM(w));
            return 0;
        case WM_APP_TRAY:
            if (l == WM_LBUTTONUP || l == WM_LBUTTONDBLCLK) {
                ShowMainWindow(hwnd);
            } else if (l == WM_RBUTTONUP || l == WM_CONTEXTMENU) {
                HMENU m = CreatePopupMenu();
                if (m) {
                    AppendMenuW(m, MF_STRING, ID_TRAY_SHOW, L"显示主窗口");
                    AppendMenuW(m, MF_SEPARATOR, 0, NULL);
                    AppendMenuW(m, MF_STRING, ID_TRAY_QUIT, L"退出");
                    POINT pt;
                    GetCursorPos(&pt);
                    SetForegroundWindow(hwnd);
                    int cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON | TPM_NONOTIFY, pt.x, pt.y, 0, hwnd,
                                             NULL);
                    DestroyMenu(m);
                    if (cmd == ID_TRAY_SHOW) {
                        ShowMainWindow(hwnd);
                    } else if (cmd == ID_TRAY_QUIT) {
                        g_quitting = true;
                        PostMessageW(hwnd, WM_CLOSE, 0, 0);
                    }
                }
            }
            return 0;
        case WM_CLOSE:
            if (!g_quitting && g_closeToTray) {
                ShowWindow(hwnd, SW_HIDE);
                return 0;
            }
            {
                RECT wr;
                if (GetWindowRect(hwnd, &wr)) {
                    SaveSetting(L"WinX", std::to_wstring(wr.left));
                    SaveSetting(L"WinY", std::to_wstring(wr.top));
                    SaveSetting(L"WinCX", std::to_wstring(wr.right - wr.left));
                    SaveSetting(L"WinCY", std::to_wstring(wr.bottom - wr.top));
                }
            }
            TrayRemove();
            g_player.Shutdown();
            DestroyWindow(hwnd);
            return 0;
        case WM_DESTROY:
            TrayRemove();
            KillTimer(hwnd, 1);
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

// 旧版的默认目录（%USERPROFILE%\Music\贝贝音乐）；配置里是这个值时自动迁移到系统「我的音乐」
static std::wstring LegacyDownloadDir() {
    wchar_t buf[MAX_PATH] = {0};
    GetEnvironmentVariableW(L"USERPROFILE", buf, MAX_PATH);
    return std::wstring(buf) + L"\\Music\\贝贝音乐";
}

// 单实例：已有实例则把窗口拉到前台
static HWND FindExistingWindow() {
    HWND h = FindWindowW(L"BeibeiLiteWindow", NULL);
    if (h) {
        ShowWindow(h, SW_SHOW);
        SetForegroundWindow(h);
    }
    return h;
}

int WINAPI WinMain(HINSTANCE hInstance, HINSTANCE hPrev, LPSTR cmd, int show) {
    (void)hPrev;
    (void)cmd;
    (void)show;
    g_inst = hInstance;

    HANDLE mt = CreateMutexW(NULL, FALSE, L"Global\\BeibeiLiteSingleInstance");
    bool already = (mt != NULL) && (GetLastError() == ERROR_ALREADY_EXISTS);
    if (mt) CloseHandle(mt);
    if (already) {
        FindExistingWindow();
        return 0;
    }

    WNDCLASSEXW wc;
    memset(&wc, 0, sizeof(wc));
    wc.cbSize = sizeof(wc);
    wc.style = CS_HREDRAW | CS_VREDRAW;
    wc.lpfnWndProc = WndProc;
    wc.hInstance = hInstance;
    wc.hCursor = LoadCursorW(NULL, (LPCWSTR)IDC_ARROW);
    wc.hIcon = LoadIconW(hInstance, MAKEINTRESOURCEW(1));
    wc.hIconSm = (HICON)LoadImageW(hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON, 16, 16, LR_DEFAULTCOLOR);
    wc.lpszClassName = L"BeibeiLiteWindow";
    RegisterClassExW(&wc);

    // 窗口位置 / 大小记忆：恢复上次退出位置（夹到屏幕工作区内）
    int wx = CW_USEDEFAULT, wy = CW_USEDEFAULT, ww = 0, wh = 0;
    {
        RECT rc0 = {0, 0, 1000, 660};
        AdjustWindowRect(&rc0, WS_OVERLAPPEDWINDOW, FALSE);
        ww = rc0.right - rc0.left;
        wh = rc0.bottom - rc0.top;
        std::wstring sx = LoadSetting(L"WinX"), sy = LoadSetting(L"WinY");
        std::wstring scx = LoadSetting(L"WinCX"), scy = LoadSetting(L"WinCY");
        if (!sx.empty() && !sy.empty() && !scx.empty() && !scy.empty()) {
            int x = _wtoi(sx.c_str()), y = _wtoi(sy.c_str());
            int cx = _wtoi(scx.c_str()), cy = _wtoi(scy.c_str());
            if (cx >= 640 && cx <= 4000 && cy >= 480 && cy <= 4000) {
                RECT wa;
                SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
                if (x < wa.left) x = wa.left;
                if (y < wa.top) y = wa.top;
                if (x + cx > wa.right) x = wa.right - cx;
                if (y + cy > wa.bottom) y = wa.bottom - cy;
                if (x >= wa.left && y >= wa.top && x + cx <= wa.right && y + cy <= wa.bottom) {
                    wx = x;
                    wy = y;
                    ww = cx;
                    wh = cy;
                }
            }
        }
    }
    HWND hwnd = CreateWindowExW(0, L"BeibeiLiteWindow", L"贝贝音乐 · 轻量版", WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                                wx, wy, ww, wh, NULL, NULL, hInstance, NULL);
    if (!hwnd) return 1;

    std::wstring dir = LoadSetting(L"DownloadDir");
    if (dir.empty() || _wcsicmp(dir.c_str(), LegacyDownloadDir().c_str()) == 0) {
        dir = DefaultMusicDir();
        SaveSetting(L"DownloadDir", dir);
    }
    g_downloads.Init(dir);
    g_player.Init(hwnd);
    UiInit();
    TrayAdd(hwnd);
    ShowWindow(hwnd, SW_SHOW);
    UpdateWindow(hwnd);
    SetTimer(hwnd, 1, 200, NULL);

    MSG msg;
    while (GetMessageW(&msg, NULL, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return (int)msg.wParam;
}
