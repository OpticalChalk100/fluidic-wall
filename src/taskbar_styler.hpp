#pragma once
#include "common.hpp"
#include "quick_panel.hpp"
#include "uia_provider.hpp"
#include <dwmapi.h>
#include <array>
#include <functional>
#include <unordered_map>

struct TaskbarStyleInfo {
    int index = 0;
    const wchar_t* name = L"";
    const wchar_t* subtitle = L"";
    D2D1_COLOR_F bgLeft{};
    D2D1_COLOR_F bgRight{};
    D2D1_COLOR_F accentA{};
    D2D1_COLOR_F accentB{};
    bool animated = false;
    bool neonBottomRail = false;
    bool hudBrackets = false;
    bool liquidGlass = false;
};

struct DockWindowInfo {
    HWND hwnd = nullptr;
    std::wstring title;
    bool active = false;
};

struct DockItem {
    enum class Kind { Start = 0, Search = 1, App = 2, Clock = 3 };
    Kind kind = Kind::App;
    std::wstring id;
    std::wstring sortKey;
    std::wstring title;
    std::wstring launchPath;
    std::wstring launchArgs;
    std::wstring pinLnkPath;
    HWND hwnd = nullptr;       // primary / active running window
    std::vector<DockWindowInfo> windows;
    bool pinned = false;
    bool running = false;
    bool active = false;       // any grouped window is foreground
    bool isPlugin = false;
    std::wstring pluginBadge;
    HICON icon = nullptr;      // non-owning or cached inside TaskbarStyler
    D2D1_RECT_F hitRect{};
    float hoverAnim = 0.0f;
    float curMain = -1.0f;     // animated center along main axis (-1 = snap)
    float targetMain = 0.0f;
};

class TaskbarStyler {
public:
    TaskbarStyler() = default;
    ~TaskbarStyler();

    static int StyleCount();
    static TaskbarStyleInfo GetStyleInfo(int index);

    // Draws a stylized container shape (rounded pill, full bar, cyber chamfer, icons-only, etc.)
    static void DrawShapeContainer(ID2D1RenderTarget* rt, ID2D1Factory* d2d, ID2D1SolidColorBrush* brush,
                                   const D2D1_RECT_F& rect, int styleIdx, int shapeIdx, float radius,
                                   float opacityMul, bool glowBorder, float animSec,
                                   D2D1_COLOR_F adaptiveAccent,
                                   D2D1_COLOR_F secondaryAccent = {0.0f, 0.0f, 0.0f, 0.0f},
                                   const float* specBands = nullptr, float specBeat = 0.0f, float specMix = 0.0f,
                                   const D2D1_RECT_F* waveSpanRect = nullptr);

    // Draws miniature preview inside the Gallery card matching shape + position + theme
    static void DrawStylePreview(ID2D1RenderTarget* rt, ID2D1Factory* d2d, ID2D1SolidColorBrush* brush,
                                 const D2D1_RECT_F& stageRect, int themeIdx, const WallSettings& s,
                                 float animSec, D2D1_COLOR_F adaptiveAccent);

    // Extracts vibrant primary + secondary colors from any WIC-decodable wallpaper or cover file
    static bool SampleFilePalette(IWICImagingFactory* wic, const std::wstring& path,
                                  D2D1_COLOR_F& outPrimary, D2D1_COLOR_F& outSecondary);

    // Direct Windows 11 native stock taskbar controls
    HWND GetHwnd() const { return hwnd_; }
    static int GetNativeTaskbarAlign(); // 0=Left, 1=Center
    static void SetNativeTaskbarAlign(bool center);
    static int GetNativeSearchMode();   // 0=Hidden, 1=Icon, 2=Box, 3=Icon+Label
    static void SetNativeSearchMode(int mode);
    static bool GetNativeTaskView();
    static void SetNativeTaskView(bool show);
    static bool IsTranslucentTbRunning();

    bool Init(HINSTANCE hInst, std::function<void()> onOpenFluidicWall = nullptr,
              std::function<void(int)> onPositionChanged = nullptr);
    void Shutdown();

    void ApplySettings(const WallSettings& settings, D2D1_COLOR_F adaptiveAccent,
                       D2D1_COLOR_F secondaryAccent = {0.0f, 0.0f, 0.0f, 0.0f});
    void UpdateState(bool fullscreenCovered, bool pausedAnim);
    void RenderTick();
    bool NeedsAnimation() const;
    bool NeedsFastAnimation() const;
    void GetSyncedShaderTheme(D2D1_COLOR_F& outPrim, D2D1_COLOR_F& outSec, float& outBeat, float& outSyncMix,
                              float* outBass = nullptr, float* outMid = nullptr, float* outHigh = nullptr) const;

private:
    struct PreviewCard {
        HWND targetHwnd = nullptr;
        std::wstring title;
        bool active = false;
        HTHUMBNAIL thumb = nullptr;
        D2D1_RECT_F cardRect{};
        D2D1_RECT_F thumbRect{};
        D2D1_RECT_F closeRect{};
        bool hasThumb = false;
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    static LRESULT CALLBACK PreviewWndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT PreviewWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    enum class NetKind { Offline = 0, Wifi = 1, Ethernet = 2 };

    void SetStockAutoHide(bool enable);
    void SetStockHidden(bool hide);
    void SyncWorkAreaAppBar(bool wantReserve);
    void LoadUserThemeJson();
    void ShowTrayAppsMenu(float fx, float fy);
    void SampleScreenPalette();
    void ToggleGhostPeek();
    void StartGhostPeek();
    void EndGhostPeek();
    void TickGhostPeek();
    void FlipDockTopBottom();
    void ShowPreviewForDockItem(size_t itemIdx);
    void HidePreview();
    void PaintPreview();
    void UpdatePreviewHover();
    void LoadDockOrder();
    void SaveDockOrder() const;
    void StartMediaMonitor();
    void StopMediaMonitor();
    void MediaWorkerLoop();
    void AudioWorkerLoop();
    bool SyncMediaCoverState();
    void PollSystemStatus(bool force = false);
    void AdjustSystemVolume(float delta01);
    void ToggleSystemMute();
    std::wstring BuildWifiTooltip() const;
    std::wstring BuildVolumeTooltip() const;
    std::wstring BuildBatteryTooltip() const;
    std::wstring BuildClockTooltip() const;
    std::wstring BuildStatusTooltip() const;
    void DrawStatusIcons(float leftX, float cy, bool vertical, bool isHovered);
    void RebuildDockItems();
    void ComputeLayout(int monW, int monH, int& outWinX, int& outWinY, int& outWinW, int& outWinH);
    void RenderDock(float animSec);
    void OnDockClick(int x, int y, bool rightClick);
    ID2D1Bitmap* BitmapForIconOn(ID2D1RenderTarget* targetRt,
                                 std::unordered_map<std::wstring, ComPtr<ID2D1Bitmap>>& cache,
                                 const std::wstring& key, HICON ico);
    ID2D1Bitmap* BitmapForIcon(const std::wstring& key, HICON ico);
    HICON ExtractIconForWindow(HWND h, const std::wstring& exePath);
    HICON ExtractIconForShortcut(const std::wstring& lnkPath, std::wstring& outTarget, std::wstring& outArgs, std::wstring& outTitle);

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    std::function<void()> onOpenFluidicWall_;
    std::function<void(int)> onPositionChanged_;
    WallSettings settings_{};
    D2D1_COLOR_F adaptiveAccent_{0.22f, 0.78f, 0.98f, 1.0f};
    D2D1_COLOR_F adaptiveSecondary_{0.42f, 0.56f, 0.98f, 1.0f};
    bool stockAutoHideWasOn_ = false;
    bool weAppliedAutoHide_ = false;
    bool appBarRegistered_ = false;
    int lastAppBarEdge_ = -1;
    RECT lastAppBarRect_{};
    struct UserThemeOverride {
        bool enabled = false;
        bool hasA = false, hasB = false;
        D2D1_COLOR_F accentA{};
        D2D1_COLOR_F accentB{};
        float opacityMul = -1.0f;
        float radius = -1.0f;
        int glowOverride = -1;
        FILETIME mtime{};
        std::chrono::steady_clock::time_point lastCheck{};
    } userTheme_;
    bool hiddenByFullscreen_ = false;
    bool animPaused_ = false;
    bool ghostPeek_ = false;
    bool ghostWaitRelease_ = false;
    bool ghostSawClick_ = false;
    ULONGLONG ghostStartTick_ = 0;
    ULONGLONG ghostClickDoneTick_ = 0;
    ULONGLONG ghostOutStartTick_ = 0;
    float ghostBlend_ = 0.0f;
    float peekHoverAnim_ = 0.0f;
    bool peekHovered_ = false;
    D2D1_RECT_F peekRect_{};

    HANDLE mediaStopEvent_ = nullptr;
    HANDLE mediaThread_ = nullptr;
    HANDLE audioThread_ = nullptr;
    std::mutex mediaMu_;
    bool mediaPlaying_ = false;
    uint64_t mediaArtVer_ = 0;
    std::vector<uint8_t> mediaArtBytes_;
    std::wstring mediaTitle_;
    std::wstring mediaArtist_;

    std::mutex specMu_;
    std::array<float, 6> spectrum_{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    float beatEnergy_ = 0.0f;

    uint64_t cachedMediaVer_ = 0;
    bool cachedMediaPlaying_ = false;
    std::wstring cachedMediaTitle_;
    std::wstring cachedMediaArtist_;
    std::vector<uint8_t> cachedMediaArt_;
    bool hasSongPalette_ = false;
    D2D1_COLOR_F songPrimary_{0.22f, 0.78f, 0.98f, 1.0f};
    D2D1_COLOR_F songSecondary_{0.58f, 0.36f, 0.98f, 1.0f};
    float songBlend_ = 0.0f;
    std::string lastLiveThemeKey_;
    void PublishLiveThemeState(D2D1_COLOR_F liveA, D2D1_COLOR_F liveB, bool songActive);
    void PublishWaveSyncShared(D2D1_COLOR_F liveA, D2D1_COLOR_F liveB, bool songActive, bool liquidGlass);

    HANDLE waveSyncMap_ = nullptr;
    void* waveSyncView_ = nullptr;
    bool posSyncNeeded_ = true;

    // Screen/video frame color following (matches dock accent to video playing in browser)
    bool screenPalEnabled_ = false;
    D2D1_COLOR_F screenPalA_{0.22f, 0.78f, 0.98f, 1.0f};
    D2D1_COLOR_F screenPalB_{0.42f, 0.56f, 0.98f, 1.0f};
    float screenBlend_ = 0.0f;       // 0 = use song/adaptive colors, 1 = full screen color
    float screenTargetBlend_ = 0.0f;
    bool screenColorDirty_ = false;
    std::chrono::steady_clock::time_point lastScreenSample_{};
    std::array<float, 6> uiSpectrum_{0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    float uiBeat_ = 0.0f;
    float audioBlend_ = 0.0f;

    int winX_ = 0, winY_ = 0, winW_ = 1, winH_ = 1;
    float dpi_ = 1.0f;
    std::vector<DockItem> items_;
    std::vector<std::wstring> customOrder_;
    std::vector<D2D1_RECT_F> islandRects_;
    D2D1_POINT_2F mousePt_{-1000.0f, -1000.0f};
    bool mouseInside_ = false;
    int hoveredIdx_ = -1;
    std::wstring dragSortKey_;
    bool isDragging_ = false;
    float dragStartMain_ = 0.0f;
    float dragGrabOffset_ = 0.0f;
    float dragCurMain_ = 0.0f;
    float dragMinMain_ = 0.0f;
    float dragMaxMain_ = 0.0f;
    std::chrono::steady_clock::time_point startTime_{};
    std::chrono::steady_clock::time_point lastRenderTime_{};
    std::chrono::steady_clock::time_point lastItemScan_{};
    std::chrono::steady_clock::time_point lastSysPoll_{};
    std::chrono::steady_clock::time_point lastUiaSync_{};
    size_t lastUiaItemCount_ = 0;

    NetKind netKind_ = NetKind::Offline;
    int wifiSignal_ = 0;
    int wifiBars_ = 0;
    std::wstring wifiSsid_;
    std::wstring ethName_;
    bool hasVol_ = false;
    float volLevel_ = 1.0f;
    bool volMuted_ = false;
    std::wstring volDeviceName_;
    bool hasBat_ = false;
    bool batCharging_ = false;
    int batPct_ = 100;
    int batMinutes_ = -1;
    D2D1_RECT_F wifiRect_{};
    D2D1_RECT_F volRect_{};
    D2D1_RECT_F batRect_{};
    D2D1_RECT_F trayChevronRect_{};
    D2D1_RECT_F clockTextRect_{};
    int statusSubHover_ = 0; // 0=none, 1=wifi, 2=vol, 3=bat, 4=clock, 5=tray

    std::unordered_map<std::wstring, ComPtr<ID2D1Bitmap>> iconBmps_;
    std::unordered_map<std::wstring, HICON> ownedIcons_;
    std::unordered_map<std::wstring, HBITMAP> ownedBitmaps_;

    ComPtr<ID2D1Factory> d2d_;
    ComPtr<ID2D1StrokeStyle> roundStroke_;
    ComPtr<IWICImagingFactory> wic_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<IDWriteTextFormat> fmtClock_;
    ComPtr<IDWriteTextFormat> fmtSmall_;
    ComPtr<IDWriteTextFormat> fmtTip_;
    ComPtr<IWICBitmap> wicBmp_;
    ComPtr<ID2D1RenderTarget> rt_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    HDC memDc_ = nullptr;
    HBITMAP dib_ = nullptr;
    void* dibBits_ = nullptr;
    int dibW_ = 0, dibH_ = 0;

    HWND previewHwnd_ = nullptr;
    ComPtr<ID2D1HwndRenderTarget> previewRt_;
    ComPtr<ID2D1SolidColorBrush> previewBrush_;
    std::unordered_map<std::wstring, ComPtr<ID2D1Bitmap>> previewIconBmps_;
    std::vector<PreviewCard> previewCards_;
    std::wstring previewAppKey_;
    std::wstring previewAppId_;
    HICON previewAppIcon_ = nullptr;
    D2D1_RECT_F previewAnchorDip_{};
    RECT previewWinRect_{};
    fluidic_uia::UiaHost uia_;
    bool previewOpen_ = false;
    bool previewMouseInside_ = false;
    int previewHoverCard_ = -1;
    bool previewHoverClose_ = false;
    std::wstring pendingPreviewKey_;
    ULONGLONG pendingPreviewHoverStart_ = 0;
    ULONGLONG previewLeaveTick_ = 0;

    QuickPanel quickPanel_;
};
