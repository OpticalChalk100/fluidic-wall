#pragma once
#include "common.hpp"
#include <functional>
#include <string>
#include <vector>

struct QuickMediaState {
    bool playing = false;
    std::wstring title;
    std::wstring artist;
    std::vector<uint8_t> artBytes;
};

struct QuickLaunchAnchor {
    RECT anchorScreenPx{};
    RECT monitorPx{};
    int dockPosition = 0; // 0=Bottom, 1=Top, 2=Left, 3=Right
    float dpi = 1.0f;
    D2D1_COLOR_F accentA{0.22f, 0.78f, 0.98f, 1.0f};
    D2D1_COLOR_F accentB{0.58f, 0.36f, 0.98f, 1.0f};
    int styleIdx = 12;
};

enum class QuickPage { Main = 0, Wifi = 1, Bluetooth = 2, Audio = 3 };

class QuickPanel {
public:
    QuickPanel() = default;
    ~QuickPanel();

    bool Init(HINSTANCE hInst,
              std::function<void()> onOpenDockSettings,
              std::function<void()> onStatusChanged);
    void Shutdown();

    void OpenOrToggle(const QuickLaunchAnchor& anchor,
                      QuickPage initialPage = QuickPage::Main,
                      const QuickMediaState* media = nullptr);
    void UpdateMedia(const QuickMediaState& media);
    void Close();
    bool IsOpen() const { return open_; }
    HWND Hwnd() const { return hwnd_; }

private:
    struct WifiNet {
        std::wstring ssid;
        std::wstring profile;
        int signal = 0;
        bool secured = true;
        bool connected = false;
        bool hasProfile = false;
    };

    struct BtDevice {
        std::wstring name;
        bool connected = false;
        bool remembered = false;
        uint64_t addr = 0;
    };

    struct AudioDev {
        std::wstring id;
        std::wstring name;
        bool active = false;
    };

    struct TileRects {
        D2D1_RECT_F full{};
        D2D1_RECT_F mainAction{};
        D2D1_RECT_F subAction{};
        bool hasSub = false;
    };

    static LRESULT CALLBACK WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);
    LRESULT WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp);

    void RefreshAllStates(bool scanWifi = false);
    void RefreshWifi(bool doScan);
    void RefreshBluetooth();
    void RefreshAudioDevices();
    void RefreshBrightness();
    void RefreshPowerMode();
    void RefreshBattery();

    void ToggleWifiRadio();
    void ConnectOrDisconnectWifi(size_t idx);
    void ToggleBluetoothRadio();
    void ToggleBluetoothDevice(size_t idx);
    void CyclePowerMode();
    void SetVolume01(float v);
    void ToggleMute();
    void SwitchAudioDevice(const std::wstring& devId);
    void SetBrightnessPct(int pct);
    void SendMediaKey(WORD vk);

    void RepositionAndResize();
    void ComputeLayout();
    void Paint();
    void EnsureResources();
    void DecodeMediaArt();

    HINSTANCE hInst_ = nullptr;
    HWND hwnd_ = nullptr;
    std::function<void()> onOpenDockSettings_;
    std::function<void()> onStatusChanged_;

    bool open_ = false;
    QuickPage page_ = QuickPage::Main;
    QuickLaunchAnchor anchor_{};
    QuickMediaState media_{};
    ULONGLONG lastClosedTick_ = 0;

    // Live hardware/system states
    bool wifiOn_ = false;
    bool hasWifiIface_ = false;
    std::wstring connectedSsid_;
    std::vector<WifiNet> wifiNets_;

    bool btAvailable_ = false;
    bool btOn_ = false;
    std::vector<BtDevice> btDevices_;

    bool volMuted_ = false;
    float volLevel_ = 1.0f;
    std::wstring activeAudioName_;
    std::vector<AudioDev> audioDevs_;

    bool hasBrightness_ = false;
    int brightnessPct_ = 100;
    ULONGLONG lastBriWriteTick_ = 0;

    int powerMode_ = 1; // 0=Efficiency, 1=Balanced, 2=Performance
    bool hasPowerMode_ = false;

    bool hasBat_ = false;
    bool batCharging_ = false;
    int batPct_ = 100;
    int batMinutes_ = -1;

    // Interactive layout & hit testing
    int panelDipW_ = 356;
    int panelDipH_ = 380;
    int scrollOffset_ = 0;
    D2D1_RECT_F rSettingsBtn_{};
    D2D1_RECT_F rDockCfgBtn_{};
    TileRects tiles_[6]{};
    D2D1_RECT_F rMediaPrev_{};
    D2D1_RECT_F rMediaPlay_{};
    D2D1_RECT_F rMediaNext_{};
    D2D1_RECT_F rBriTrack_{};
    D2D1_RECT_F rBriHit_{};
    D2D1_RECT_F rVolMute_{};
    D2D1_RECT_F rVolTrack_{};
    D2D1_RECT_F rVolHit_{};
    D2D1_RECT_F rVolSub_{};
    D2D1_RECT_F rBatBtn_{};
    D2D1_RECT_F rAllSetBtn_{};

    // Sub-page hitboxes
    D2D1_RECT_F rSubBack_{};
    D2D1_RECT_F rSubToggle_{};
    D2D1_RECT_F rSubFooter_{};
    std::vector<D2D1_RECT_F> rListRows_;

    // Mouse interaction state
    int hoverKind_ = 0; // 0=none, 1=tileMain, 2=tileSub, 3=bri, 4=vol, 5=volMute, 6=volSub, 7=settings, 8=dockCfg, 9=bat, 10=allSet, 11=mPrev, 12=mPlay, 13=mNext, 14=subBack, 15=subToggle, 16=subFooter, 17=listRow
    int hoverIdx_ = -1;
    int draggingSlider_ = 0; // 0=none, 1=brightness, 2=volume

    ComPtr<ID2D1Factory> d2d_;
    ComPtr<IWICImagingFactory> wic_;
    ComPtr<IDWriteFactory> dwrite_;
    ComPtr<ID2D1StrokeStyle> roundStroke_;
    ComPtr<ID2D1HwndRenderTarget> rt_;
    ComPtr<ID2D1SolidColorBrush> brush_;
    ComPtr<IDWriteTextFormat> fmtTitle_;
    ComPtr<IDWriteTextFormat> fmtBody_;
    ComPtr<IDWriteTextFormat> fmtSmall_;
    ComPtr<ID2D1Bitmap> artBmp_;
    bool artDirty_ = true;
};
