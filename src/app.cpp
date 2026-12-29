#include "app.hpp"
#include <mmsystem.h>
#include <fstream>
#include <dwmapi.h>

namespace {
constexpr UINT WM_TRAYICON = WM_APP + 1;
constexpr UINT WM_CHECK_STATE_NOW = WM_APP + 2;
constexpr UINT_PTR TIMER_FRAME = 1;
constexpr UINT_PTR TIMER_WATCH = 2;
constexpr UINT_PTR TIMER_RECHECK = 3;

HWND gWallEventHwnd = nullptr;

void CALLBACK OnDesktopWinEvent(HWINEVENTHOOK, DWORD event, HWND hwnd, LONG idObject, LONG, DWORD, DWORD) {
    if (!gWallEventHwnd || idObject != OBJID_WINDOW) return;
    if (event == EVENT_SYSTEM_MINIMIZESTART) {
        PostMessageW(gWallEventHwnd, WM_CHECK_STATE_NOW, 1, 0);
    } else if (event == EVENT_SYSTEM_MINIMIZEEND) {
        PostMessageW(gWallEventHwnd, WM_CHECK_STATE_NOW, 0, 0);
    } else if (event == EVENT_SYSTEM_FOREGROUND) {
        WPARAM isDesktop = 0;
        if (hwnd) {
            wchar_t cls[64] = {};
            GetClassNameW(hwnd, cls, 64);
            if (_wcsicmp(cls, L"Progman") == 0 || _wcsicmp(cls, L"WorkerW") == 0) {
                isDesktop = 1;
            }
        }
        PostMessageW(gWallEventHwnd, WM_CHECK_STATE_NOW, isDesktop, 0);
    }
}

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
        {0.52f, 0.68f, 0.94f, 1.0f}, // Obsidian Mesh
        {0.12f, 0.86f, 0.94f, 1.0f}, // Interactive Ripple
        {0.88f, 0.30f, 0.76f, 1.0f}, // Audio Vortex Rings
        {0.96f, 0.32f, 0.66f, 1.0f}  // Synth Horizon Grid
    };
    static const D2D1_COLOR_F kPalB[] = {
        {0.42f, 0.46f, 0.98f, 1.0f}, // Aurora Silk
        {0.96f, 0.32f, 0.74f, 1.0f}, // Cosmic Nebula
        {0.10f, 0.72f, 0.96f, 1.0f}, // Neon Matrix
        {0.98f, 0.58f, 0.22f, 1.0f}, // Synthwave Horizon
        {0.10f, 0.92f, 0.74f, 1.0f}, // Deep Ocean
        {0.64f, 0.40f, 0.98f, 1.0f}, // Starfield Warp
        {0.94f, 0.22f, 0.52f, 1.0f}, // Ember Drift
        {0.34f, 0.44f, 0.68f, 1.0f}, // Obsidian Mesh
        {0.42f, 0.34f, 0.98f, 1.0f}, // Interactive Ripple
        {0.14f, 0.92f, 0.78f, 1.0f}, // Audio Vortex Rings
        {0.20f, 0.86f, 0.98f, 1.0f}  // Synth Horizon Grid
    };
    int idx = std::clamp(shaderIndex, 0, 10);
    outPrim = kPalA[idx];
    outSec = kPalB[idx];
}
}

FluidicWallApp::FluidicWallApp() = default;
FluidicWallApp::~FluidicWallApp() {
    gWallEventHwnd = nullptr;
    if (winEventHookMin_) { UnhookWinEvent(winEventHookMin_); winEventHookMin_ = nullptr; }
    if (winEventHookFg_) { UnhookWinEvent(winEventHookFg_); winEventHookFg_ = nullptr; }
    SetFastTimer(false);
    RemoveTray();
    taskbar_.Shutdown();
    if (gallery_) gallery_->Close();
    webWall_.Shutdown();
    for (auto& em : extraMonitors_) {
        em->webWall.Shutdown();
        em->renderer.Shutdown();
        if (em->hwnd && IsWindow(em->hwnd)) DestroyWindow(em->hwnd);
    }
    extraMonitors_.clear();
    renderer_.Shutdown();
}

bool FluidicWallApp::Init(HINSTANCE hInst, bool openGalleryAtStart) {
    hInst_ = hInst;
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    LoadConfig();

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProcStatic;
    wc.hInstance = hInst_;
    wc.lpszClassName = L"FluidicWallDesktopHostWnd";
    wc.hIcon = LoadIconW(hInst_, MAKEINTRESOURCEW(101));
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    msgTaskbarCreated_ = RegisterWindowMessageW(L"TaskbarCreated");

    int w = GetSystemMetrics(SM_CXSCREEN);
    int h = GetSystemMetrics(SM_CYSCREEN);
    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
        wc.lpszClassName, L"FluidicWall", WS_POPUP,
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
            settings_.dockReserveSpace = s.dockReserveSpace;
            settings_.activeMonitorTarget = s.activeMonitorTarget;
            settings_.taskbarStyle = s.taskbarStyle;
            settings_.taskbarWidthMode = s.taskbarWidthMode;
            settings_.taskbarOpacity = s.taskbarOpacity;
            settings_.taskbarGlow = s.taskbarGlow;
            renderer_.SetMuted(settings_.muteAudio);
            SyncAutostart(settings_.launchAtLogin, true);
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
    gWallEventHwnd = hwnd_;
    winEventHookMin_ = SetWinEventHook(EVENT_SYSTEM_MINIMIZESTART, EVENT_SYSTEM_MINIMIZEEND, nullptr,
                                       OnDesktopWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    winEventHookFg_ = SetWinEventHook(EVENT_SYSTEM_FOREGROUND, EVENT_SYSTEM_FOREGROUND, nullptr,
                                      OnDesktopWinEvent, 0, 0, WINEVENT_OUTOFCONTEXT | WINEVENT_SKIPOWNPROCESS);
    SetFastTimer(true);

    if (openGalleryAtStart) {
        gallery_->Open(hInst_, settings_);
        gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
    }
    return true;
}

void FluidicWallApp::LoadConfig() {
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
        else if (line.rfind("dockReserve=", 0) == 0) settings_.dockReserveSpace = (line.substr(12) == "1");
        else if (line.rfind("monTarget=", 0) == 0) settings_.activeMonitorTarget = atoi(line.c_str() + 10);
        else if (line.rfind("monSlot=", 0) == 0) {
            std::string v = line.substr(8);
            auto p1 = v.find('|');
            auto p2 = (p1 != std::string::npos) ? v.find('|', p1 + 1) : std::string::npos;
            auto p3 = (p2 != std::string::npos) ? v.find('|', p2 + 1) : std::string::npos;
            if (p1 != std::string::npos && p2 != std::string::npos && p3 != std::string::npos) {
                MonitorSlotConfig mc;
                mc.monitorIndex = atoi(v.substr(0, p1).c_str());
                mc.kind = static_cast<WallpaperKind>(atoi(v.substr(p1 + 1, p2 - p1 - 1).c_str()));
                mc.shaderIndex = atoi(v.substr(p2 + 1, p3 - p2 - 1).c_str());
                mc.mediaPath = Utf8ToWide(v.substr(p3 + 1));
                if (mc.monitorIndex >= 1) settings_.monitorSlots.push_back(std::move(mc));
            }
        }
    }
}

void FluidicWallApp::SaveConfig() {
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
    out << "dockReserve=" << (settings_.dockReserveSpace ? "1" : "0") << "\n";
    out << "monTarget=" << settings_.activeMonitorTarget << "\n";
    for (const auto& mc : settings_.monitorSlots) {
        out << "monSlot=" << mc.monitorIndex << "|" << static_cast<int>(mc.kind) << "|"
            << mc.shaderIndex << "|" << WideToUtf8(mc.mediaPath) << "\n";
    }
}

void FluidicWallApp::RebuildMonitorSlots() {
    auto mons = DesktopHost::EnumMonitors();
    int total = static_cast<int>(mons.size());
    std::vector<int> wantIndices;
    if (total > 1) {
        for (int i = 1; i < total; i++) {
            bool hasOverride = false;
            for (const auto& mc : settings_.monitorSlots) {
                if (mc.monitorIndex == i) { hasOverride = true; break; }
            }
            if (hasOverride || settings_.activeMonitorTarget == -1) wantIndices.push_back(i);
        }
    }
    extraMonitors_.erase(std::remove_if(extraMonitors_.begin(), extraMonitors_.end(),
        [&](const std::unique_ptr<ExtraMonitorSlot>& s) {
            if (std::find(wantIndices.begin(), wantIndices.end(), s->monitorIdx) == wantIndices.end()) {
                s->webWall.Shutdown();
                s->renderer.Shutdown();
                if (s->hwnd && IsWindow(s->hwnd)) DestroyWindow(s->hwnd);
                return true;
            }
            return false;
        }), extraMonitors_.end());

    for (int idx : wantIndices) {
        ExtraMonitorSlot* found = nullptr;
        for (auto& em : extraMonitors_) {
            if (em->monitorIdx == idx) { found = em.get(); break; }
        }
        if (!found) {
            auto em = std::make_unique<ExtraMonitorSlot>();
            em->monitorIdx = idx;
            const auto& r = mons[idx].bounds;
            em->hwnd = CreateWindowExW(
                WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE,
                L"FluidicWallDesktopHostWnd", L"FluidicWallMon", WS_POPUP,
                r.left, r.top, std::max<int>(1, r.right - r.left), std::max<int>(1, r.bottom - r.top),
                nullptr, nullptr, hInst_, nullptr);
            if (em->hwnd) {
                em->host.AttachBehindIcons(em->hwnd, idx);
                em->renderer.Init(em->hwnd);
                found = em.get();
                extraMonitors_.push_back(std::move(em));
            }
        } else if (found->hwnd) {
            found->host.UpdateBounds(found->hwnd, idx);
            RECT rc{};
            GetClientRect(found->hwnd, &rc);
            found->renderer.Resize(rc.right - rc.left, rc.bottom - rc.top);
            found->webWall.Resize(rc.right - rc.left, rc.bottom - rc.top);
        }
        if (!found || !found->hwnd) continue;

        WallpaperKind k = settings_.activeKind;
        int shIdx = settings_.shaderIndex;
        std::wstring mPath = settings_.mediaPath;
        for (const auto& mc : settings_.monitorSlots) {
            if (mc.monitorIndex == idx) {
                k = mc.kind;
                shIdx = mc.shaderIndex;
                mPath = mc.mediaPath;
                break;
            }
        }
        RECT rc{};
        GetClientRect(found->hwnd, &rc);
        int cw = std::max<int>(1, rc.right - rc.left);
        int ch = std::max<int>(1, rc.bottom - rc.top);
        if (k == WallpaperKind::Web && !mPath.empty()) {
            found->renderer.SetPaused(true);
            found->webWall.LoadSource(found->hwnd, mPath, cw, ch);
            found->webWall.SetPaused(settings_.paused || autoPausedByFs_ || found->paused);
        } else {
            found->webWall.Shutdown();
            bool ok = false;
            if (k == WallpaperKind::Video && !mPath.empty()) ok = found->renderer.LoadVideo(mPath, true);
            else if ((k == WallpaperKind::Gif || k == WallpaperKind::Image) && !mPath.empty()) ok = found->renderer.LoadImageOrGif(mPath);
            else if (k == WallpaperKind::Shader && !mPath.empty()) ok = found->renderer.LoadShader(shIdx, mPath);
            if (!ok) found->renderer.LoadShader(shIdx);
            found->renderer.SetPaused(settings_.paused || autoPausedByFs_ || found->paused);
        }
    }
}

void FluidicWallApp::ApplyWallpaperSettings() {
    bool loaded = false;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    int cw = std::max<int>(1, rc.right - rc.left);
    int ch = std::max<int>(1, rc.bottom - rc.top);
    if (settings_.activeKind == WallpaperKind::Web && !settings_.mediaPath.empty()) {
        renderer_.SetPaused(true);
        loaded = webWall_.LoadSource(hwnd_, settings_.mediaPath, cw, ch);
    } else {
        webWall_.Shutdown();
        if (settings_.activeKind == WallpaperKind::Video && !settings_.mediaPath.empty()) {
            loaded = renderer_.LoadVideo(settings_.mediaPath, settings_.muteAudio);
        } else if ((settings_.activeKind == WallpaperKind::Gif || settings_.activeKind == WallpaperKind::Image) && !settings_.mediaPath.empty()) {
            loaded = renderer_.LoadImageOrGif(settings_.mediaPath);
        } else if (settings_.activeKind == WallpaperKind::Shader && !settings_.mediaPath.empty()) {
            loaded = renderer_.LoadShader(settings_.shaderIndex, settings_.mediaPath);
        }
    }
    if (!loaded) {
        webWall_.Shutdown();
        settings_.activeKind = WallpaperKind::Shader;
        settings_.mediaPath.clear();
        renderer_.LoadShader(settings_.shaderIndex);
    }
    bool pausePrim = settings_.paused || autoPausedByFs_;
    renderer_.SetPaused(pausePrim || settings_.activeKind == WallpaperKind::Web);
    webWall_.SetPaused(pausePrim);
    RebuildMonitorSlots();
    {
        D2D1_COLOR_F wpA{}, wpB{};
        ResolveWallpaperPalette(wpA, wpB);
        taskbar_.ApplySettings(settings_, wpA, wpB);
    }
}

void FluidicWallApp::ResolveWallpaperPalette(D2D1_COLOR_F& outPrimary, D2D1_COLOR_F& outSecondary) {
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
void FluidicWallApp::ApplyLocalWallpaper(const LocalWallpaper& item) {
    if (settings_.activeMonitorTarget >= 1) {
        bool updated = false;
        for (auto& mc : settings_.monitorSlots) {
            if (mc.monitorIndex == settings_.activeMonitorTarget) {
                mc.kind = item.kind;
                mc.shaderIndex = (item.shaderIndex >= 0) ? item.shaderIndex : 0;
                mc.mediaPath = (item.kind == WallpaperKind::Shader && item.shaderIndex >= 0) ? L"" : item.path;
                updated = true;
                break;
            }
        }
        if (!updated) {
            MonitorSlotConfig mc;
            mc.monitorIndex = settings_.activeMonitorTarget;
            mc.kind = item.kind;
            mc.shaderIndex = (item.shaderIndex >= 0) ? item.shaderIndex : 0;
            mc.mediaPath = (item.kind == WallpaperKind::Shader && item.shaderIndex >= 0) ? L"" : item.path;
            settings_.monitorSlots.push_back(std::move(mc));
        }
        RebuildMonitorSlots();
    } else {
        settings_.activeKind = item.kind;
        settings_.shaderIndex = (item.shaderIndex >= 0) ? item.shaderIndex : 0;
        settings_.mediaPath = (item.kind == WallpaperKind::Shader && item.shaderIndex >= 0) ? L"" : item.path;
        settings_.paused = false;
        ApplyWallpaperSettings();
    }
    SaveConfig();
    OnCheckState();
    if (gallery_) gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
    SetFastTimer(true);
}

void FluidicWallApp::SyncAutostart(bool enable, bool force) {
    bool legacyRemoved = false;
    HKEY hkRun = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run",
                      0, KEY_QUERY_VALUE | KEY_SET_VALUE, &hkRun) == ERROR_SUCCESS) {
        if (RegQueryValueExW(hkRun, L"FluidicWall", nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS) {
            RegDeleteValueW(hkRun, L"FluidicWall");
            legacyRemoved = true;
        }
        RegCloseKey(hkRun);
    }

    if (enable) {
        HKEY hkSer = nullptr;
        if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Serialize",
                            0, nullptr, 0, KEY_SET_VALUE, nullptr, &hkSer, nullptr) == ERROR_SUCCESS) {
            DWORD zero = 0;
            RegSetValueExW(hkSer, L"StartupDelayInMSec", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&zero), sizeof(zero));
            RegSetValueExW(hkSer, L"WaitForIdleState", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&zero), sizeof(zero));
            RegCloseKey(hkSer);
        }
    }

    wchar_t exe[MAX_PATH] = {};
    GetModuleFileNameW(nullptr, exe, MAX_PATH);
    std::wstring exeStr(exe);
    std::wstring markerVal = exeStr + L"|--minimized";

    std::wstring existingMarker;
    {
        HKEY hkState = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\FluidicWall", 0, KEY_QUERY_VALUE, &hkState) == ERROR_SUCCESS) {
            wchar_t buf[MAX_PATH * 2] = {};
            DWORD cb = sizeof(buf);
            if (RegQueryValueExW(hkState, L"TaskAutostartCmd", nullptr, nullptr,
                                 reinterpret_cast<LPBYTE>(buf), &cb) == ERROR_SUCCESS) {
                existingMarker = buf;
            }
            RegCloseKey(hkState);
        }
    }

    if (!force && !legacyRemoved && enable && existingMarker == markerVal) {
        return;
    }

    struct AutostartJob {
        bool enable;
        std::wstring exe;
        std::wstring marker;
    };
    auto* job = new AutostartJob{enable, exeStr, markerVal};
    QueueUserWorkItem([](LPVOID p) -> DWORD {
        std::unique_ptr<AutostartJob> j(static_cast<AutostartJob*>(p));
        auto xmlEscape = [](const std::wstring& s) {
            std::wstring out;
            out.reserve(s.size() + 8);
            for (wchar_t c : s) {
                if (c == L'&') out += L"&amp;";
                else if (c == L'<') out += L"&lt;";
                else if (c == L'>') out += L"&gt;";
                else if (c == L'"') out += L"&quot;";
                else if (c == L'\'') out += L"&apos;";
                else out += c;
            }
            return out;
        };
        auto runHidden = [](std::wstring cmdLine) -> DWORD {
            STARTUPINFOW si{};
            si.cb = sizeof(si);
            si.dwFlags = STARTF_USESHOWWINDOW;
            si.wShowWindow = SW_HIDE;
            PROCESS_INFORMATION pi{};
            if (!CreateProcessW(nullptr, cmdLine.data(), nullptr, nullptr, FALSE,
                                CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
                return 1;
            }
            WaitForSingleObject(pi.hProcess, 8000);
            DWORD code = 1;
            GetExitCodeProcess(pi.hProcess, &code);
            CloseHandle(pi.hThread);
            CloseHandle(pi.hProcess);
            return code;
        };

        if (j->enable) {
            wchar_t dom[256] = {}, usr[256] = {}, tmpDir[MAX_PATH] = {};
            DWORD nd = GetEnvironmentVariableW(L"USERDOMAIN", dom, 256);
            DWORD nu = GetEnvironmentVariableW(L"USERNAME", usr, 256);
            std::wstring userId = (nd > 0 && nu > 0) ? (std::wstring(dom, nd) + L"\\" + std::wstring(usr, nu))
                                                     : std::wstring(usr, nu);
            if (!GetTempPathW(MAX_PATH, tmpDir)) wcscpy_s(tmpDir, L".\\");
            std::wstring xmlPath = std::wstring(tmpDir) + L"FluidicWall_autostart.xml";

            std::wstring escUser = xmlEscape(userId);
            std::wstring escExe = xmlEscape(j->exe);
            std::wstring xml =
                L"<?xml version=\"1.0\" encoding=\"UTF-16\"?>\r\n"
                L"<Task version=\"1.3\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\r\n"
                L"  <RegistrationInfo><Description>Launch FluidicWall at Windows sign-in</Description></RegistrationInfo>\r\n"
                L"  <Triggers><LogonTrigger><Enabled>true</Enabled><UserId>" + escUser + L"</UserId></LogonTrigger></Triggers>\r\n"
                L"  <Principals><Principal id=\"Author\"><UserId>" + escUser + L"</UserId>"
                L"<LogonType>InteractiveToken</LogonType><RunLevel>LeastPrivilege</RunLevel></Principal></Principals>\r\n"
                L"  <Settings>\r\n"
                L"    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\r\n"
                L"    <DisallowStartIfOnBatteries>false</DisallowStartIfOnBatteries>\r\n"
                L"    <StopIfGoingOnBatteries>false</StopIfGoingOnBatteries>\r\n"
                L"    <AllowHardTerminate>false</AllowHardTerminate>\r\n"
                L"    <StartWhenAvailable>true</StartWhenAvailable>\r\n"
                L"    <RunOnlyIfNetworkAvailable>false</RunOnlyIfNetworkAvailable>\r\n"
                L"    <AllowStartOnDemand>true</AllowStartOnDemand>\r\n"
                L"    <Enabled>true</Enabled>\r\n"
                L"    <Hidden>false</Hidden>\r\n"
                L"    <ExecutionTimeLimit>PT0S</ExecutionTimeLimit>\r\n"
                L"    <Priority>4</Priority>\r\n"
                L"  </Settings>\r\n"
                L"  <Actions Context=\"Author\"><Exec><Command>" + escExe + L"</Command><Arguments>--minimized</Arguments></Exec></Actions>\r\n"
                L"</Task>\r\n";

            HANDLE hf = CreateFileW(xmlPath.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
            if (hf != INVALID_HANDLE_VALUE) {
                DWORD wr = 0;
                uint16_t bom = 0xFEFF;
                WriteFile(hf, &bom, sizeof(bom), &wr, nullptr);
                WriteFile(hf, xml.data(), static_cast<DWORD>(xml.size() * sizeof(wchar_t)), &wr, nullptr);
                CloseHandle(hf);
                DWORD rc = runHidden(L"schtasks.exe /Create /TN \"FluidicWall\" /XML \"" + xmlPath + L"\" /F");
                DeleteFileW(xmlPath.c_str());
                if (rc == 0) {
                    HKEY hkState = nullptr;
                    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\FluidicWall", 0, nullptr, 0,
                                        KEY_SET_VALUE, nullptr, &hkState, nullptr) == ERROR_SUCCESS) {
                        RegSetValueExW(hkState, L"TaskAutostartCmd", 0, REG_SZ,
                                       reinterpret_cast<const BYTE*>(j->marker.c_str()),
                                       static_cast<DWORD>((j->marker.size() + 1) * sizeof(wchar_t)));
                        RegCloseKey(hkState);
                    }
                }
            }
        } else {
            runHidden(L"schtasks.exe /Delete /TN \"FluidicWall\" /F");
            HKEY hkState = nullptr;
            if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\FluidicWall", 0, KEY_SET_VALUE, &hkState) == ERROR_SUCCESS) {
                RegDeleteValueW(hkState, L"TaskAutostartCmd");
                RegCloseKey(hkState);
            }
        }
        return 0;
    }, job, WT_EXECUTEDEFAULT);
}

void FluidicWallApp::InitTray() {
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = hwnd_;
    nid_.uID = 1;
    nid_.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
    nid_.uCallbackMessage = WM_TRAYICON;
    nid_.hIcon = LoadIconW(hInst_, MAKEINTRESOURCEW(101));
    wcscpy_s(nid_.szTip, L"FluidicWall Live Wallpaper Engine");
    trayAdded_ = (Shell_NotifyIconW(NIM_ADD, &nid_) != FALSE);
}

void FluidicWallApp::RemoveTray() {
    if (trayAdded_) {
        Shell_NotifyIconW(NIM_DELETE, &nid_);
        trayAdded_ = false;
    }
}

void FluidicWallApp::ShowTrayMenu() {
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
    AppendMenuW(m, MF_STRING, CMD_EXIT, L"Exit FluidicWall");

    POINT pt{};
    GetCursorPos(&pt);
    SetForegroundWindow(hwnd_);
    TrackPopupMenu(m, TPM_RIGHTBUTTON | TPM_BOTTOMALIGN, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(m);
}

void FluidicWallApp::SetFastTimer(bool enable) {
    if (fastTimer_ != enable) {
        fastTimer_ = enable;
        if (timerPeriodActive_) {
            timeEndPeriod(1);
            timerPeriodActive_ = false;
        }
    }
    if (!hwnd_) return;
    if (enable) {
        if (idleGlassTimer_) {
            KillTimer(hwnd_, TIMER_FRAME);
            idleGlassTimer_ = false;
        }
    } else {
        bool wantIdle = taskbar_.NeedsAnimation();
        if (wantIdle && (!idleGlassTimer_ || idleGlassBat_ != onBattery_)) {
            SetTimer(hwnd_, TIMER_FRAME, onBattery_ ? 145 : 90, nullptr);
            idleGlassTimer_ = true;
            idleGlassBat_ = onBattery_;
        } else if (!wantIdle && idleGlassTimer_) {
            KillTimer(hwnd_, TIMER_FRAME);
            idleGlassTimer_ = false;
        }
    }
}

void FluidicWallApp::OnTick() {
    tickCount_++;
    if (taskbar_.NeedsFastAnimation() || taskbar_.NeedsAnimation()) {
        taskbar_.RenderTick();
    }
    bool keepStrip = renderer_.IsStripOnly() && !settings_.paused && settings_.dockEnabled &&
                     renderer_.CurrentKind() == WallpaperKind::Shader;
    if (!(settings_.paused || autoPausedByFs_) || keepStrip) {
        D2D1_COLOR_F syncA{}, syncB{};
        float syncBeat = 0.0f, syncMix = 0.0f, syncBass = 0.0f, syncMid = 0.0f, syncHigh = 0.0f;
        taskbar_.GetSyncedShaderTheme(syncA, syncB, syncBeat, syncMix, &syncBass, &syncMid, &syncHigh);
        if (!keepStrip && settings_.activeKind == WallpaperKind::Web) {
            POINT cur{};
            GetCursorPos(&cur);
            float cx = static_cast<float>(cur.x) / std::max(1, GetSystemMetrics(SM_CXSCREEN));
            float cy = static_cast<float>(cur.y) / std::max(1, GetSystemMetrics(SM_CYSCREEN));
            webWall_.PostTelemetry(syncBeat, syncBass, syncMid, syncHigh, syncA, syncB, cx, cy);
        } else if (renderer_.CurrentKind() != WallpaperKind::Image) {
            renderer_.SetSyncedTheme(syncA, syncB, syncBeat, syncMix, syncBass, syncMid, syncHigh);
            renderer_.RenderTick();
        }
        if (!keepStrip) {
            for (auto& em : extraMonitors_) {
                if (em->paused) continue;
                if (em->webWall.IsActive()) {
                    em->webWall.PostTelemetry(syncBeat, syncBass, syncMid, syncHigh, syncA, syncB, 0.5f, 0.5f);
                } else if (em->renderer.CurrentKind() != WallpaperKind::Image) {
                    em->renderer.SetSyncedTheme(syncA, syncB, syncBeat, syncMix, syncBass, syncMid, syncHigh);
                    em->renderer.RenderTick();
                }
            }
        }
    }
    bool wantExtra = false;
    for (const auto& em : extraMonitors_) {
        if (!em->paused && (em->webWall.IsActive() || em->renderer.CurrentKind() != WallpaperKind::Image)) { wantExtra = true; break; }
    }
    bool shouldFast = (!(settings_.paused || autoPausedByFs_) && (renderer_.CurrentKind() != WallpaperKind::Image || settings_.activeKind == WallpaperKind::Web || wantExtra))
                   || keepStrip
                   || taskbar_.NeedsFastAnimation();
    if (shouldFast) SetFastTimer(true);
}

void FluidicWallApp::OnCheckState() {
    SYSTEM_POWER_STATUS sps{};
    onBattery_ = (GetSystemPowerStatus(&sps) && sps.ACLineStatus == 0);
    if (hwnd_ && !GetParent(hwnd_)) {
        host_.AttachBehindIcons(hwnd_, 0);
    }
    std::wstring reason;
    bool fs = host_.ShouldPauseWallpaper(hwnd_, settings_.pauseRule, &reason, 0);
    if (!fs && settings_.autoPauseBattery && onBattery_) {
        fs = true;
        reason = L"Battery Saver";
    }

    bool fsOnly = (settings_.pauseRule == 1) ? fs : host_.ShouldPauseWallpaper(hwnd_, 1, nullptr, 0);
    bool batPause = settings_.autoPauseBattery && onBattery_;
    bool stripMode = fs && !settings_.paused && !fsOnly && !batPause && settings_.dockEnabled &&
                     settings_.activeKind == WallpaperKind::Shader && renderer_.CurrentKind() == WallpaperKind::Shader;
    int stripTopPx = 0;
    if (stripMode) {
        RECT wr{};
        GetClientRect(hwnd_, &wr);
        int wh = std::max(1, static_cast<int>(wr.bottom - wr.top));
        int stripH = 128;
        HWND dockHwnd = taskbar_.GetHwnd();
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTOPRIMARY), &mi);
        if (dockHwnd && IsWindowVisible(dockHwnd)) {
            RECT dr{};
            if (GetWindowRect(dockHwnd, &dr)) {
                stripH = std::max(96, static_cast<int>(mi.rcMonitor.bottom - dr.top) + 16);
            }
        } else {
            stripH = std::max(112, static_cast<int>(mi.rcMonitor.bottom - mi.rcWork.bottom) + 28);
        }
        stripTopPx = std::clamp(wh - stripH, 0, std::max(0, wh - 1));
    }
    bool prevStrip = renderer_.IsStripOnly();
    if (fs != autoPausedByFs_ || (fs && reason != autoPauseReason_) || stripMode != prevStrip) {
        autoPausedByFs_ = fs;
        autoPauseReason_ = fs ? reason : L"";
        renderer_.SetStripOnly(stripMode, stripTopPx);
        renderer_.SetPaused(settings_.paused || (!stripMode && autoPausedByFs_) || settings_.activeKind == WallpaperKind::Web);
        webWall_.SetPaused(settings_.paused || autoPausedByFs_);
        if (gallery_ && gallery_->IsOpen()) {
            gallery_->UpdateSettingsSnapshot(settings_, autoPausedByFs_, autoPauseReason_);
        }
    } else if (stripMode) {
        renderer_.SetStripOnly(true, stripTopPx);
    }
    for (auto& em : extraMonitors_) {
        bool eFs = em->host.ShouldPauseWallpaper(em->hwnd, settings_.pauseRule, nullptr, em->monitorIdx);
        bool eff = settings_.paused || eFs || batPause;
        if (eff != em->paused) {
            em->paused = eff;
            em->renderer.SetPaused(eff || em->webWall.IsActive());
            em->webWall.SetPaused(eff);
        }
    }
    taskbar_.UpdateState(fsOnly, settings_.paused || fsOnly);

    bool wantExtra = false;
    for (const auto& em : extraMonitors_) {
        if (!em->paused && (em->webWall.IsActive() || em->renderer.CurrentKind() != WallpaperKind::Image)) { wantExtra = true; break; }
    }
    bool shouldAnimate = (!(settings_.paused || autoPausedByFs_) && (renderer_.CurrentKind() != WallpaperKind::Image || settings_.activeKind == WallpaperKind::Web || wantExtra))
                      || stripMode
                      || taskbar_.NeedsFastAnimation();
    SetFastTimer(shouldAnimate);
}

int FluidicWallApp::Run() {
    MSG msg{};
    for (;;) {
        if (!fastTimer_) {
            BOOL gm = GetMessageW(&msg, nullptr, 0, 0);
            if (gm <= 0) break;
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        } else {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                if (msg.message == WM_QUIT) return static_cast<int>(msg.wParam);
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            if (!fastTimer_) continue;
            tickCount_++;
            bool wantTb = taskbar_.NeedsFastAnimation();
            bool keepStrip = renderer_.IsStripOnly() && !settings_.paused && settings_.dockEnabled &&
                             renderer_.CurrentKind() == WallpaperKind::Shader;
            bool wantWp = (!(settings_.paused || autoPausedByFs_) && (renderer_.CurrentKind() != WallpaperKind::Image || settings_.activeKind == WallpaperKind::Web || !extraMonitors_.empty()))
                       || keepStrip;
            if (!wantTb && !wantWp) {
                SetFastTimer(false);
                continue;
            }
            bool batThrottle = onBattery_ && !wantTb && ((tickCount_ & 1) != 0);
            if (wantTb || (!batThrottle && taskbar_.NeedsAnimation())) {
                taskbar_.RenderTick();
            }
            bool presented = false;
            if (wantWp && !batThrottle) {
                D2D1_COLOR_F syncA{}, syncB{};
                float syncBeat = 0.0f, syncMix = 0.0f, syncBass = 0.0f, syncMid = 0.0f, syncHigh = 0.0f;
                taskbar_.GetSyncedShaderTheme(syncA, syncB, syncBeat, syncMix, &syncBass, &syncMid, &syncHigh);
                if (!keepStrip && settings_.activeKind == WallpaperKind::Web) {
                    POINT cur{};
                    GetCursorPos(&cur);
                    float cx = static_cast<float>(cur.x) / std::max(1, GetSystemMetrics(SM_CXSCREEN));
                    float cy = static_cast<float>(cur.y) / std::max(1, GetSystemMetrics(SM_CYSCREEN));
                    webWall_.PostTelemetry(syncBeat, syncBass, syncMid, syncHigh, syncA, syncB, cx, cy);
                } else if (renderer_.CurrentKind() != WallpaperKind::Image) {
                    renderer_.SetSyncedTheme(syncA, syncB, syncBeat, syncMix, syncBass, syncMid, syncHigh);
                    presented = renderer_.RenderTick();
                }
                if (!keepStrip) {
                    for (auto& em : extraMonitors_) {
                    if (em->paused) continue;
                    if (em->webWall.IsActive()) {
                        em->webWall.PostTelemetry(syncBeat, syncBass, syncMid, syncHigh, syncA, syncB, 0.5f, 0.5f);
                    } else if (em->renderer.CurrentKind() != WallpaperKind::Image) {
                        em->renderer.SetSyncedTheme(syncA, syncB, syncBeat, syncMix, syncBass, syncMid, syncHigh);
                        em->renderer.RenderTick();
                    }
                }
                }
            }
            if (!presented) {
                auto t0 = std::chrono::steady_clock::now();
                HRESULT hr = DwmFlush();
                auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
                if (FAILED(hr) || ms < 4) Sleep(16);
            }
        }
    }
    return static_cast<int>(msg.wParam);
}

LRESULT CALLBACK FluidicWallApp::WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    FluidicWallApp* app = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        app = static_cast<FluidicWallApp*>(cs->lpCreateParams);
        app->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(app));
    } else {
        app = reinterpret_cast<FluidicWallApp*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return app ? app->WndProc(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT FluidicWallApp::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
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
        case WM_CHECK_STATE_NOW:
            if (wp == 1 && renderer_.IsStripOnly() && !settings_.paused &&
                settings_.activeKind == WallpaperKind::Shader && renderer_.CurrentKind() == WallpaperKind::Shader) {
                renderer_.SetStripOnly(false, 0);
                renderer_.SetPaused(false);
                renderer_.RenderTick();
                SetTimer(hwnd_, TIMER_RECHECK, 160, nullptr);
                SetFastTimer(true);
            } else {
                static std::chrono::steady_clock::time_point sLastFgCheck{};
                auto nowCk = std::chrono::steady_clock::now();
                if (wp == 1 || sLastFgCheck.time_since_epoch().count() == 0 ||
                    nowCk - sLastFgCheck >= std::chrono::milliseconds(65)) {
                    sLastFgCheck = nowCk;
                    OnCheckState();
                } else {
                    SetTimer(hwnd_, TIMER_RECHECK, 80, nullptr);
                }
            }
            return 0;

        case WM_TIMER:
            if (wp == TIMER_FRAME) OnTick();
            else if (wp == TIMER_WATCH) OnCheckState();
            else if (wp == TIMER_RECHECK) {
                KillTimer(hwnd_, TIMER_RECHECK);
                OnCheckState();
            }
            return 0;

        case WM_DISPLAYCHANGE:
        case WM_DPICHANGED: {
            host_.UpdateBounds(hwnd_, 0);
            RECT rc{};
            GetClientRect(hwnd_, &rc);
            renderer_.Resize(rc.right - rc.left, rc.bottom - rc.top);
            webWall_.Resize(rc.right - rc.left, rc.bottom - rc.top);
            RebuildMonitorSlots();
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
                    webWall_.Shutdown();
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
                    SyncAutostart(settings_.launchAtLogin, true);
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
            webWall_.Shutdown();
            for (auto& em : extraMonitors_) {
                em->webWall.Shutdown();
                em->renderer.Shutdown();
                if (em->hwnd && IsWindow(em->hwnd)) DestroyWindow(em->hwnd);
            }
            extraMonitors_.clear();
            taskbar_.Shutdown();
            PostQuitMessage(0);
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
