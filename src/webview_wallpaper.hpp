#pragma once
#include "common.hpp"

class WebWallpaperHost {
public:
    struct Impl;
    WebWallpaperHost();
    ~WebWallpaperHost();

    bool LoadSource(HWND hostHwnd, const std::wstring& pathOrUrl, int width, int height);
    void Resize(int width, int height);
    void SetPaused(bool paused);
    void Shutdown();
    bool IsActive() const { return active_; }

    void PostTelemetry(float beat, float bass, float mid, float high,
                       D2D1_COLOR_F accentA, D2D1_COLOR_F accentB, float cursorX01, float cursorY01);

private:
    std::shared_ptr<Impl> impl_;
    bool active_ = false;
    bool paused_ = false;
    std::wstring pendingUrl_;
    std::chrono::steady_clock::time_point lastTelemetry_{};
};
