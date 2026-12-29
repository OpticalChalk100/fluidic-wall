#include "desktop_host.hpp"
#include <dwmapi.h>

namespace {

HWND FindShellDefView(HWND progman) {
    HWND def = progman ? FindWindowExW(progman, nullptr, L"SHELLDLL_DefView", nullptr) : nullptr;
    if (def) return def;
    struct Ctx { HWND def = nullptr; } ctx;
    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        HWND d = FindWindowExW(h, nullptr, L"SHELLDLL_DefView", nullptr);
        if (d) {
            reinterpret_cast<Ctx*>(lp)->def = d;
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.def;
}

HWND FindClassicWorkerW() {
    struct Ctx { HWND worker = nullptr; } ctx;
    EnumWindows([](HWND top, LPARAM lp) -> BOOL {
        if (FindWindowExW(top, nullptr, L"SHELLDLL_DefView", nullptr)) {
            reinterpret_cast<Ctx*>(lp)->worker = FindWindowExW(nullptr, top, L"WorkerW", nullptr);
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));
    return ctx.worker;
}

} // namespace

std::vector<DisplayMonitorInfo> DesktopHost::EnumMonitors() {
    std::vector<DisplayMonitorInfo> list;
    EnumDisplayMonitors(nullptr, nullptr, [](HMONITOR hm, HDC, LPRECT, LPARAM lp) -> BOOL {
        auto* out = reinterpret_cast<std::vector<DisplayMonitorInfo>*>(lp);
        MONITORINFOEXW mi{};
        mi.cbSize = sizeof(mi);
        if (GetMonitorInfoW(hm, &mi)) {
            DisplayMonitorInfo info;
            info.index = static_cast<int>(out->size());
            info.hmon = hm;
            info.bounds = mi.rcMonitor;
            info.work = mi.rcWork;
            info.isPrimary = ((mi.dwFlags & MONITORINFOF_PRIMARY) != 0);
            int w = mi.rcMonitor.right - mi.rcMonitor.left;
            int h = mi.rcMonitor.bottom - mi.rcMonitor.top;
            info.label = L"Monitor " + std::to_wstring(info.index + 1) +
                         (info.isPrimary ? L" (Primary " : L" (") +
                         std::to_wstring(w) + L"x" + std::to_wstring(h) + L")";
            out->push_back(std::move(info));
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&list));
    return list;
}

bool DesktopHost::AttachBehindIcons(HWND wallpaperHwnd, int monitorIdx) {
    if (!wallpaperHwnd) return false;

    progman_ = FindWindowW(L"Progman", L"Program Manager");
    if (!progman_) progman_ = FindWindowW(L"Progman", nullptr);
    if (!progman_) return false;

    LONG_PTR ex = GetWindowLongPtrW(progman_, GWL_EXSTYLE);
    raisedDesktop_ = ((ex & WS_EX_NOREDIRECTIONBITMAP) != 0);

    DWORD_PTR res = 0;
    SendMessageTimeoutW(progman_, 0x052C, 0xD, 0x1, SMTO_NORMAL, 1000, &res);

    shellDefView_ = FindShellDefView(progman_);

    if (raisedDesktop_) {
        // Windows 11 24H2 / 26H2 raised desktop:
        // Parent under Progman with WS_EX_LAYERED (alpha=255), positioned just under SHELLDLL_DefView.
        LONG_PTR wex = GetWindowLongPtrW(wallpaperHwnd, GWL_EXSTYLE);
        SetWindowLongPtrW(wallpaperHwnd, GWL_EXSTYLE, (wex | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE));
        SetLayeredWindowAttributes(wallpaperHwnd, 0, 0xFF, LWA_ALPHA);

        LONG_PTR st = GetWindowLongPtrW(wallpaperHwnd, GWL_STYLE);
        SetWindowLongPtrW(wallpaperHwnd, GWL_STYLE, (st & ~WS_POPUP) | WS_CHILD | WS_VISIBLE);

        SetParent(wallpaperHwnd, progman_);
        UpdateBounds(wallpaperHwnd, monitorIdx);
        return true;
    }

    workerW_ = FindClassicWorkerW();
    if (!workerW_) workerW_ = FindWindowExW(progman_, nullptr, L"WorkerW", nullptr);
    if (workerW_) {
        LONG_PTR st = GetWindowLongPtrW(wallpaperHwnd, GWL_STYLE);
        SetWindowLongPtrW(wallpaperHwnd, GWL_STYLE, (st & ~WS_POPUP) | WS_CHILD | WS_VISIBLE);
        SetParent(wallpaperHwnd, workerW_);
        UpdateBounds(wallpaperHwnd, monitorIdx);
        return true;
    }

    // Fallback: stay at bottom behind normal windows if desktop handles unavailable
    UpdateBounds(wallpaperHwnd, monitorIdx);
    SetWindowPos(wallpaperHwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    return true;
}

void DesktopHost::UpdateBounds(HWND wallpaperHwnd, int monitorIdx) {
    if (!wallpaperHwnd) return;
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    auto mons = EnumMonitors();
    if (monitorIdx >= 0 && monitorIdx < static_cast<int>(mons.size())) {
        mi.rcMonitor = mons[monitorIdx].bounds;
        mi.rcWork = mons[monitorIdx].work;
    } else {
        HMONITOR mon = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
        GetMonitorInfoW(mon, &mi);
    }

    int w = mi.rcMonitor.right - mi.rcMonitor.left;
    int h = mi.rcMonitor.bottom - mi.rcMonitor.top;
    int x = 0, y = 0;

    if (raisedDesktop_ && progman_) {
        RECT pr{};
        GetWindowRect(progman_, &pr);
        x = mi.rcMonitor.left - pr.left;
        y = mi.rcMonitor.top - pr.top;
        HWND after = shellDefView_ ? shellDefView_ : HWND_TOP;
        SetWindowPos(wallpaperHwnd, after, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else if (workerW_) {
        RECT wr{};
        GetWindowRect(workerW_, &wr);
        x = mi.rcMonitor.left - wr.left;
        y = mi.rcMonitor.top - wr.top;
        SetWindowPos(wallpaperHwnd, HWND_TOP, x, y, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    } else {
        SetWindowPos(wallpaperHwnd, HWND_BOTTOM, mi.rcMonitor.left, mi.rcMonitor.top, w, h, SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
}

bool DesktopHost::ShouldPauseWallpaper(HWND wallpaperHwnd, int pauseRule, std::wstring* outReason, int monitorIdx) const {
    if (outReason) outReason->clear();
    if (pauseRule == 2) return false; // Never pause

    HMONITOR primaryMon = MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    auto mons = EnumMonitors();
    if (monitorIdx >= 0 && monitorIdx < static_cast<int>(mons.size())) {
        primaryMon = mons[monitorIdx].hmon;
        mi.rcMonitor = mons[monitorIdx].bounds;
        mi.rcWork = mons[monitorIdx].work;
    } else if (!GetMonitorInfoW(primaryMon, &mi)) {
        return false;
    }

    double workArea = std::max(1.0, static_cast<double>(mi.rcWork.right - mi.rcWork.left) *
                                    static_cast<double>(mi.rcWork.bottom - mi.rcWork.top));
    double monArea = std::max(1.0, static_cast<double>(mi.rcMonitor.right - mi.rcMonitor.left) *
                                   static_cast<double>(mi.rcMonitor.bottom - mi.rcMonitor.top));

    HWND desktopRoot = shellDefView_ ? GetAncestor(shellDefView_, GA_ROOT) : nullptr;
    HWND fg = GetForegroundWindow();

    struct ScanCtx {
        HWND wallpaperHwnd;
        HWND progman;
        HWND workerW;
        HWND shellDefView;
        HWND desktopRoot;
        HWND fg;
        HMONITOR primaryMon;
        RECT rcWork;
        RECT rcMonitor;
        double workArea;
        double monArea;
        int pauseRule;
        bool shouldPause;
        std::wstring reason;
    } ctx{wallpaperHwnd, progman_, workerW_, shellDefView_, desktopRoot, fg, primaryMon,
          mi.rcWork, mi.rcMonitor, workArea, monArea, pauseRule, false, {}};

    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* c = reinterpret_cast<ScanCtx*>(lp);
        if (!h || h == c->wallpaperHwnd)
            return TRUE;

        // If we reached the desktop icons host in top-to-bottom Z-order before any blocking app,
        // user is at the desktop (e.g. Win+D / Show Desktop or all apps minimized) -> don't pause.
        if (h == c->desktopRoot || h == c->progman || (c->workerW && h == c->workerW) || h == c->shellDefView)
            return FALSE;

        if (!IsWindowVisible(h) || IsIconic(h))
            return TRUE;

        LONG_PTR style = GetWindowLongPtrW(h, GWL_STYLE);
        if ((style & WS_CHILD) || (style & WS_DISABLED))
            return TRUE;

        // Ignore cloaked Windows (e.g. inactive virtual desktops or hidden/minimized UWP frames)
        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0)
            return TRUE;

        LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        // Ignore click-through, non-activating, or tool overlay windows (TranslucentTB, HUDs, etc.)
        if ((ex & WS_EX_TRANSPARENT) || (ex & WS_EX_NOACTIVATE))
            return TRUE;
        if ((ex & WS_EX_TOOLWINDOW) && !(ex & WS_EX_APPWINDOW))
            return TRUE;

        if (ex & WS_EX_LAYERED) {
            BYTE alpha = 255;
            DWORD flags = 0;
            if (GetLayeredWindowAttributes(h, nullptr, &alpha, &flags) && (flags & LWA_ALPHA) && alpha < 25)
                return TRUE;
        }

        wchar_t cls[128] = {};
        GetClassNameW(h, cls, 128);
        if (_wcsicmp(cls, L"Progman") == 0 || _wcsicmp(cls, L"WorkerW") == 0 ||
            _wcsicmp(cls, L"Shell_TrayWnd") == 0 || _wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
            _wcsicmp(cls, L"SHELLDLL_DefView") == 0 || _wcsicmp(cls, L"FluidicIslandStageWnd") == 0 ||
            _wcsicmp(cls, L"FluidicWallDockWnd") == 0 || _wcsicmp(cls, L"FluidicWallPreviewWnd") == 0 ||
            _wcsicmp(cls, L"FluidicWallQuickWnd") == 0 ||
            _wcsicmp(cls, L"Windows.UI.Core.CoreWindow") == 0 || _wcsicmp(cls, L"NotifyIconOverflowWindow") == 0 ||
            _wcsicmp(cls, L"TopLevelWindowForOverflowXamlIsland") == 0 || _wcsicmp(cls, L"Xaml_WindowedPopupClass") == 0) {
            return TRUE;
        }
        if (_wcsicmp(cls, L"ApplicationFrameWindow") == 0 &&
            FindWindowExW(h, nullptr, L"Windows.UI.Core.CoreWindow", nullptr) == nullptr &&
            FindWindowExW(h, nullptr, L"ApplicationFrameInputSinkWindow", nullptr) == nullptr &&
            h != c->fg) {
            return TRUE;
        }

        wchar_t title[128] = {};
        int titleLen = GetWindowTextW(h, title, 128);
        if (_wcsicmp(title, L"TranslucentTB") == 0)
            return TRUE;

        // Hidden background helper/CEF/IME windows almost never have a title; only allow untitled fullscreen
        // if it is genuinely the active foreground window (like an exclusive/borderless game).
        if (titleLen == 0 && h != c->fg)
            return TRUE;

        // Skip Windows shell / overlay hosts by executable name
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (pid != 0) {
            HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (hp) {
                wchar_t exePath[MAX_PATH] = {};
                DWORD sz = MAX_PATH;
                if (QueryFullProcessImageNameW(hp, 0, exePath, &sz)) {
                    const wchar_t* base = wcsrchr(exePath, L'\\');
                    base = base ? (base + 1) : exePath;
                    if (_wcsicmp(base, L"TranslucentTB.exe") == 0 ||
                        _wcsicmp(base, L"SearchHost.exe") == 0 ||
                        _wcsicmp(base, L"SearchApp.exe") == 0 ||
                        _wcsicmp(base, L"StartMenuExperienceHost.exe") == 0 ||
                        _wcsicmp(base, L"ShellExperienceHost.exe") == 0 ||
                        _wcsicmp(base, L"TextInputHost.exe") == 0 ||
                        _wcsicmp(base, L"Widgets.exe") == 0 ||
                        _wcsicmp(base, L"WidgetService.exe") == 0 ||
                        _wcsicmp(base, L"LockApp.exe") == 0 ||
                        _wcsicmp(base, L"GameBar.exe") == 0 ||
                        _wcsicmp(base, L"NVIDIA Overlay.exe") == 0) {
                        CloseHandle(hp);
                        return TRUE;
                    }
                }
                CloseHandle(hp);
            }
        }

        if (MonitorFromWindow(h, MONITOR_DEFAULTTONULL) != c->primaryMon)
            return TRUE;

        RECT wr{};
        if (FAILED(DwmGetWindowAttribute(h, DWMWA_EXTENDED_FRAME_BOUNDS, &wr, sizeof(wr)))) {
            if (!GetWindowRect(h, &wr)) return TRUE;
        }
        if ((wr.right - wr.left) < 120 || (wr.bottom - wr.top) < 120)
            return TRUE;

        // Fullscreen check (covers full monitor)
        RECT interMon{};
        double monFrac = 0.0;
        if (IntersectRect(&interMon, &wr, &c->rcMonitor)) {
            double area = static_cast<double>(interMon.right - interMon.left) *
                          static_cast<double>(interMon.bottom - interMon.top);
            monFrac = area / c->monArea;
        }

        auto recordMatch = [&]() {
            c->shouldPause = true;
            c->reason = (titleLen > 0) ? std::wstring(title) : std::wstring(cls);
        };

        if (c->pauseRule == 1) {
            // Genuine fullscreen game/video/browser (handles Chromium/Brave F11 & HTML5 fullscreen even if previously maximized):
            // must be foreground, cover >=99.5% of monitor, strip WS_CAPTION, and have no sizing overhang frame.
            RECT rawWr{};
            bool noFrameOverhang = GetWindowRect(h, &rawWr) &&
                                   rawWr.left >= c->rcMonitor.left - 1 &&
                                   rawWr.top >= c->rcMonitor.top - 1 &&
                                   rawWr.right <= c->rcMonitor.right + 1 &&
                                   rawWr.bottom <= c->rcMonitor.bottom + 1;
            bool hasCaption = (style & WS_CAPTION) != 0;
            bool hasThick = (style & WS_THICKFRAME) != 0;
            if (h == c->fg && monFrac >= 0.995 && !hasCaption && (!hasThick || noFrameOverhang)) {
                recordMatch();
                return FALSE;
            }
            return TRUE;
        }

        // pauseRule == 0: Pause if Maximized (IsZoomed) OR covers >= 95% of work/screen area
        if (IsZoomed(h)) {
            recordMatch();
            return FALSE;
        }
        RECT interWork{};
        double workFrac = 0.0;
        if (IntersectRect(&interWork, &wr, &c->rcWork)) {
            double area = static_cast<double>(interWork.right - interWork.left) *
                          static_cast<double>(interWork.bottom - interWork.top);
            workFrac = area / c->workArea;
        }
        if (workFrac >= 0.95 || monFrac >= 0.95) {
            recordMatch();
            return FALSE;
        }
        return TRUE;
    }, reinterpret_cast<LPARAM>(&ctx));

    if (outReason) *outReason = std::move(ctx.reason);
    return ctx.shouldPause;
}
