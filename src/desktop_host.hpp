#pragma once
#include "common.hpp"

struct DisplayMonitorInfo {
    int index = 0;
    HMONITOR hmon = nullptr;
    RECT bounds{};
    RECT work{};
    bool isPrimary = false;
    std::wstring label;
};

class DesktopHost {
public:
    static std::vector<DisplayMonitorInfo> EnumMonitors();

    bool AttachBehindIcons(HWND wallpaperHwnd, int monitorIdx = 0);
    void UpdateBounds(HWND wallpaperHwnd, int monitorIdx = 0);
    // pauseRule: 0 = Maximized / >=95% / Fullscreen, 1 = Fullscreen Only, 2 = Never
    bool ShouldPauseWallpaper(HWND wallpaperHwnd, int pauseRule, std::wstring* outReason = nullptr, int monitorIdx = 0) const;
    bool IsRaisedDesktop() const { return raisedDesktop_; }

private:
    HWND progman_ = nullptr;
    HWND shellDefView_ = nullptr;
    HWND workerW_ = nullptr;
    bool raisedDesktop_ = false;
};
