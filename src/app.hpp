#pragma once
#include "common.hpp"
#include "desktop_host.hpp"
#include "video_shader_renderer.hpp"
#include "webview_wallpaper.hpp"
#include "store.hpp"
#include "gallery.hpp"
#include "taskbar_styler.hpp"

class FluidicWallApp {
public:
    FluidicWallApp();
    ~FluidicWallApp();

    bool Init(HINSTANCE hInst, bool openGalleryAtStart);
    int Run();

private:
    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    void LoadConfig();
    void SaveConfig();
    void ApplyWallpaperSettings();
    void RebuildMonitorSlots();
    void ResolveWallpaperPalette(D2D1_COLOR_F& outPrimary, D2D1_COLOR_F& outSecondary);
    void ApplyLocalWallpaper(const LocalWallpaper& item);
    void SyncAutostart(bool enable, bool force = false);
    void InitTray();
    void RemoveTray();
    void ShowTrayMenu();
    void OnTick();
    void OnCheckState();
    void SetFastTimer(bool enable);

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    UINT msgTaskbarCreated_ = 0;
    HWINEVENTHOOK winEventHookMin_ = nullptr;
    HWINEVENTHOOK winEventHookFg_ = nullptr;

    DesktopHost host_;
    VideoShaderRenderer renderer_;
    WebWallpaperHost webWall_;
    struct ExtraMonitorSlot {
        int monitorIdx = 1;
        HWND hwnd = nullptr;
        DesktopHost host;
        VideoShaderRenderer renderer;
        WebWallpaperHost webWall;
        bool paused = false;
    };
    std::vector<std::unique_ptr<ExtraMonitorSlot>> extraMonitors_;
    TaskbarStyler taskbar_;
    WallpaperStore store_;
    std::unique_ptr<GalleryWindow> gallery_;

    WallSettings settings_;
    std::wstring cachedPalKey_;
    D2D1_COLOR_F cachedPalPrim_{0.18f, 0.88f, 0.78f, 1.0f};
    D2D1_COLOR_F cachedPalSec_{0.38f, 0.52f, 0.96f, 1.0f};
    bool autoPausedByFs_ = false;
    std::wstring autoPauseReason_;
    bool fastTimer_ = false;
    bool idleGlassTimer_ = false;
    bool idleGlassBat_ = false;
    bool onBattery_ = false;
    bool timerPeriodActive_ = false;
    int tickCount_ = 0;
    NOTIFYICONDATAW nid_{};
    bool trayAdded_ = false;
};

