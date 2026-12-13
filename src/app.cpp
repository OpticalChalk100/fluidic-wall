#include "app.hpp"
#include <mmsystem.h>
#include <fstream>
#include <dwmapi.h>

namespace {
constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT_PTR TIMER_FRAME = 1;
constexpr UINT_PTR TIMER_WATCH = 2;

constexpr UINT CMD_GALLERY = 3001;
constexpr UINT CMD_PAUSE = 3002;
constexpr UINT CMD_NEXT_SHADER = 3003;
constexpr UINT CMD_MUTE = 3004;
constexpr UINT CMD_FS_PAUSE = 3005;
constexpr UINT CMD_AUTOSTART = 3006;
constexpr UINT CMD_EXIT = 3007;

void AdaptiveShaderDualFor(int shaderIndex, D2D1_COLOR_F& outPrim, D2D1_COLOR_F& outSec) {
    static const D2D1_COLOR_F kPalA[] = {
        {0.18f, 0.88f, 0.78f, 1.0f}, // Aurora Silk
        {0.62f, 0.36f, 0.98f, 1.0f}, // Cosmic Nebula
        {0.14f, 0.96f, 0.52f, 1.0f}, // Neon Matrix
        {0.96f, 0.28f, 0.68f, 1.0f}, // Synthwave Horizon
        {0.16f, 0.76f, 0.96f, 1.0f}, // Deep Ocean
        {0.34f, 0.62f, 1.00f, 1.0f}, // Starfield Warp
        {0.98f, 0.54f, 0.20f, 1.0f}, // Ember Drift
        {0.52f, 0.68f, 0.94f, 1.0f}  // Obsidian Mesh
    };
    static const D2D1_COLOR_F kPalB[] = {
        {0.42f, 0.46f, 0.98f, 1.0f}, // Aurora Silk
        {0.96f, 0.32f, 0.74f, 1.0f}, // Cosmic Nebula
        {0.10f, 0.72f, 0.96f, 1.0f}, // Neon Matrix
        {0.98f, 0.58f, 0.22f, 1.0f}, // Synthwave Horizon
        {0.10f, 0.92f, 0.74f, 1.0f}, // Deep Ocean
        {0.64f, 0.40f, 0.98f, 1.0f}, // Starfield Warp
        {0.94f, 0.22f, 0.52f, 1.0f}, // Ember Drift
        {0.34f, 0.44f, 0.68f, 1.0f}  // Obsidian Mesh
    };
    int idx = std::clamp(shaderIndex, 0, 7);
    outPrim = kPalA[idx];
    outSec = kPalB[idx];
}
}

PulseWallApp::PulseWallApp() = default;
PulseWallApp::~PulseWallApp() {
    SetFastTimer(false);
    RemoveTray();
    taskbar_.Shutdown();
    if (gallery_) gallery_->Close();
    renderer_.Shutdown();
}

bool PulseWallApp::Init(HINSTANCE hInst, bool openGalleryAtStart) {
    hInst_ = hInst;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    LoadConfig();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProcStatic;
    wc.hInstance = hInst_;
    wc.lpszClassName = L"PulseWallDesktopHostWnd";
    wc.hIcon = LoadIconW(hInst_, MAKEINTRESOURCEW(101));
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    msgTaskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");

    int w = GetSystemMetrics(SM_CXSCREEN);
    int h = GetSystemMetrics(SM_CYSCREEN);
    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"PulseWall", WS_POPUP,
        0, 0, std::max(1, w), std::max(1, h),
        nullptr, nullptr, hInst_, this);
    if (!hwnd_) return false;

    host_.AttachBehindIcons(hwnd_);
    if (!renderer_.Init(hwnd_)) return false;
    renderer_.GenerateAllBuiltinThumbnails(store_.GetThumbDir());
    taskbar_.Init(hInst_, [this]() {
        if (gallery_) {
            gallery_->Open(hInst_, settings_);
            gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
        }
    }, [this](int newPos) {
        settings_.dockPosition = std::clamp(newPos, 0, 3);
        SaveConfig();
        OnCheckState();
        if (gallery_) {
            gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
        }
    });

    gallery_ = std::make_unique<GalleryWindow>(
        store_,
        [this](const LocalWallpaper& item) { ApplyLocalWallpaper(item); },
        [this](const WallSettings& s) {
            settings_.muteAudio = s.muteAudio;
            settings_.pauseRule = s.pauseRule;
            settings_.launchAtLogin = s.launchAtLogin;
            settings_.allowNsfw = s.allowNsfw;
            settings_.dockEnabled = s.dockEnabled;
            settings_.dockPosition = s.dockPosition;
            settings_.dockShape = s.dockShape;
            settings_.dockAlign = s.dockAlign;
            settings_.dockHoverFx = s.dockHoverFx;
            settings_.dockIconSize = s.dockIconSize;
            settings_.dockCorners = s.dockCorners;
            settings_.dockShowSearch = s.dockShowSearch;
            settings_.dockShowClock = s.dockShowClock;
            settings_.dockFollowVideo = s.dockFollowVideo;
            settings_.taskbarStyle = s.taskbarStyle;
            settings_.taskbarWidthMode = s.taskbarWidthMode;
            settings_.taskbarOpacity = s.taskbarOpacity;
            settings_.taskbarGlow = s.taskbarGlow;
            renderer_.SetMuted(settings_.muteAudio);
            SyncAutostart(settings_.launchAtLogin);
            {
                D2D1_COLOR_F wpA{}, wpB{};
                ResolveWallpaperPalette(wpA, wpB);
                taskbar_.ApplySettings(settings_, wpA, wpB);
            }
            SaveConfig();
            OnCheckState();
            if (gallery_) gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
        },
        [this]() {
            settings_.paused = !settings_.paused;
            renderer_.SetPaused(settings_.paused || autoPausedByFs_);
            SaveConfig();
            OnCheckState();
            if (gallery_) gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
        },
        [this]() {
            settings_.activeKind = WallpaperKind::Shader;
            settings_.mediaPath.clear();
            settings_.shaderIndex = (settings_.shaderIndex + 1) % VideoShaderRenderer::BuiltinShaderCount();
            settings_.paused = false;
            ApplyWallpaperSettings();
            SaveConfig();
            OnCheckState();
            if (gallery_) gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
        },
        [this](const LocalWallpaper& item) -> bool {
            bool isCur = (!settings_.mediaPath.empty() && _wcsicmp(settings_.mediaPath.c_str(), item.path.c_str()) == 0);
            if (!isCur && item.id.rfind(L"local:", 0) == 0 && !settings_.mediaPath.empty()) {
                std::wstring folder = GetWallDataDir() + L"\\Library\\" + item.id.substr(6) + L"\\";
                if (settings_.mediaPath.size() >= folder.size() &&
                    _wcsnicmp(settings_.mediaPath.c_str(), folder.c_str(), folder.size()) == 0) {
                    isCur = true;
                }
            }
            if (isCur) {
                settings_.activeKind = WallpaperKind::Shader;
                settings_.shaderIndex = 0;
                settings_.mediaPath.clear();
                settings_.paused = false;
                ApplyWallpaperSettings();
                SaveConfig();
                OnCheckState();
            }
            bool ok = store_.DeleteLocalWallpaper(item);
            if (gallery_) gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
            return ok;
        });

    ApplyWallpaperSettings();
    {
                D2D1_COLOR_F wpA{}, wpB{};
                ResolveWallpaperPalette(wpA, wpB);
                taskbar_.ApplySettings(settings_, wpA, wpB);
            }
    SyncAutostart(settings_.launchAtLogin);
    InitTray();
    OnCheckState();

    SetTimer(hwnd_, TIMER_WATCH, 350, nullptr);
    SetFastTimer(true);

    if (openGalleryAtStart) {
        gallery_->Open(hInst_, settings_);
        gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
    }
    return true;
}

void PulseWallApp::LoadConfig() {
    std::wstring path = GetWallDataDir() + L"\\config.dat";
    std::ifstream in(WideToUtf8(path), std::ios::binary);
    if (!in.is_open()) return;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (line.rfind("kind=", 0) == 0) settings_.activeKind = static_cast<WallpaperKind>(atoi(line.c_str() + 5));
        else if (line.rfind("shader=", 0) == 0) settings_.shaderIndex = atoi(line.c_str() + 7);
        else if (line.rfind("media=", 0) == 0) settings_.mediaPath = Utf8ToWide(line.substr(6));
        else if (line.rfind("mute=", 0) == 0) settings_.muteAudio = (line.substr(5) == "1");
        else if (line.rfind("pauseRule=", 0) == 0) settings_.pauseRule = std::clamp(atoi(line.c_str() + 10), 0, 2);
        else if (line.rfind("fs=", 0) == 0) settings_.pauseRule = (line.substr(3) == "1") ? 0 : 2;
        else if (line.rfind("bat=", 0) == 0) settings_.autoPauseBattery = (line.substr(4) == "1");
        else if (line.rfind("autostart=", 0) == 0) settings_.launchAtLogin = (line.substr(10) == "1");
        else if (line.rfind("nsfw=", 0) == 0) settings_.allowNsfw = (line.substr(5) == "1");
        else if (line.rfind("tbStyle=", 0) == 0) settings_.taskbarStyle = std::clamp(atoi(line.c_str() + 8), 0, TaskbarStyler::StyleCount() - 1);
        else if (line.rfind("tbWidth=", 0) == 0) settings_.taskbarWidthMode = std::clamp(atoi(line.c_str() + 8), 0, 2);
        else if (line.rfind("tbOpacity=", 0) == 0) settings_.taskbarOpacity = std::clamp(atoi(line.c_str() + 10), 0, 2);
        else if (line.rfind("tbGlow=", 0) == 0) settings_.taskbarGlow = (line.substr(7) == "1");
        else if (line.rfind("dockOn=", 0) == 0) settings_.dockEnabled = (line.substr(7) == "1");
        else if (line.rfind("dockPos=", 0) == 0) settings_.dockPosition = std::clamp(atoi(line.c_str() + 8), 0, 3);
        else if (line.rfind("dockShape=", 0) == 0) settings_.dockShape = std::clamp(atoi(line.c_str() + 10), 0, 5);
        else if (line.rfind("dockAlign=", 0) == 0) settings_.dockAlign = std::clamp(atoi(line.c_str() + 10), 0, 2);
        else if (line.rfind("dockHover=", 0) == 0) settings_.dockHoverFx = std::clamp(atoi(line.c_str() + 10), 0, 3);
        else if (line.rfind("dockSize=", 0) == 0) settings_.dockIconSize = std::clamp(atoi(line.c_str() + 9), 0, 2);
        else if (line.rfind("dockCorners=", 0) == 0) settings_.dockCorners = std::clamp(atoi(line.c_str() + 12), 0, 2);
        else if (line.rfind("dockSearch=", 0) == 0) settings_.dockShowSearch = (line.substr(11) == "1");
        else if (line.rfind("dockClock=", 0) == 0) settings_.dockShowClock = (line.substr(10) == "1");
        else if (line.rfind("dockFollow=", 0) == 0) settings_.dockFollowVideo = (line.substr(11) == "1");
    }
}

void PulseWallApp::SaveConfig() {
    std::wstring path = GetWallDataDir() + L"\\config.dat";
    std::ofstream out(WideToUtf8(path), std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return;
    out << "kind=" << static_cast<int>(settings_.activeKind) << "\n";
    out << "shader=" << settings_.shaderIndex << "\n";
    out << "media=" << WideToUtf8(settings_.mediaPath) << "\n";
    out << "mute=" << (settings_.muteAudio ? "1" : "0") << "\n";
    out << "pauseRule=" << settings_.pauseRule << "\n";
    out << "bat=" << (settings_.autoPauseBattery ? "1" : "0") << "\n";
    out << "autostart=" << (settings_.launchAtLogin ? "1" : "0") << "\n";
    out << "nsfw=" << (settings_.allowNsfw ? "1" : "0") << "\n";
    out << "tbStyle=" << settings_.taskbarStyle << "\n";
    out << "tbWidth=" << settings_.taskbarWidthMode << "\n";
    out << "tbOpacity=" << settings_.taskbarOpacity << "\n";
    out << "tbGlow=" << (settings_.taskbarGlow ? "1" : "0") << "\n";
    out << "dockOn=" << (settings_.dockEnabled ? "1" : "0") << "\n";
    out << "dockPos=" << settings_.dockPosition << "\n";
    out << "dockShape=" << settings_.dockShape << "\n";
    out << "dockAlign=" << settings_.dockAlign << "\n";
    out << "dockHover=" << settings_.dockHoverFx << "\n";
    out << "dockSize=" << settings_.dockIconSize << "\n";
    out << "dockCorners=" << settings_.dockCorners << "\n";
    out << "dockSearch=" << (settings_.dockShowSearch ? "1" : "0") << "\n";
    out << "dockClock=" << (settings_.dockShowClock ? "1" : "0") << "\n";
    out << "dockFollow=" << (settings_.dockFollowVideo ? "1" : "0") << "\n";
}

void PulseWallApp::ApplyWallpaperSettings() {
    bool loaded = false;
    if (settings_.activeKind == WallpaperKind::Video && !settings_.mediaPath.empty()) {
        loaded = renderer_.LoadVideo(settings_.mediaPath, settings_.muteAudio);
    } else if ((settings_.activeKind == WallpaperKind::Gif || settings_.activeKind == WallpaperKind::Image) && !settings_.mediaPath.empty()) {
        loaded = renderer_.LoadImageOrGif(settings_.mediaPath);
    } else if (settings_.activeKind == WallpaperKind::Shader && !settings_.mediaPath.empty()) {
        loaded = renderer_.LoadShader(settings_.shaderIndex, settings_.mediaPath);
    }
    if (!loaded) {
        settings_.activeKind = WallpaperKind::Shader;
        settings_.mediaPath.clear();
        renderer_.LoadShader(settings_.shaderIndex);
    }
    renderer_.SetPaused(settings_.paused || autoPausedByFs_);
    {
        D2D1_COLOR_F wpA{}, wpB{};
        ResolveWallpaperPalette(wpA, wpB);
        taskbar_.ApplySettings(settings_, wpA, wpB);
    }
}

void PulseWallApp::ResolveWallpaperPalette(D2D1_COLOR_F& outPrimary, D2D1_COLOR_F& outSecondary) {
    std::wstring key = std::to_wstring(static_cast<int>(settings_.activeKind)) + L"|" +
                       std::to_wstring(settings_.shaderIndex) + L"|" + settings_.mediaPath;
    if (key == cachedPalKey_) {
        outPrimary = cachedPalPrim_;
        outSecondary = cachedPalSec_;
        return;
    }

    AdaptiveShaderDualFor(settings_.shaderIndex, outPrimary, outSecondary);

    if (!settings_.mediaPath.empty()) {
        std::vector<std::wstring> cands;
        if (settings_.activeKind == WallpaperKind::Image || settings_.activeKind == WallpaperKind::Gif) {
            cands.push_back(settings_.mediaPath);
        } else {
            auto locals = store_.ScanLocalAndBuiltin();
            for (const auto& w : locals) {
                if (!w.path.empty() && _wcsicmp(w.path.c_str(), settings_.mediaPath.c_str()) == 0) {
                    if (!w.thumbPath.empty()) cands.push_back(w.thumbPath);
                    else {
                        std::wstring gen;
                        if (store_.EnsureVideoThumbnail(w, gen) && !gen.empty()) cands.push_back(gen);
                    }
                    break;
                }
            }
            auto slash = settings_.mediaPath.find_last_of(L"\\/");
            if (slash != std::wstring::npos) {
                std::wstring dir = settings_.mediaPath.substr(0, slash);
                cands.push_back(dir + L"\\thumbnail.jpg");
                cands.push_back(dir + L"\\thumbnail.png");
                cands.push_back(dir + L"\\preview.gif");
            }
        }

        ComPtr<IWICImagingFactory> wic;
        if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.Put()))) && wic) {
            for (const auto& path : cands) {
                if (TaskbarStyler::SampleFilePalette(wic.Get(), path, outPrimary, outSecondary)) break;
            }
        }
    }

    cachedPalKey_ = key;
    cachedPalPrim_ = outPrimary;
    cachedPalSec_ = outSecondary;
}

// Sample screen colors from the video playback area (exclude dock region)
// so dock accents follow actual video frame colors when watching videos
void PulseWallApp::ApplyLocalWallpaper(const LocalWallpaper& item) {
    settings_.activeKind = item.kind;
    settings_.shaderIndex = (item.shaderIndex >= 0) ? item.shaderIndex : 0;
    settings_.mediaPath = (item.kind == WallpaperKind::Shader && item.shaderIndex >= 0) ? L"" : item.path;
    settings_.paused = false;
    ApplyWallpaperSettings();
    SaveConfig();
    OnCheckState();
    if (gallery_) gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
    SetFastTimer(true);
}

void PulseWallApp::SyncAutostart(bool enable) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS) {
        if (enable) {
            wchar_t exe[MAX_PATH] = {};
            GetModuleFileNameW(nullptr, exe, MAX_PATH);
            std::wstring val = std::wstring(L"\"") + exe + L"\" --minimized";
            RegSetValueExW(hk, L"PulseWall", 0, REG_SZ, reinterpret_cast<const BYTE*>(val.c_str()),
                           static_cast<DWORD>((val.size() + 1) * sizeof(wchar_t)));
        } else {
            RegDeleteValueW(hk, L"PulseWall");
        }
        RegCloseKey(hk);
    }
}

void PulseWallApp::InitTray() {
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid_.uCallbackMessage = WM_TRAYICON;
    nid_.hIcon = LoadIconW(hInst_, MAKEINTRESOURCEW(101));
    wcscpy_s(nid_.szTip, L"PulseWall Live Wallpaper Engine");
    trayAdded_ = (Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE);
}

void PulseWallApp::RemoveTray() {
    if (trayAdded_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        trayAdded_ = false;
    }
}

void PulseWallApp::ShowTrayMenu() {
    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, CMD_GALLERY, L"Open Wallpaper Gallery & Store...");
    AppendMenuW(m, MF_STRING, CMD_PAUSE, settings_.paused ? L"Resume Wallpaper" : L"Pause Wallpaper");
    AppendMenuW(m, MF_STRING, CMD_NEXT_SHADER, L"Next Built-in Shader");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING | (settings_.muteAudio ? MF_CHECKED : 0), CMD_MUTE, L"Mute Video Audio");
    const wchar_t* pauseLbl = (settings_.pauseRule == 0) ? L"Auto-Pause: Maximized / >=95% / FS"
                          : (settings_.pauseRule == 1) ? L"Auto-Pause: Fullscreen Only"
                                                       : L"Auto-Pause: Never";
    AppendMenuW(m, MF_STRING | (settings_.pauseRule != 2 ? MF_CHECKED : 0), CMD_FS_PAUSE, pauseLbl);
    AppendMenuW(m, MF_STRING | (settings_.launchAtLogin ? MF_CHECKED : 0), CMD_AUTOSTART, L"Launch at Windows Sign-in");
    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(m, MF_STRING, CMD_EXIT, L"Exit PulseWall");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(m);
}

void PulseWallApp::SetFastTimer(bool enable) {
    if (enable) {
        if (!timerPeriodActive_) {
            timeBeginPeriod(1);
            timerPeriodActive_ = true;
        }
        if (!fastTimer_ && hwnd_) {
            SetTimer(hwnd_, TIMER_FRAME, 8, nullptr); // 120 Hz supersampled pacing for silky Liquid Glass waves
            fastTimer_ = true;
        }
    } else {
        if (fastTimer_ && hwnd_) {
            KillTimer(hwnd_, TIMER_FRAME);
            fastTimer_ = false;
        }
        if (timerPeriodActive_) {
            timeEndPeriod(1);
            timerPeriodActive_ = false;
        }
    }
}

void PulseWallApp::OnTick() {
    tickCount_++;
    if (taskbar_.NeedsAnimation()) {
        taskbar_.RenderTick();
    }
    if (!(settings_.paused || autoPausedByFs_) && (tickCount_ % 2 == 0)) {
        renderer_.RenderTick();
    }
}

void PulseWallApp::OnCheckState() {
    std::wstring reason;
    bool fs = host_.ShouldPauseWallpaper(hwnd_, settings_.pauseRule, &reason);

    bool fsOnly = (settings_.pauseRule == 1) ? fs : host_.ShouldPauseWallpaper(hwnd_, 1, nullptr);
    if (fs != autoPausedByFs_ || (fs && reason != autoPauseReason_)) {
        autoPausedByFs_ = fs;
        autoPauseReason_ = fs ? reason : L"";
        renderer_.SetPaused(settings_.paused || autoPausedByFs_);
        if (gallery_ && gallery_->IsOpen()) {
            gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
        }
    }
    taskbar_.UpdateState(fsOnly, settings_.paused || autoPausedByFs_);

    bool shouldAnimate = (!(settings_.paused || autoPausedByFs_) && (renderer_.CurrentKind() != WallpaperKind::Image))
                      || taskbar_.NeedsAnimation();
    SetFastTimer(shouldAnimate);
}

int PulseWallApp::Run() {
    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0)) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK PulseWallApp::WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    PulseWallApp* app = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        app = static_cast<PulseWallApp*>(cs->lpCreateParams);
        app->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    } else {
        app = reinterpret_cast<PulseWallApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return app ? app->WndProc(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT PulseWallApp::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    if (msg == msgTaskbarCreated_ && msgTaskbarCreated_ != 0) {
        host_.AttachBehindIcons(hwnd_);
        {
                D2D1_COLOR_F wpA{}, wpB{};
                ResolveWallpaperPalette(wpA, wpB);
                taskbar_.ApplySettings(settings_, wpA, wpB);
            }
        InitTray();
        return 0;
    }
    switch (msg) {
        case WM_TIMER:
            if (wp == TIMER_FRAME) OnTick();
            else if (wp == TIMER_WATCH) OnCheckState();
            return 0;

        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED: {
            host_.UpdateBounds(hwnd_);
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            renderer_.Resize(rc.right - rc.left, rc.bottom - rc.top);
            {
                D2D1_COLOR_F wpA{}, wpB{};
                ResolveWallpaperPalette(wpA, wpB);
                taskbar_.ApplySettings(settings_, wpA, wpB);
            }
            return 0;
        }

        case WM_TRAYICON:
            if (lp == WM_LBUTTONDBLCLK) {
                if (gallery_) {
                    gallery_->Open(hInst_, settings_);
                    gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
                }
            } else if (lp == WM_RBUTTONUP) {
                ShowTrayMenu();
            }
            return 0;

        case WM_COMMAND:
            switch (LOWORD(wp)) {
                case CMD_GALLERY:
                    if (gallery_) {
                        gallery_->Open(hInst_, settings_);
                        gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
                    }
                    break;
                case CMD_PAUSE:
                    settings_.paused = !settings_.paused;
                    renderer_.SetPaused(settings_.paused || autoPausedByFs_);
                    SaveConfig();
                    OnCheckState();
                    if (gallery_) gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
                    break;
                case CMD_NEXT_SHADER:
                    settings_.activeKind = WallpaperKind::Shader;
                    settings_.mediaPath.clear();
                    settings_.shaderIndex = (settings_.shaderIndex + 1) % VideoShaderRenderer::BuiltinShaderCount();
                    settings_.paused = false;
                    ApplyWallpaperSettings();
                    SaveConfig();
                    OnCheckState();
                    if (gallery_) gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
                    break;
                case CMD_MUTE:
                    settings_.muteAudio = !settings_.muteAudio;
                    renderer_.SetMuted(settings_.muteAudio);
                    SaveConfig();
                    if (gallery_) gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
                    break;
                case CMD_FS_PAUSE:
                    settings_.pauseRule = (settings_.pauseRule + 1) % 3;
                    SaveConfig();
                    OnCheckState();
                    if (gallery_) gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
                    break;
                case CMD_AUTOSTART:
                    settings_.launchAtLogin = !settings_.launchAtLogin;
                    SyncAutostart(settings_.launchAtLogin);
                    SaveConfig();
                    if (gallery_) gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
                    break;
                case CMD_EXIT:
                    DestroyWindow(hwnd_);
                    break;
            }
            return 0;

        case WM_ENDSESSION:
            if (wp) taskbar_.Shutdown();
            return 0;

        case WM_DESTROY:
            taskbar_.Shutdown();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
