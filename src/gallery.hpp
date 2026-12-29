#pragma once
#include "common.hpp"
#include "store.hpp"
#include <functional>
#include <unordered_map>
#include <unordered_set>

class GalleryWindow {
public:
    using ApplyLocalCb = std::function<void(const LocalWallpaper&)>;
    using SettingsChangedCb = std::function<void(const WallSettings&)>;
    using TogglePauseCb = std::function<void()>;
    using NextShaderCb = std::function<void()>;
    using DeleteLocalCb = std::function<bool(const LocalWallpaper&)>;

    GalleryWindow(WallpaperStore& store, ApplyLocalCb onApply, SettingsChangedCb onSettings,
                  TogglePauseCb onTogglePause, NextShaderCb onNextShader = nullptr,
                  DeleteLocalCb onDelete = nullptr);
    ~GalleryWindow();

    void Open(HINSTANCE hInst, const WallSettings& currentSettings);
    void UpdateSettingsSnapshot(const WallSettings& currentSettings, bool autoPaused = false, const std::wstring& autoPauseReason = L"");
    void Close();
    bool IsOpen() const { return hwnd_ != nullptr; }

private:
    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    void InitD2D();
    void LayoutControls();
    void Paint();
    void TickAnimations();
    void RebuildCategories();
    void RebuildFiltered();
    void RefreshInstalledIndex();
    void EnsureVisibleThumbnails();
    void StartStoreDownload(size_t storeIndex);
    void OpenFileImporter();
    void ApplyDroppedFile(const std::wstring& path);
    void ShowToast(const std::wstring& msg);
    void ToggleFullscreen();
    bool IsCardActive(const LocalWallpaper& w) const;
    std::wstring ActiveThumbPath() const;
    int QuickSelectCategory(const std::string& name);

    enum class HitKind {
        None = 0,
        NavTab,
        Card,
        CardDelete,
        PrevPage,
        NextPage,
        ImportFile,
        ClearSearch,
        QuickCat,
        CatButton,
        CatOption,
        RefreshStore,
        TogglePauseNow,
        NextShaderNow,
        SetPauseRule,
        ToggleMute,
        ToggleNsfw,
        ToggleAutostart,
        OpenLibFolder,
        ToggleMaxBtn,
        TbStyleSelect,
        TbWidthMode,
        TbOpacityMode,
        TbToggleGlow,
        DockEnableMode,
        DockPosition,
        DockShape,
        DockAlign,
        DockHover,
        DockIconSize,
        DockCorners,
        DockToggleSearch,
        DockToggleClock,
        DockToggleFollowVideo,
        DockToggleReserve,
        OpenThemeJson,
        CycleMonitorTarget,
        PasteWebUrl,
        NativeAlign,
        NativeSearch,
        NativeTaskView
    };

    struct HitRect {
        D2D1_RECT_F r{};
        HitKind kind = HitKind::None;
        int val = 0;
        std::string tag{};
        HitRect() = default;
        HitRect(D2D1_RECT_F rect, HitKind k, int v, std::string t = {})
            : r(rect), kind(k), val(v), tag(std::move(t)) {}
    };

    WallpaperStore& store_;
    ApplyLocalCb onApply_;
    SettingsChangedCb onSettings_;
    TogglePauseCb onTogglePause_;
    NextShaderCb onNextShader_;
    DeleteLocalCb onDelete_;
    WallSettings settings_;
    bool autoPaused_ = false;
    std::wstring autoPauseReason_;

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    HWND searchEdit_ = nullptr;
    float dpi_ = 1.0f;
    int width_ = 1120;
    int height_ = 720;
    bool isBorderlessFs_ = false;
    WINDOWPLACEMENT savedPlacement_{};

    int tab_ = 0; // 0=Shaders, 1=Library, 2=Online Store, 3=Settings
    int page_ = 0;
    int catIndex_ = 0; // 0 = All
    bool catDropdownOpen_ = false;
    int catScrollOffset_ = 0;
    std::wstring searchQuery_;
    std::wstring statusText_ = L"Ready — hover cards or drag & drop any video, GIF, image, or shader.";
    std::wstring toastText_;
    float toastAlpha_ = 0.0f;
    float toastRemaining_ = 0.0f;

    // Download & drag-drop state
    bool busyDownloading_ = false;
    int downloadingStoreIdx_ = -1;
    uint64_t dlBytes_ = 0;
    uint64_t dlTotal_ = 0;

    // Animation state
    float navIndicatorY_ = 84.0f;
    float catDropAnim_ = 0.0f;
    float contentFade_ = 1.0f;
    float switchMuteAnim_ = 0.0f;
    float switchNsfwAnim_ = 0.0f;
    float switchAutoAnim_ = 1.0f;
    double animTime_ = 0.0;
    std::chrono::steady_clock::time_point lastAnimTick_{};
    D2D1_POINT_2F mouseDip_{-100.0f, -100.0f};
    std::unordered_map<int, float> cardHover_;
    bool animTimerOn_ = false;

    std::vector<LocalWallpaper> localItems_;
    std::vector<size_t> filteredLocal_;
    std::unordered_map<std::wstring, size_t> installedByTitle_;

    std::vector<StoreEntry> storeEntries_;
    std::vector<CategoryCount> categories_;
    std::vector<size_t> filteredStore_;
    size_t visibleStoreCount_ = 0;
    bool storeLoaded_ = false;
    bool storeLoading_ = false;
    bool tbRunning_ = false;
    int nativeAlign_ = 1;
    int nativeSearch_ = 2;
    bool nativeTaskView_ = true;
    float tbScrollY_ = 0.0f;

    std::mutex thumbMu_;
    std::unordered_map<std::wstring, ComPtr<ID2D1Bitmap>> thumbBitmaps_;
    std::vector<std::wstring> thumbOrder_;
    std::unordered_map<std::wstring, std::wstring> thumbPaths_;
    std::vector<std::wstring> thumbPending_;

    ComPtr<ID2D1Factory> d2d_;
    ComPtr<ID2D1HwndRenderTarget> rt_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<IDWriteTextFormat> fmtBrand_;
    ComPtr<IDWriteTextFormat> fmtTitle_;
    ComPtr<IDWriteTextFormat> fmtBody_;
    ComPtr<IDWriteTextFormat> fmtSmall_;
    ComPtr<IDWriteTextFormat> fmtMicro_;
    ComPtr<IDWriteTextFormat> fmtCenter_;
    ComPtr<IDWriteTextFormat> fmtCenterBold_;
    ComPtr<IWICImagingFactory> wic_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    HBRUSH darkEditBg_ = nullptr;
    HFONT editFont_ = nullptr;
    std::vector<HitRect> hits_;
};
