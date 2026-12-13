#pragma once
#include "common.hpp"

class DesktopHost {
public:
    bool AttachBehindIcons(HWND wallpaperHwnd);
    void UpdateBounds(HWND wallpaperHwnd);
    // pauseRule: 0 = Maximized / >=95% / Fullscreen, 1 = Fullscreen Only, 2 = Never
    bool ShouldPauseWallpaper(HWND wallpaperHwnd, int pauseRule, std::wstring* outReason = nullptr) const;
    bool IsRaisedDesktop() const { return raisedDesktop_; }

private:
    HWND progman_ = nullptr;
    HWND shellDefView_ = nullptr;
    HWND workerW_ = nullptr;
    bool raisedDesktop_ = false;
};
