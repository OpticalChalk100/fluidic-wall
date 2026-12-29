#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#include <wlanapi.h>
#include "taskbar_styler.hpp"
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <audioclient.h>
#include <mmreg.h>
#include <propsys.h>
#include <dwmapi.h>
#include <roapi.h>
#include <winstring.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <tlhelp32.h>
#include <windowsx.h>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <thread>

namespace {

bool IsOwnedOrSelfFg(HWND target) {
    HWND fg = GetForegroundWindow();
    if (!fg || !target) return false;
    if (fg == target) return true;
    if (GetAncestor(fg, GA_ROOTOWNER) == target) return true;
    HWND core = FindWindowExW(target, nullptr, L"Windows.UI.Core.CoreWindow", nullptr);
    return core && fg == core;
}

void ForceForegroundWindow(HWND h) {
    if (!h || !IsWindow(h)) return;
    if (IsIconic(h)) ShowWindow(h, SW_RESTORE);
    else if (!IsWindowVisible(h)) ShowWindow(h, SW_SHOW);

    AllowSetForegroundWindow(ASFW_ANY);
    HWND fg = GetForegroundWindow();
    DWORD fgTid = fg ? GetWindowThreadProcessId(fg, nullptr) : 0;
    DWORD curTid = GetCurrentThreadId();
    bool attached = (fgTid != 0 && fgTid != curTid) ? (AttachThreadInput(curTid, fgTid, TRUE) != 0) : false;

    SetWindowPos(h, HWND_TOP, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    BringWindowToTop(h);
    SetForegroundWindow(h);

    if (attached) AttachThreadInput(curTid, fgTid, FALSE);

    if (!IsOwnedOrSelfFg(h)) {
        INPUT seq[2]{};
        seq[0].type = INPUT_KEYBOARD; seq[0].ki.wVk = VK_MENU;
        seq[1].type = INPUT_KEYBOARD; seq[1].ki.wVk = VK_MENU; seq[1].ki.dwFlags = KEYEVENTF_KEYUP;
        SendInput(2, seq, sizeof(INPUT));
        SetForegroundWindow(h);
        BringWindowToTop(h);
    }
}

void SettleLaunchFocusAsync(DWORD targetPid, std::wstring titleHint, HWND beforeFg) {
    std::thread([targetPid, titleHint = std::move(titleHint), beforeFg]() {
        std::wstring lowHint = titleHint;
        for (auto& c : lowHint) c = towlower(c);
        for (int i = 0; i < 40; i++) {
            Sleep(45);
            struct Ctx { DWORD pid; std::wstring hint; HWND beforeFg; HWND best; } ctx{targetPid, lowHint, beforeFg, nullptr};
            EnumWindows([](HWND h, LPARAM lp) -> BOOL {
                if (!IsWindowVisible(h)) return TRUE;
                DWORD cloaked = 0;
                if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0) return TRUE;
                RECT r{};
                if (!GetWindowRect(h, &r) || (r.right - r.left) < 120 || (r.bottom - r.top) < 80) return TRUE;
                LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
                if (ex & (WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE)) return TRUE;
                wchar_t cls[96]{};
                GetClassNameW(h, cls, 95);
                if (_wcsicmp(cls, L"FluidicWallDockWnd") == 0 || _wcsicmp(cls, L"FluidicWallPreviewWnd") == 0 ||
                    _wcsicmp(cls, L"FluidicWallQuickWnd") == 0 || _wcsicmp(cls, L"FluidicWallDesktopHostWnd") == 0 ||
                    _wcsicmp(cls, L"FluidicIslandStageWnd") == 0 || _wcsicmp(cls, L"Shell_TrayWnd") == 0 ||
                    _wcsicmp(cls, L"Progman") == 0 || _wcsicmp(cls, L"WorkerW") == 0) return TRUE;
                auto* c = reinterpret_cast<Ctx*>(lp);
                DWORD p = 0;
                GetWindowThreadProcessId(h, &p);
                if (c->pid != 0 && p == c->pid) { c->best = h; return FALSE; }
                if (!c->hint.empty()) {
                    wchar_t wt[256]{};
                    GetWindowTextW(h, wt, 255);
                    std::wstring lowTitle = wt;
                    for (auto& ch : lowTitle) ch = towlower(ch);
                    if (!lowTitle.empty() && lowTitle.find(c->hint) != std::wstring::npos) {
                        c->best = h;
                        return FALSE;
                    }
                }
                if (!c->best && h != c->beforeFg && c->pid == 0 && c->hint.empty()) c->best = h;
                return TRUE;
            }, reinterpret_cast<LPARAM>(&ctx));
            if (ctx.best) {
                ForceForegroundWindow(ctx.best);
                return;
            }
        }
    }).detach();
}

float HiResAnimSec() {
    static const auto t0 = std::chrono::steady_clock::now();
    return static_cast<float>(std::fmod(
        std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count(), 43200.0));
}

const TaskbarStyleInfo kStyles[] = {
    {0,  L"Clear Minimal",        L"Ultra-sheer dark tint with crisp edge highlight",
         {0.03f, 0.04f, 0.07f, 0.36f}, {0.04f, 0.05f, 0.09f, 0.36f}, {1, 1, 1, 0.35f}, {0.5f, 0.8f, 1.0f, 0.30f}, false, false, false, false},
    {1,  L"Floating Glass",       L"macOS-inspired smoked glass & soft specular rim",
         {0.06f, 0.08f, 0.13f, 0.84f}, {0.09f, 0.11f, 0.18f, 0.84f}, {0.72f, 0.86f, 1.0f, 0.55f}, {0.42f, 0.75f, 0.98f, 0.45f}, false, false, false, false},
    {2,  L"Obsidian Matte",       L"Deep obsidian slate dock with silver hairline",
         {0.04f, 0.05f, 0.08f, 0.92f}, {0.06f, 0.08f, 0.12f, 0.92f}, {0.85f, 0.90f, 1.0f, 0.42f}, {0.55f, 0.65f, 0.85f, 0.30f}, false, false, false, false},
    {3,  L"Neon Cyan Pulse",      L"Animated electric cyan-indigo laser glow edge",
         {0.03f, 0.06f, 0.12f, 0.88f}, {0.07f, 0.05f, 0.16f, 0.88f}, {0.10f, 0.88f, 1.0f, 1.0f}, {0.48f, 0.38f, 1.0f, 1.0f}, true, false, false, false},
    {4,  L"RGB Spectrum Wave",    L"Smooth flowing rainbow neon border over onyx glass",
         {0.04f, 0.04f, 0.07f, 0.86f}, {0.06f, 0.05f, 0.09f, 0.86f}, {1.0f, 0.22f, 0.55f, 1.0f}, {0.15f, 0.88f, 0.95f, 1.0f}, true, false, false, false},
    {5,  L"Cyberpunk HUD",        L"Amber & hot magenta tactical corners + glow rail",
         {0.08f, 0.04f, 0.08f, 0.88f}, {0.12f, 0.07f, 0.04f, 0.88f}, {1.0f, 0.74f, 0.12f, 0.98f}, {0.96f, 0.18f, 0.55f, 0.98f}, false, true, true, false},
    {6,  L"Aurora Borealis",      L"Flowing emerald & violet northern lights shimmer",
         {0.02f, 0.10f, 0.12f, 0.86f}, {0.08f, 0.04f, 0.15f, 0.86f}, {0.16f, 0.95f, 0.65f, 0.98f}, {0.55f, 0.35f, 1.0f, 0.98f}, true, false, false, false},
    {7,  L"Sakura Blossom",       L"Soft rose-violet glass with cherry-pink top glow",
         {0.14f, 0.06f, 0.12f, 0.84f}, {0.09f, 0.06f, 0.16f, 0.84f}, {1.0f, 0.48f, 0.72f, 0.95f}, {0.82f, 0.42f, 0.98f, 0.95f}, false, false, false, false},
    {8,  L"Synthwave Sunset",     L"Warm coral-orange to deep retro purple gradient",
         {0.16f, 0.05f, 0.12f, 0.86f}, {0.06f, 0.04f, 0.16f, 0.86f}, {1.0f, 0.44f, 0.22f, 0.95f}, {0.95f, 0.18f, 0.65f, 0.95f}, false, true, false, false},
    {9,  L"Arctic Frost",         L"Cool frosted ice blue surface with bright frost rim",
         {0.12f, 0.18f, 0.28f, 0.78f}, {0.08f, 0.14f, 0.22f, 0.78f}, {0.78f, 0.94f, 1.0f, 0.88f}, {0.42f, 0.78f, 0.98f, 0.88f}, false, false, false, false},
    {10, L"Emerald Matrix",       L"Deep onyx bar with crisp cyber-green laser trim",
         {0.02f, 0.07f, 0.05f, 0.88f}, {0.03f, 0.09f, 0.06f, 0.88f}, {0.14f, 0.96f, 0.48f, 0.98f}, {0.08f, 0.72f, 0.52f, 0.95f}, true, true, false, false},
    {11, L"Wallpaper Adaptive",   L"Auto-matches your current active wallpaper palette",
         {0.05f, 0.07f, 0.12f, 0.86f}, {0.05f, 0.07f, 0.12f, 0.86f}, {0.22f, 0.78f, 0.98f, 0.95f}, {0.45f, 0.55f, 0.98f, 0.95f}, false, false, false, false},
    {12, L"Liquid Cover & Wall",  L"Liquid glass: matches wallpaper, shifts to playing song cover",
         {0.06f, 0.09f, 0.14f, 0.64f}, {0.09f, 0.12f, 0.18f, 0.64f}, {0.82f, 0.92f, 1.0f, 0.76f}, {0.32f, 0.82f, 1.0f, 0.76f}, true, false, false, true}
};

constexpr GUID IID_IAsyncInfo_Local = {0x00000036, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
constexpr GUID IID_IGSMTCManagerStatics_Local = {0x2050c4ee, 0x11a0, 0x57de, {0xae, 0xd7, 0xc9, 0x7c, 0x70, 0x33, 0x82, 0x45}};
constexpr GUID IID_IRandomAccessStream_Local = {0x905a0fe1, 0xbc53, 0x11df, {0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda}};
constexpr GUID IID_IInputStream_Local = {0x905a0fe2, 0xbc53, 0x11df, {0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda}};
constexpr GUID IID_IBufferFactory_Local = {0x71af914d, 0xc10f, 0x484b, {0xbc, 0x50, 0x14, 0xbc, 0x62, 0x3b, 0x3a, 0x27}};
constexpr GUID IID_IBufferByteAccess_Local = {0x905a0fef, 0xbc53, 0x11df, {0x8c, 0x49, 0x00, 0x1e, 0x4f, 0xc6, 0x86, 0xda}};

template <typename Fn>
Fn VtblFn(void* obj, size_t slot) {
    void** vtbl = *reinterpret_cast<void***>(obj);
    return reinterpret_cast<Fn>(vtbl[slot]);
}

bool AwaitAsync(IInspectable* op, DWORD timeoutMs = 1500) {
    if (!op) return false;
    IUnknown* info = nullptr;
    if (FAILED(op->QueryInterface(IID_IAsyncInfo_Local, reinterpret_cast<void**>(&info))) || !info) return false;
    using GetStatusFn = HRESULT(STDMETHODCALLTYPE*)(void*, int*);
    auto getStatus = VtblFn<GetStatusFn>(info, 7);
    DWORD waited = 0;
    int status = 0;
    while (waited < timeoutMs) {
        if (FAILED(getStatus(info, &status))) break;
        if (status != 0) break;
        Sleep(5);
        waited += 5;
    }
    info->Release();
    return status == 1;
}

template <typename T>
bool AwaitOpResult(IInspectable* op, T* out) {
    if (!AwaitAsync(op)) return false;
    using GetResultsFn = HRESULT(STDMETHODCALLTYPE*)(void*, T*);
    return SUCCEEDED(VtblFn<GetResultsFn>(op, 8)(op, out));
}

template <typename T>
bool AwaitOpProgressResult(IInspectable* op, T* out) {
    if (!AwaitAsync(op, 2000)) return false;
    using GetResultsFn = HRESULT(STDMETHODCALLTYPE*)(void*, T*);
    return SUCCEEDED(VtblFn<GetResultsFn>(op, 10)(op, out));
}

std::wstring HStringToWide(HSTRING hs) {
    if (!hs) return {};
    UINT32 len = 0;
    const wchar_t* raw = WindowsGetStringRawBuffer(hs, &len);
    std::wstring res = raw ? std::wstring(raw, len) : std::wstring();
    WindowsDeleteString(hs);
    return res;
}

class HStr {
public:
    explicit HStr(const wchar_t* s) { WindowsCreateString(s, static_cast<UINT32>(wcslen(s)), &h_); }
    ~HStr() { if (h_) WindowsDeleteString(h_); }
    HSTRING Get() const { return h_; }
private:
    HSTRING h_ = nullptr;
};

std::vector<uint8_t> ReadThumbnailBytes(IInspectable* thumbRef) {
    if (!thumbRef) return {};
    ComPtr<IInspectable> streamOp;
    using OpenReadFn = HRESULT(STDMETHODCALLTYPE*)(void*, IInspectable**);
    if (FAILED(VtblFn<OpenReadFn>(thumbRef, 6)(thumbRef, streamOp.Put())) || !streamOp) return {};
    ComPtr<IInspectable> stream;
    if (!AwaitOpResult(streamOp.Get(), stream.Put()) || !stream) return {};

    ComPtr<IInspectable> ras;
    if (FAILED(stream->QueryInterface(IID_IRandomAccessStream_Local, ras.PutVoid())) || !ras) return {};
    using GetSizeFn = HRESULT(STDMETHODCALLTYPE*)(void*, UINT64*);
    UINT64 size64 = 0;
    if (FAILED(VtblFn<GetSizeFn>(ras.Get(), 6)(ras.Get(), &size64)) || size64 == 0 || size64 > 4 * 1024 * 1024)
        return {};

    ComPtr<IInspectable> inputStream;
    if (FAILED(stream->QueryInterface(IID_IInputStream_Local, inputStream.PutVoid())) || !inputStream) return {};

    HStr bufClass(L"Windows.Storage.Streams.Buffer");
    ComPtr<IInspectable> bufFactory;
    if (FAILED(RoGetActivationFactory(bufClass.Get(), IID_IBufferFactory_Local, bufFactory.PutVoid())) || !bufFactory)
        return {};

    ComPtr<IInspectable> buffer;
    using CreateBufFn = HRESULT(STDMETHODCALLTYPE*)(void*, UINT32, IInspectable**);
    if (FAILED(VtblFn<CreateBufFn>(bufFactory.Get(), 6)(bufFactory.Get(), static_cast<UINT32>(size64), buffer.Put())) || !buffer)
        return {};

    ComPtr<IInspectable> readOp;
    using ReadAsyncFn = HRESULT(STDMETHODCALLTYPE*)(void*, IInspectable*, UINT32, UINT32, IInspectable**);
    if (FAILED(VtblFn<ReadAsyncFn>(inputStream.Get(), 6)(inputStream.Get(), buffer.Get(), static_cast<UINT32>(size64), 0, readOp.Put())) || !readOp)
        return {};

    ComPtr<IInspectable> outBuf;
    if (!AwaitOpProgressResult(readOp.Get(), outBuf.Put()) || !outBuf) return {};

    using GetLenFn = HRESULT(STDMETHODCALLTYPE*)(void*, UINT32*);
    UINT32 actualLen = 0;
    VtblFn<GetLenFn>(outBuf.Get(), 7)(outBuf.Get(), &actualLen);
    if (actualLen == 0) return {};

    ComPtr<IUnknown> byteAccess;
    if (FAILED(outBuf->QueryInterface(IID_IBufferByteAccess_Local, byteAccess.PutVoid())) || !byteAccess) return {};
    using BufferPtrFn = HRESULT(STDMETHODCALLTYPE*)(void*, uint8_t**);
    uint8_t* ptr = nullptr;
    if (FAILED(VtblFn<BufferPtrFn>(byteAccess.Get(), 3)(byteAccess.Get(), &ptr)) || !ptr) return {};
    return std::vector<uint8_t>(ptr, ptr + actualLen);
}

ComPtr<IInspectable> AcquireGsmtcManager() {
    HStr cls(L"Windows.Media.Control.GlobalSystemMediaTransportControlsSessionManager");
    ComPtr<IInspectable> statics;
    if (FAILED(RoGetActivationFactory(cls.Get(), IID_IGSMTCManagerStatics_Local, statics.PutVoid())) || !statics) return {};
    ComPtr<IInspectable> op;
    using ReqFn = HRESULT(STDMETHODCALLTYPE*)(void*, IInspectable**);
    if (FAILED(VtblFn<ReqFn>(statics.Get(), 6)(statics.Get(), op.Put())) || !op) return {};
    ComPtr<IInspectable> mgr;
    if (!AwaitOpResult(op.Get(), mgr.Put())) return {};
    return mgr;
}

bool IsKnownMusicApp(const std::wstring& appId) {
    std::wstring low = appId;
    for (auto& c : low) c = towlower(c);
    static const wchar_t* kMusic[] = {
        L"spotify", L"applemusic", L"apple.music", L"tidal", L"deezer",
        L"amazonmusic", L"musicbee", L"foobar2000", L"aimp", L"winamp",
        L"qobuz", L"soundcloud", L"youtubemusic", L"ytmdesktop", L"itunes",
        L"cider", L"plexamp", L"dopamine", L"mediamonkey", L"zunemusic"
    };
    for (const auto* k : kMusic) {
        if (low.find(k) != std::wstring::npos) return true;
    }
    return false;
}

ComPtr<IInspectable> PickPlayingSongSession(IInspectable* mgr, bool& outIsPlaying, bool* outLostMgr = nullptr) {
    outIsPlaying = false;
    if (outLostMgr) *outLostMgr = false;
    if (!mgr) return {};
    ComPtr<IInspectable> defSess;
    using GetCurFn = HRESULT(STDMETHODCALLTYPE*)(void*, IInspectable**);
    VtblFn<GetCurFn>(mgr, 6)(mgr, defSess.Put());

    ComPtr<IInspectable> list;
    using GetSessFn = HRESULT(STDMETHODCALLTYPE*)(void*, IInspectable**);
    HRESULT hrSess = VtblFn<GetSessFn>(mgr, 7)(mgr, list.Put());
    if (FAILED(hrSess)) {
        if (outLostMgr && (hrSess == RPC_E_DISCONNECTED || hrSess == HRESULT_FROM_WIN32(RPC_S_SERVER_UNAVAILABLE))) {
            *outLostMgr = true;
        }
        return {};
    }
    if (!list) return {};

    using GetSizeFn = HRESULT(STDMETHODCALLTYPE*)(void*, UINT32*);
    using GetAtFn = HRESULT(STDMETHODCALLTYPE*)(void*, UINT32, IInspectable**);
    UINT32 count = 0;
    if (FAILED(VtblFn<GetSizeFn>(list.Get(), 7)(list.Get(), &count)) || count == 0) return {};

    ComPtr<IInspectable> best;
    int bestScore = -1;
    for (UINT32 i = 0; i < count; i++) {
        ComPtr<IInspectable> s;
        if (FAILED(VtblFn<GetAtFn>(list.Get(), 6)(list.Get(), i, s.Put())) || !s) continue;
        ComPtr<IInspectable> pInfo;
        using GetPbFn = HRESULT(STDMETHODCALLTYPE*)(void*, IInspectable**);
        int pbStatus = 0;
        if (SUCCEEDED(VtblFn<GetPbFn>(s.Get(), 9)(s.Get(), pInfo.Put())) && pInfo) {
            using GetStatusFn = HRESULT(STDMETHODCALLTYPE*)(void*, int*);
            VtblFn<GetStatusFn>(pInfo.Get(), 7)(pInfo.Get(), &pbStatus);
        }
        if (pbStatus != 4) continue; // Only actively playing sessions shift to cover colors

        HSTRING appHs = nullptr;
        using GetStrFn = HRESULT(STDMETHODCALLTYPE*)(void*, HSTRING*);
        std::wstring app;
        if (SUCCEEDED(VtblFn<GetStrFn>(s.Get(), 6)(s.Get(), &appHs))) app = HStringToWide(appHs);

        int score = 10;
        if (defSess && s.Get() == defSess.Get()) score += 5;
        if (IsKnownMusicApp(app)) score += 40;
        if (score > bestScore) {
            bestScore = score;
            best = s;
        }
    }
    if (best) outIsPlaying = true;
    return best;
}

D2D1_COLOR_F LerpColorF(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return {
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t,
        a.a + (b.a - a.a) * t
    };
}

MONITORINFO GetDockMonitorInfo(HWND dockHwnd) {
    HMONITOR mon = dockHwnd ? MonitorFromWindow(dockHwnd, MONITOR_DEFAULTTONEAREST)
                            : MonitorFromPoint({0, 0}, MONITOR_DEFAULTTOPRIMARY);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    if (!GetMonitorInfoW(mon, &mi)) {
        mi.rcMonitor = {0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
        mi.rcWork = mi.rcMonitor;
    }
    return mi;
}

bool ExtractDualPaletteFromWic(IWICImagingFactory* wic, IWICBitmapSource* conv32Pbgra,
                               D2D1_COLOR_F& outPrimary, D2D1_COLOR_F& outSecondary) {
    if (!wic || !conv32Pbgra) return false;
    ComPtr<IWICBitmapScaler> scaler;
    if (FAILED(wic->CreateBitmapScaler(scaler.Put())) ||
        FAILED(scaler->Initialize(conv32Pbgra, 16, 16, WICBitmapInterpolationModeFant)))
        return false;

    uint8_t px[16 * 16 * 4]{};
    if (FAILED(scaler->CopyPixels(nullptr, 16 * 4, sizeof(px), px))) return false;

    double sumR = 0.0, sumG = 0.0, sumB = 0.0, totalW = 0.0;
    struct Px { float r, g, b, w; };
    std::vector<Px> samples;
    samples.reserve(256);

    for (int i = 0; i < 256; i++) {
        float b = px[i * 4 + 0] / 255.0f;
        float g = px[i * 4 + 1] / 255.0f;
        float r = px[i * 4 + 2] / 255.0f;
        float a = px[i * 4 + 3] / 255.0f;
        if (a < 0.25f) continue;
        r = std::min(1.0f, r / a);
        g = std::min(1.0f, g / a);
        b = std::min(1.0f, b / a);
        float mx = std::max({r, g, b});
        float mn = std::min({r, g, b});
        float sat = mx - mn;
        float lum = 0.299f * r + 0.587f * g + 0.114f * b;
        float w = (0.14f + sat * 3.4f) * ((lum > 0.12f && lum < 0.92f) ? 1.0f : 0.30f);
        sumR += r * w; sumG += g * w; sumB += b * w; totalW += w;
        samples.push_back({r, g, b, w});
    }
    if (totalW <= 0.01) return false;

    auto boostColor = [](float r, float g, float b) -> D2D1_COLOR_F {
        float mx = std::max({r, g, b});
        if (mx < 0.72f && mx > 0.04f) {
            float k = 0.78f / mx;
            r = std::min(1.0f, r * k);
            g = std::min(1.0f, g * k);
            b = std::min(1.0f, b * k);
        }
        return {r, g, b, 1.0f};
    };

    float pr = static_cast<float>(sumR / totalW);
    float pg = static_cast<float>(sumG / totalW);
    float pb = static_cast<float>(sumB / totalW);
    outPrimary = boostColor(pr, pg, pb);

    double sR = 0.0, sG = 0.0, sB = 0.0, sW = 0.0;
    for (const auto& s : samples) {
        float dist = std::fabs(s.r - pr) + std::fabs(s.g - pg) + std::fabs(s.b - pb);
        if (dist > 0.26f) {
            float w2 = s.w * dist;
            sR += s.r * w2; sG += s.g * w2; sB += s.b * w2; sW += w2;
        }
    }
    if (sW > 0.02) {
        outSecondary = boostColor(static_cast<float>(sR / sW), static_cast<float>(sG / sW), static_cast<float>(sB / sW));
    } else {
        outSecondary = {
            std::min(1.0f, outPrimary.r * 0.70f + 0.26f),
            std::min(1.0f, outPrimary.g * 0.74f + 0.24f),
            std::min(1.0f, outPrimary.b * 0.80f + 0.30f),
            1.0f
        };
    }
    return true;
}

D2D1_COLOR_F HsvToRgb(float h, float s, float v, float a) {
    float c = v * s;
    float x = c * (1.0f - std::fabs(std::fmod(h * 6.0f, 2.0f) - 1.0f));
    float m = v - c;
    float r = 0, g = 0, b = 0;
    int seg = static_cast<int>(h * 6.0f) % 6;
    switch (seg) {
        case 0: r = c; g = x; b = 0; break;
        case 1: r = x; g = c; b = 0; break;
        case 2: r = 0; g = c; b = x; break;
        case 3: r = 0; g = x; b = c; break;
        case 4: r = x; g = 0; b = c; break;
        default: r = c; g = 0; b = x; break;
    }
    return {r + m, g + m, b + m, a};
}

std::wstring LowerStr(std::wstring s) {
    for (auto& c : s) c = towlower(c);
    return s;
}

std::wstring ExeBaseLower(const std::wstring& path) {
    auto slash = path.find_last_of(L"\\/");
    std::wstring name = (slash == std::wstring::npos) ? path : path.substr(slash + 1);
    return LowerStr(name);
}

void SendWinCombo(WORD vk2 = 0) {
    INPUT in[4]{};
    int n = 0;
    in[n].type = INPUT_KEYBOARD;
    in[n].ki.wVk = VK_LWIN;
    n++;
    if (vk2) {
        in[n].type = INPUT_KEYBOARD;
        in[n].ki.wVk = vk2;
        n++;
        in[n].type = INPUT_KEYBOARD;
        in[n].ki.wVk = vk2;
        in[n].ki.dwFlags = KEYEVENTF_KEYUP;
        n++;
    }
    in[n].type = INPUT_KEYBOARD;
    in[n].ki.wVk = VK_LWIN;
    in[n].ki.dwFlags = KEYEVENTF_KEYUP;
    n++;
    SendInput(static_cast<UINT>(n), in, sizeof(INPUT));
}

bool PtInRectF(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

constexpr UINT CMD_DOCK_NEW = 4102;
constexpr UINT CMD_DOCK_CLOSE = 4104;
constexpr UINT CMD_DOCK_CUSTOMIZE = 4105;
constexpr UINT CMD_DOCK_MUTE = 4106;
constexpr UINT CMD_DOCK_QUICK = 4107;
constexpr UINT CMD_DOCK_NET = 4108;
constexpr UINT CMD_DOCK_POWER = 4109;
constexpr UINT CMD_DOCK_CLOSE_ALL = 4112;
constexpr UINT CMD_DOCK_PIN = 4113;
constexpr UINT CMD_DOCK_VOL_MIXER = 4114;
constexpr UINT CMD_DOCK_DATETIME = 4115;
constexpr UINT CMD_DOCK_TRAY_WIN = 4116;
constexpr UINT CMD_DOCK_TRAY_APP_BASE = 4200;
constexpr UINT CMD_DOCK_JUMPLIST_BASE = 4400;
constexpr UINT WM_DOCK_APPBAR = WM_APP + 212;

bool ParseHexColor(const std::string& hex, D2D1_COLOR_F& out) {
    if (hex.empty()) return false;
    std::string s = (hex[0] == '#') ? hex.substr(1) : hex;
    if (s.size() != 6) return false;
    unsigned v = static_cast<unsigned>(strtoul(s.c_str(), nullptr, 16));
    out = D2D1::ColorF(((v >> 16) & 0xFF) / 255.0f, ((v >> 8) & 0xFF) / 255.0f, (v & 0xFF) / 255.0f, 1.0f);
    return true;
}

struct JumpListItem {
    std::wstring label;
    std::wstring targetPath;
};

std::vector<JumpListItem> CollectAppJumpList(const std::wstring& exePath, const std::wstring& title) {
    std::vector<JumpListItem> out;
    wchar_t appData[MAX_PATH]{};
    if (FAILED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) return out;
    std::wstring recDir = std::wstring(appData) + L"\\Microsoft\\Windows\\Recent";
    std::wstring base = exePath;
    auto sl = base.find_last_of(L"\\/");
    if (sl != std::wstring::npos) base = base.substr(sl + 1);
    for (auto& c : base) c = towlower(c);
    std::wstring lowTitle = title;
    for (auto& c : lowTitle) c = towlower(c);

    bool isExplorer = (base == L"explorer.exe" || lowTitle.find(L"explorer") != std::wstring::npos);
    bool isBrowser = (base == L"brave.exe" || base == L"chrome.exe" || base == L"msedge.exe" || base == L"firefox.exe");
    bool isCode = (base == L"code.exe" || base == L"antigravity ide.exe" || base == L"cursor.exe" || base == L"notepad.exe" || base == L"notepad++.exe");
    bool isMedia = (base == L"vlc.exe" || base == L"mpv.exe" || base == L"potplayermini64.exe" || base == L"wmplayer.exe");

    struct Found { WIN32_FIND_DATAW fd; std::wstring lnk; std::wstring tgt; };
    std::vector<Found> cands;
    WIN32_FIND_DATAW fd{};
    HANDLE hf = FindFirstFileW((recDir + L"\\*.lnk").c_str(), &fd);
    if (hf == INVALID_HANDLE_VALUE) return out;
    do {
        if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
        std::wstring lnk = recDir + L"\\" + fd.cFileName;
        ComPtr<IShellLinkW> psl;
        std::wstring tgt;
        if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(psl.Put()))) && psl) {
            ComPtr<IPersistFile> ppf;
            if (SUCCEEDED(psl->QueryInterface(IID_PPV_ARGS(ppf.Put()))) && ppf && SUCCEEDED(ppf->Load(lnk.c_str(), STGM_READ))) {
                wchar_t tb[MAX_PATH]{};
                if (SUCCEEDED(psl->GetPath(tb, MAX_PATH, nullptr, SLGP_RAWPATH))) tgt = tb;
            }
        }
        if (tgt.empty()) continue;
        DWORD attr = GetFileAttributesW(tgt.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES) continue;
        bool isDir = ((attr & FILE_ATTRIBUTE_DIRECTORY) != 0);
        auto dot = tgt.find_last_of(L'.');
        std::wstring ext = (dot == std::wstring::npos) ? L"" : tgt.substr(dot);
        for (auto& c : ext) c = towlower(c);

        bool match = false;
        if (isExplorer && isDir) match = true;
        else if (isBrowser && (ext == L".pdf" || ext == L".html" || ext == L".htm" || ext == L".svg" || ext == L".webp")) match = true;
        else if (isCode && (isDir || ext == L".cpp" || ext == L".hpp" || ext == L".py" || ext == L".ts" || ext == L".js" || ext == L".json" || ext == L".md" || ext == L".txt" || ext == L".ps1")) match = true;
        else if (isMedia && (ext == L".mp4" || ext == L".mkv" || ext == L".webm" || ext == L".mp3" || ext == L".wav" || ext == L".flac")) match = true;
        if (match) cands.push_back({fd, lnk, tgt});
    } while (FindNextFileW(hf, &fd) && cands.size() < 40);
    FindClose(hf);

    std::sort(cands.begin(), cands.end(), [](const Found& a, const Found& b) {
        return CompareFileTime(&a.fd.ftLastWriteTime, &b.fd.ftLastWriteTime) > 0;
    });
    for (const auto& f : cands) {
        std::wstring nm = f.fd.cFileName;
        if (nm.size() > 4) nm.resize(nm.size() - 4);
        if (nm.size() > 42) nm = nm.substr(0, 41) + L"\u2026";
        bool dup = false;
        for (const auto& e : out) if (_wcsicmp(e.targetPath.c_str(), f.tgt.c_str()) == 0) { dup = true; break; }
        if (!dup) out.push_back({nm, f.tgt});
        if (out.size() >= 6) break;
    }
    return out;
}
constexpr int HOTKEY_DOCK_PEEK = 101;
constexpr int HOTKEY_DOCK_FLIP = 102;
constexpr DWORD kDwmUseImmersiveDarkMode = 20;
constexpr DWORD kDwmWindowCornerPref = 33;
constexpr DWORD kDwmBorderColor = 34;
constexpr DWORD kDwmCornerRound = 2;

ComPtr<IAudioEndpointVolume> GetRenderEndpointVolume(std::wstring* outFriendlyName = nullptr) {
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.Put()))) || !enumerator)
        return {};
    ComPtr<IMMDevice> dev;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, dev.Put()))) {
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, dev.Put())))
            return {};
    }
    if (!dev) return {};
    if (outFriendlyName) {
        outFriendlyName->clear();
        ComPtr<IPropertyStore> props;
        if (SUCCEEDED(dev->OpenPropertyStore(STGM_READ, props.Put())) && props) {
            PROPERTYKEY kPkeyFriendlyName{{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};
            PROPVARIANT pv{};
            PropVariantInit(&pv);
            if (SUCCEEDED(props->GetValue(kPkeyFriendlyName, &pv))) {
                if (pv.vt == VT_LPWSTR && pv.pwszVal) *outFriendlyName = pv.pwszVal;
                PropVariantClear(&pv);
            }
        }
    }
    ComPtr<IAudioEndpointVolume> vol;
    if (FAILED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, vol.PutVoid())))
        return {};
    return vol;
}

int QueryWifiStatus(std::wstring* outSsid = nullptr) {
    if (outSsid) outSsid->clear();
    HMODULE mod = LoadLibraryW(L"wlanapi.dll");
    if (!mod) return -1;
    using OpenFn = DWORD(WINAPI*)(DWORD, PVOID, PDWORD, PHANDLE);
    using CloseFn = DWORD(WINAPI*)(HANDLE, PVOID);
    using EnumFn = DWORD(WINAPI*)(HANDLE, PVOID, PWLAN_INTERFACE_INFO_LIST*);
    using QueryFn = DWORD(WINAPI*)(HANDLE, const GUID*, WLAN_INTF_OPCODE, PVOID, PDWORD, PVOID*, PWLAN_OPCODE_VALUE_TYPE);
    using FreeFn = VOID(WINAPI*)(PVOID);

    auto pOpen = reinterpret_cast<OpenFn>(GetProcAddress(mod, "WlanOpenHandle"));
    auto pClose = reinterpret_cast<CloseFn>(GetProcAddress(mod, "WlanCloseHandle"));
    auto pEnum = reinterpret_cast<EnumFn>(GetProcAddress(mod, "WlanEnumInterfaces"));
    auto pQuery = reinterpret_cast<QueryFn>(GetProcAddress(mod, "WlanQueryInterface"));
    auto pFree = reinterpret_cast<FreeFn>(GetProcAddress(mod, "WlanFreeMemory"));

    int bestSignal = -1;
    if (pOpen && pClose && pEnum && pQuery && pFree) {
        DWORD negVer = 0;
        HANDLE client = nullptr;
        if (pOpen(2, nullptr, &negVer, &client) == ERROR_SUCCESS && client) {
            PWLAN_INTERFACE_INFO_LIST list = nullptr;
            if (pEnum(client, nullptr, &list) == ERROR_SUCCESS && list) {
                for (DWORD i = 0; i < list->dwNumberOfItems; i++) {
                    const auto& iface = list->InterfaceInfo[i];
                    if (iface.isState != wlan_interface_state_connected) continue;
                    DWORD sz = 0;
                    PVOID data = nullptr;
                    WLAN_OPCODE_VALUE_TYPE opType = wlan_opcode_value_type_query_only;
                    if (pQuery(client, &iface.InterfaceGuid, wlan_intf_opcode_current_connection, nullptr, &sz, &data, &opType) == ERROR_SUCCESS && data) {
                        auto* attr = reinterpret_cast<const WLAN_CONNECTION_ATTRIBUTES*>(data);
                        int sig = std::clamp(static_cast<int>(attr->wlanAssociationAttributes.wlanSignalQuality), 0, 100);
                        if (sig > bestSignal) {
                            bestSignal = sig;
                            if (outSsid) {
                                std::wstring ssid;
                                const DOT11_SSID& ds = attr->wlanAssociationAttributes.dot11Ssid;
                                if (ds.uSSIDLength > 0 && ds.uSSIDLength <= DOT11_SSID_MAX_LENGTH) {
                                    int wlen = MultiByteToWideChar(CP_UTF8, 0, reinterpret_cast<const char*>(ds.ucSSID),
                                                                   static_cast<int>(ds.uSSIDLength), nullptr, 0);
                                    if (wlen > 0) {
                                        ssid.assign(wlen, L'\0');
                                        MultiByteToWideChar(CP_UTF8, 0, reinterpret_cast<const char*>(ds.ucSSID),
                                                            static_cast<int>(ds.uSSIDLength), ssid.data(), wlen);
                                    }
                                }
                                if (ssid.empty() && attr->strProfileName[0] != L'\0') {
                                    ssid = attr->strProfileName;
                                }
                                *outSsid = std::move(ssid);
                            }
                        }
                        pFree(data);
                    }
                }
                pFree(list);
            }
            pClose(client, nullptr);
        }
    }
    FreeLibrary(mod);
    return bestSignal;
}

void Radix2Fft(float* re, float* im, int n) {
    for (int i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1) j ^= bit;
        j ^= bit;
        if (i < j) {
            std::swap(re[i], re[j]);
            std::swap(im[i], im[j]);
        }
    }
    constexpr double kPi = 3.14159265358979323846;
    for (int len = 2; len <= n; len <<= 1) {
        double ang = -2.0 * kPi / static_cast<double>(len);
        float wlenRe = static_cast<float>(std::cos(ang));
        float wlenIm = static_cast<float>(std::sin(ang));
        for (int i = 0; i < n; i += len) {
            float wRe = 1.0f;
            float wIm = 0.0f;
            int half = len >> 1;
            for (int j = 0; j < half; j++) {
                float uRe = re[i + j];
                float uIm = im[i + j];
                float vRe = re[i + j + half] * wRe - im[i + j + half] * wIm;
                float vIm = re[i + j + half] * wIm + im[i + j + half] * wRe;
                re[i + j] = uRe + vRe;
                im[i + j] = uIm + vIm;
                re[i + j + half] = uRe - vRe;
                im[i + j + half] = uIm - vIm;
                float nextWRe = wRe * wlenRe - wIm * wlenIm;
                wIm = wRe * wlenIm + wIm * wlenRe;
                wRe = nextWRe;
            }
        }
    }
}

bool InitAudioLoopback(IMMDeviceEnumerator* enumerator,
                       std::wstring& outDeviceId,
                       ComPtr<IAudioClient>& outClient,
                       ComPtr<IAudioCaptureClient>& outCapture,
                       int& outSampleRate,
                       int& outChannels,
                       bool& outIsFloat,
                       int& outBytesPerSample) {
    outClient.Reset();
    outCapture.Reset();
    outDeviceId.clear();
    if (!enumerator) return false;

    ComPtr<IMMDevice> dev;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, dev.Put()))) {
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, dev.Put()))) return false;
    }
    if (!dev) return false;

    LPWSTR idRaw = nullptr;
    if (SUCCEEDED(dev->GetId(&idRaw)) && idRaw) {
        outDeviceId = idRaw;
        CoTaskMemFree(idRaw);
    }

    if (FAILED(dev->Activate(__uuidof(IAudioClient), CLSCTX_ALL, nullptr, outClient.PutVoid())) || !outClient)
        return false;

    WAVEFORMATEX* wf = nullptr;
    if (FAILED(outClient->GetMixFormat(&wf)) || !wf) {
        outClient.Reset();
        return false;
    }

    outSampleRate = static_cast<int>(wf->nSamplesPerSec);
    outChannels = std::max(1, static_cast<int>(wf->nChannels));
    outBytesPerSample = std::max(2, static_cast<int>(wf->wBitsPerSample / 8));
    outIsFloat = false;
    if (wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT) {
        outIsFloat = true;
    } else if (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22) {
        auto* ext = reinterpret_cast<WAVEFORMATEXTENSIBLE*>(wf);
        if (ext->SubFormat.Data1 == 0x00000003u) outIsFloat = true; // KSDATAFORMAT_SUBTYPE_IEEE_FLOAT
    }

    HRESULT hr = outClient->Initialize(AUDCLNT_SHAREMODE_SHARED, AUDCLNT_STREAMFLAGS_LOOPBACK, 400000, 0, wf, nullptr);
    CoTaskMemFree(wf);
    if (FAILED(hr)) {
        outClient.Reset();
        return false;
    }
    if (FAILED(outClient->GetService(__uuidof(IAudioCaptureClient), outCapture.PutVoid())) || !outCapture) {
        outClient.Reset();
        return false;
    }
    if (FAILED(outClient->Start())) {
        outCapture.Reset();
        outClient.Reset();
        return false;
    }
    return true;
}

} // namespace

TaskbarStyler::~TaskbarStyler() { Shutdown(); }

int TaskbarStyler::StyleCount() {
    return static_cast<int>(sizeof(kStyles) / sizeof(kStyles[0]));
}

TaskbarStyleInfo TaskbarStyler::GetStyleInfo(int index) {
    int cnt = StyleCount();
    if (index < 0 || index >= cnt) index = 0;
    return kStyles[index];
}

int TaskbarStyler::GetNativeTaskbarAlign() {
    DWORD val = 1, sz = sizeof(val);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                 L"TaskbarAl", RRF_RT_REG_DWORD, nullptr, &val, &sz);
    return (val == 0) ? 0 : 1;
}

void TaskbarStyler::SetNativeTaskbarAlign(bool center) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS) {
        DWORD v = center ? 1 : 0;
        RegSetValueExW(hk, L"TaskbarAl", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
        RegCloseKey(hk);
        DWORD_PTR r = 0;
        SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"TraySettings"), SMTO_ABORTIFHUNG, 300, &r);
    }
}

int TaskbarStyler::GetNativeSearchMode() {
    DWORD val = 2, sz = sizeof(val);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Search",
                 L"SearchboxTaskbarMode", RRF_RT_REG_DWORD, nullptr, &val, &sz);
    return std::clamp(static_cast<int>(val), 0, 3);
}

void TaskbarStyler::SetNativeSearchMode(int mode) {
    HKEY hk = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Search", 0, nullptr, 0, KEY_SET_VALUE, nullptr, &hk, nullptr) == ERROR_SUCCESS) {
        DWORD v = static_cast<DWORD>(std::clamp(mode, 0, 3));
        RegSetValueExW(hk, L"SearchboxTaskbarMode", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
        RegCloseKey(hk);
        DWORD_PTR r = 0;
        SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"TraySettings"), SMTO_ABORTIFHUNG, 300, &r);
    }
}

bool TaskbarStyler::GetNativeTaskView() {
    DWORD val = 1, sz = sizeof(val);
    RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced",
                 L"ShowTaskViewButton", RRF_RT_REG_DWORD, nullptr, &val, &sz);
    return val != 0;
}

void TaskbarStyler::SetNativeTaskView(bool show) {
    HKEY hk = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Advanced", 0, KEY_SET_VALUE, &hk) == ERROR_SUCCESS) {
        DWORD v = show ? 1 : 0;
        RegSetValueExW(hk, L"ShowTaskViewButton", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&v), sizeof(v));
        RegCloseKey(hk);
        DWORD_PTR r = 0;
        SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0, reinterpret_cast<LPARAM>(L"TraySettings"), SMTO_ABORTIFHUNG, 300, &r);
    }
}

bool TaskbarStyler::IsTranslucentTbRunning() {
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return false;
    PROCESSENTRY32W pe{};
    pe.dwSize = sizeof(pe);
    bool found = false;
    if (Process32FirstW(snap, &pe)) {
        do {
            if (_wcsicmp(pe.szExeFile, L"TranslucentTB.exe") == 0) {
                found = true;
                break;
            }
        } while (Process32NextW(snap, &pe));
    }
    CloseHandle(snap);
    return found;
}

void TaskbarStyler::DrawShapeContainer(ID2D1RenderTarget* rt, ID2D1Factory* d2d, ID2D1SolidColorBrush* brush,
                                       const D2D1_RECT_F& rect, int styleIdx, int shapeIdx, float radius,
                                       float opacityMul, bool glowBorder, float animSec,
                                       D2D1_COLOR_F adaptiveAccent, D2D1_COLOR_F secondaryAccent,
                                       const float* specBands, float specBeat, float specMix,
                                       const D2D1_RECT_F* waveSpanRect) {
    if (!rt || !brush || shapeIdx == 4) return; // Shape 4 = Minimal Icons Only (no background container)
    const D2D1_RECT_F spanR = waveSpanRect ? *waveSpanRect : rect;

    TaskbarStyleInfo info = GetStyleInfo(styleIdx);
    D2D1_COLOR_F bgL = info.bgLeft;
    D2D1_COLOR_F bgR = info.bgRight;
    D2D1_COLOR_F accA = info.accentA;
    D2D1_COLOR_F accB = info.accentB;

    D2D1_COLOR_F secCol = (secondaryAccent.a > 0.05f) ? secondaryAccent : D2D1::ColorF{
        std::min(1.0f, adaptiveAccent.r * 0.65f + 0.28f),
        std::min(1.0f, adaptiveAccent.g * 0.65f + 0.28f),
        std::min(1.0f, adaptiveAccent.b * 0.65f + 0.35f), 1.0f
    };
    D2D1_COLOR_F waveA = accA;
    D2D1_COLOR_F waveB = accB;

    if (styleIdx == 11) {
        bgL = {adaptiveAccent.r * 0.42f, adaptiveAccent.g * 0.42f, adaptiveAccent.b * 0.46f, 0.86f};
        bgR = {secCol.r * 0.28f, secCol.g * 0.30f, secCol.b * 0.34f, 0.86f};
        accA = {adaptiveAccent.r, adaptiveAccent.g, adaptiveAccent.b, 0.98f};
        accB = {secCol.r, secCol.g, secCol.b, 0.95f};
        waveA = accA;
        waveB = accB;
    } else if (info.liquidGlass) {
        // Deeper tinted Liquid Glass well so glowing waves always have strong contrast
        D2D1_COLOR_F baseGlassL{0.035f, 0.048f, 0.080f, 0.72f};
        D2D1_COLOR_F baseGlassR{0.025f, 0.036f, 0.062f, 0.72f};
        D2D1_COLOR_F deepTop{adaptiveAccent.r * 0.34f, adaptiveAccent.g * 0.34f, adaptiveAccent.b * 0.38f, 0.76f};
        D2D1_COLOR_F deepBot{secCol.r * 0.22f, secCol.g * 0.22f, secCol.b * 0.26f, 0.76f};

        auto liftAccent = [](D2D1_COLOR_F c) {
            float lum = 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
            float mx = std::max({c.r, c.g, c.b});
            if (mx > 0.04f && lum < 0.56f) {
                float k = std::min(1.85f, 0.58f / std::max(0.20f, lum));
                c.r = std::min(1.0f, c.r * k);
                c.g = std::min(1.0f, c.g * k);
                c.b = std::min(1.0f, c.b * k);
            }
            lum = 0.299f * c.r + 0.587f * c.g + 0.114f * c.b;
            if (lum < 0.42f) {
                float lift = std::clamp((0.46f - lum) * 0.45f, 0.06f, 0.18f);
                c = LerpColorF(c, {1.0f, 1.0f, 1.0f, 1.0f}, lift);
            }
            return c;
        };
        D2D1_COLOR_F rimA = liftAccent(adaptiveAccent);
        D2D1_COLOR_F rimB = liftAccent(secCol);
        // Ensure wave layers never collapse into a single flat tint when primary & secondary match closely
        float colorDist = std::fabs(rimA.r - rimB.r) + std::fabs(rimA.g - rimB.g) + std::fabs(rimA.b - rimB.b);
        if (colorDist < 0.36f) {
            rimB = {
                std::min(1.0f, rimA.g * 0.45f + 0.48f),
                std::min(1.0f, rimA.b * 0.55f + 0.42f),
                std::min(1.0f, rimA.r * 0.40f + 0.58f),
                1.0f
            };
        }
        float flowShift = 0.5f + 0.5f * std::sin(animSec * 1.35f);
        D2D1_COLOR_F flowBgL = LerpColorF(deepTop, deepBot, flowShift * 0.55f);
        D2D1_COLOR_F flowBgR = LerpColorF(deepBot, deepTop, flowShift * 0.55f);
        bgL = LerpColorF(baseGlassL, flowBgL, 0.76f);
        bgR = LerpColorF(baseGlassR, flowBgR, 0.76f);
        accA = LerpColorF(LerpColorF(rimA, rimB, flowShift * 0.30f), {0.96f, 0.98f, 1.0f, 1.0f}, 0.10f);
        accB = LerpColorF(LerpColorF(rimB, rimA, flowShift * 0.30f), {0.96f, 0.98f, 1.0f, 1.0f}, 0.10f);
        accA.a = 0.96f;
        accB.a = 0.92f;
        waveA = LerpColorF(rimA, {1.0f, 1.0f, 1.0f, 1.0f}, 0.04f);
        waveB = LerpColorF(rimB, {0.96f, 0.99f, 1.0f, 1.0f}, 0.06f);
        waveA.a = 1.0f;
        waveB.a = 1.0f;
    }

    if (styleIdx == 4) {
        float shift = std::fmod(animSec * 0.14f, 1.0f);
        accA = HsvToRgb(shift, 0.85f, 1.0f, 1.0f);
        accB = HsvToRgb(std::fmod(shift + 0.38f, 1.0f), 0.85f, 1.0f, 1.0f);
    } else if (styleIdx == 3 || styleIdx == 6 || styleIdx == 10) {
        float pulse = 0.5f + 0.5f * std::sin(animSec * 2.4f);
        D2D1_COLOR_F tmp = accA;
        accA = {tmp.r + (accB.r - tmp.r) * pulse * 0.45f,
                tmp.g + (accB.g - tmp.g) * pulse * 0.45f,
                tmp.b + (accB.b - tmp.b) * pulse * 0.45f, tmp.a};
    }

    bgL.a = std::clamp(bgL.a * opacityMul, 0.10f, 0.96f);
    bgR.a = std::clamp(bgR.a * opacityMul, 0.10f, 0.96f);

    ComPtr<ID2D1LinearGradientBrush> bgBrush;
    D2D1_GRADIENT_STOP bgStops[2] = {{0.0f, bgL}, {1.0f, bgR}};
    ComPtr<ID2D1GradientStopCollection> bgSc;
    if (SUCCEEDED(rt->CreateGradientStopCollection(bgStops, 2, bgSc.Put()))) {
        rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({spanR.left, spanR.top}, {spanR.right, spanR.bottom}),
                                      bgSc.Get(), bgBrush.Put());
    }

    ComPtr<ID2D1LinearGradientBrush> rimBrush;
    D2D1_GRADIENT_STOP bStops[3] = {{0.0f, accA}, {0.5f, accB}, {1.0f, accA}};
    ComPtr<ID2D1GradientStopCollection> bSc;
    if (SUCCEEDED(rt->CreateGradientStopCollection(bStops, 3, bSc.Put()))) {
        rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({spanR.left, spanR.top}, {spanR.right, spanR.top}),
                                      bSc.Get(), rimBrush.Put());
    }

    bool cyberChamfer = (shapeIdx == 5);
    float effRad = std::min(radius, std::min(rect.right - rect.left, rect.bottom - rect.top) * 0.49f);

    // Helper: inside clipped geometry or rounded rect, render Liquid Glass sinusoidal waves, caustic shimmer & Fresnel bounce
    auto drawLiquidEffects = [&](ID2D1Geometry* clipGeo) {
        if (!info.liquidGlass) return;
        bool pushedLayer = false;
        ComPtr<ID2D1Layer> clipLayer;
        if (clipGeo && shapeIdx != 3 && SUCCEEDED(rt->CreateLayer(clipLayer.Put()))) {
            rt->PushLayer(D2D1::LayerParameters(rect, clipGeo), clipLayer.Get());
            pushedLayer = true;
        } else {
            rt->PushAxisAlignedClip(rect, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);
        }

        float rw = rect.right - rect.left;
        float rh = rect.bottom - rect.top;
        float spanW = spanR.right - spanR.left;
        float spanH = spanR.bottom - spanR.top;

        // Paint glass top specular sheen BEFORE waves so wave crests stay crisp and bright like FluidicIsland
        {
            D2D1_RECT_F sheenR{rect.left, rect.top, rect.right, rect.top + rh * 0.45f};
            D2D1_GRADIENT_STOP shStops[2] = {
                {0.0f, D2D1::ColorF(1, 1, 1, 0.12f * opacityMul)},
                {1.0f, D2D1::ColorF(1, 1, 1, 0.0f)}
            };
            ComPtr<ID2D1GradientStopCollection> shSc;
            if (SUCCEEDED(rt->CreateGradientStopCollection(shStops, 2, shSc.Put()))) {
                ComPtr<ID2D1LinearGradientBrush> shBr;
                if (SUCCEEDED(rt->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties({sheenR.left, sheenR.top}, {sheenR.left, sheenR.bottom}),
                        shSc.Get(), shBr.Put()))) {
                    rt->FillRectangle(sheenR, shBr.Get());
                }
            }
        }

        // Dual flowing Cubic Bezier fluid waves — wavelength-matched to Island across continuous spanR
        if (d2d && spanW > 8.0f && spanH > 8.0f) {
            bool isHoriz = (spanW >= spanH);
            float mainLen = isHoriz ? spanW : spanH;
            float crossLen = isHoriz ? rh : rw;
            float cycleScale = std::clamp(mainLen / 380.0f, 1.0f, 2.15f);
            int segs = std::clamp(static_cast<int>(mainLen / 16.0f), 24, 60);
            float activeMix = (specBands && specMix > 0.005f) ? std::clamp(specMix, 0.0f, 1.0f) : 0.0f;

            // Gentle [0.18, 0.64, 0.18] band rounding avoids hard spatial elbows while keeping peak contrast
            float roundedBands[6]{};
            if (activeMix > 0.0f) {
                for (int b = 0; b < 6; b++) {
                    float prev = specBands[std::max(0, b - 1)];
                    float next = specBands[std::min(5, b + 1)];
                    roundedBands[b] = 0.18f * prev + 0.64f * specBands[b] + 0.18f * next;
                }
            }

            // Smooth cosine interpolation over rounded musical bands along [0..1]
            auto sampleSpectrum = [&](float u, bool reverse) -> float {
                if (activeMix <= 0.0f) return 0.0f;
                float pos = std::clamp(reverse ? (1.0f - u) : u, 0.0f, 1.0f) * 5.0f;
                int i0 = std::clamp(static_cast<int>(pos), 0, 5);
                int i1 = std::min(5, i0 + 1);
                float f = pos - static_cast<float>(i0);
                float s = 0.5f - 0.5f * std::cos(f * 3.14159265f);
                return std::clamp(roundedBands[i0] + (roundedBands[i1] - roundedBands[i0]) * s, 0.0f, 1.0f);
            };

            auto drawWaveRibbon = [&](float baseFrac, float ampFrac, float cycles, float speed, float phaseOffset,
                                      bool reverseSpec, float specRiseFrac,
                                      D2D1_COLOR_F colL, D2D1_COLOR_F colR, float fillAlpha, float crestAlpha) {
                ComPtr<ID2D1PathGeometry> waveFill, waveCrest;
                ComPtr<ID2D1GeometrySink> fSink, cSink;
                if (FAILED(d2d->CreatePathGeometry(waveFill.Put())) || FAILED(waveFill->Open(fSink.Put())) ||
                    FAILED(d2d->CreatePathGeometry(waveCrest.Put())) || FAILED(waveCrest->Open(cSink.Put())))
                    return;

                float scaledCycles = cycles * cycleScale;
                D2D1_POINT_2F pts[64];
                for (int i = 0; i <= segs; i++) {
                    float t = static_cast<float>(i) / static_cast<float>(segs);
                    float ang = t * scaledCycles * 6.2831853f + animSec * speed + phaseOffset;
                    float calmOff = std::sin(ang) * (crossLen * ampFrac) +
                                    std::cos(ang * 0.50f - animSec * speed * 0.35f) * (crossLen * ampFrac * 0.32f);
                    float calmCoord = crossLen * baseFrac + calmOff;

                    float coord = calmCoord;
                    if (activeMix > 0.005f) {
                        float sb = sampleSpectrum(t, reverseSpec);
                        float specRipple = std::sin(t * 6.2831853f * 1.35f * cycleScale + animSec * (speed * 0.95f) + phaseOffset) * (crossLen * (0.025f + 0.042f * sb));
                        float beatLift = crossLen * specBeat * 0.19f;
                        float activeCoord = crossLen * (baseFrac + 0.25f)
                                          + calmOff * (0.38f + 0.32f * specBeat)
                                          - sb * (crossLen * specRiseFrac * 1.10f)
                                          - beatLift
                                          + specRipple;
                        coord = calmCoord + (activeCoord - calmCoord) * activeMix;
                    }
                    coord = std::clamp(coord, crossLen * 0.045f, crossLen * 0.955f);

                    pts[i] = isHoriz ? D2D1_POINT_2F{spanR.left + t * spanW, rect.top + coord}
                                     : D2D1_POINT_2F{rect.left + coord, spanR.top + t * spanH};
                }

                fSink->BeginFigure(pts[0], D2D1_FIGURE_BEGIN_FILLED);
                cSink->BeginFigure(pts[0], D2D1_FIGURE_BEGIN_HOLLOW);
                // Catmull-Rom to C1-smooth Cubic Bezier spline
                for (int i = 0; i < segs; i++) {
                    const D2D1_POINT_2F& p0 = pts[std::max(0, i - 1)];
                    const D2D1_POINT_2F& p1 = pts[i];
                    const D2D1_POINT_2F& p2 = pts[i + 1];
                    const D2D1_POINT_2F& p3 = pts[std::min(segs, i + 2)];
                    D2D1_POINT_2F cp1{p1.x + (p2.x - p0.x) / 6.0f, p1.y + (p2.y - p0.y) / 6.0f};
                    D2D1_POINT_2F cp2{p2.x - (p3.x - p1.x) / 6.0f, p2.y - (p3.y - p1.y) / 6.0f};
                    D2D1_BEZIER_SEGMENT bez = D2D1::BezierSegment(cp1, cp2, p2);
                    fSink->AddBezier(bez);
                    cSink->AddBezier(bez);
                }
                if (isHoriz) {
                    fSink->AddLine({spanR.right + 2.0f, rect.bottom + 2.0f});
                    fSink->AddLine({spanR.left - 2.0f, rect.bottom + 2.0f});
                } else {
                    fSink->AddLine({rect.right + 2.0f, spanR.bottom + 2.0f});
                    fSink->AddLine({rect.right + 2.0f, spanR.top - 2.0f});
                }
                fSink->EndFigure(D2D1_FIGURE_END_CLOSED);
                cSink->EndFigure(D2D1_FIGURE_END_OPEN);
                fSink->Close();
                cSink->Close();

                float scaledOp = std::clamp(opacityMul, 0.72f, 1.05f);
                D2D1_COLOR_F cA = {colL.r, colL.g, colL.b, std::clamp(fillAlpha * scaledOp, 0.05f, 0.46f)};
                D2D1_COLOR_F cB = {colR.r, colR.g, colR.b, std::clamp(fillAlpha * 0.90f * scaledOp, 0.04f, 0.42f)};
                D2D1_GRADIENT_STOP wStops[2] = {{0.0f, cA}, {1.0f, cB}};
                ComPtr<ID2D1GradientStopCollection> wSc;
                if (SUCCEEDED(rt->CreateGradientStopCollection(wStops, 2, wSc.Put()))) {
                    ComPtr<ID2D1LinearGradientBrush> wBr;
                    D2D1_POINT_2F g0 = isHoriz ? D2D1_POINT_2F{spanR.left, rect.top} : D2D1_POINT_2F{rect.left, spanR.top};
                    D2D1_POINT_2F g1 = isHoriz ? D2D1_POINT_2F{spanR.right, rect.top} : D2D1_POINT_2F{rect.left, spanR.bottom};
                    if (SUCCEEDED(rt->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(g0, g1), wSc.Get(), wBr.Put()))) {
                        rt->FillGeometry(waveFill.Get(), wBr.Get());
                    }
                }
                if (crestAlpha > 0.01f) {
                    float cPulse = 0.86f + 0.56f * std::clamp(specBeat, 0.0f, 1.0f);
                    D2D1_COLOR_F midCol = LerpColorF(colL, colR, 0.5f);
                    brush->SetColor(D2D1::ColorF(midCol.r, midCol.g, midCol.b, std::clamp(crestAlpha * 0.44f * scaledOp * cPulse, 0.08f, 0.52f)));
                    rt->DrawGeometry(waveCrest.Get(), brush, 2.8f + 0.88f * std::clamp(specBeat, 0.0f, 1.0f));
                    D2D1_COLOR_F hiCol = LerpColorF(midCol, {1.0f, 1.0f, 1.0f, 1.0f}, 0.17f + 0.15f * std::clamp(specBeat, 0.0f, 1.0f));
                    brush->SetColor(D2D1::ColorF(hiCol.r, hiCol.g, hiCol.b, std::clamp(crestAlpha * 0.62f * scaledOp * cPulse, 0.14f, 0.74f)));
                    rt->DrawGeometry(waveCrest.Get(), brush, 1.35f + 0.76f * std::clamp(specBeat, 0.0f, 1.0f));
                }
            };

            // 80/100 audio-reactive pulse: silky punchy swell
            float beatPulse = 1.0f + std::clamp(specBeat * 0.92f, 0.0f, 0.68f);

            // Sweeping low-frequency silk waves (smooth broad ocean swells)
            drawWaveRibbon(0.46f, 0.17f * beatPulse, 1.75f, 1.32f, 0.0f, false, 0.62f, waveA, waveB, 0.36f, 0.48f);
            drawWaveRibbon(0.36f, 0.14f * beatPulse, 2.35f, -1.02f, 1.7f, true, 0.52f, waveB, waveA, 0.26f, 0.38f);

            // Third wave — harmonic themed silk ripple (stays saturated in theme color during audio)
            D2D1_COLOR_F waveC1 = LerpColorF(LerpColorF(waveA, waveB, 0.42f), {1.0f, 1.0f, 1.0f, 1.0f}, 0.08f);
            D2D1_COLOR_F waveC2 = LerpColorF(LerpColorF(waveB, waveA, 0.42f), {1.0f, 1.0f, 1.0f, 1.0f}, 0.08f);
            drawWaveRibbon(0.41f, 0.11f * beatPulse, 3.10f, 1.68f, 3.2f, false, 0.46f,
                           waveC1, waveC2, 0.18f, 0.30f);
        }

        // Animated liquid caustic glint sweeping softly across the continuous dock span
        float causticFade = (specBands && specMix > 0.005f) ? (1.0f - 0.35f * std::clamp(specMix, 0.0f, 1.0f)) : 1.0f;
        float sweep = std::fmod(animSec * 0.22f, 1.85f) - 0.42f;
        float cxSweep = spanR.left + sweep * spanW;
        float halfBand = std::max(54.0f, spanW * 0.22f);
        D2D1_GRADIENT_STOP caStops[3] = {
            {0.0f, D2D1::ColorF(1, 1, 1, 0.0f)},
            {0.5f, D2D1::ColorF(waveA.r * 0.45f + 0.55f, waveA.g * 0.45f + 0.55f, waveA.b * 0.45f + 0.55f, 0.10f * opacityMul * causticFade)},
            {1.0f, D2D1::ColorF(1, 1, 1, 0.0f)}
        };
        ComPtr<ID2D1GradientStopCollection> caSc;
        if (SUCCEEDED(rt->CreateGradientStopCollection(caStops, 3, caSc.Put()))) {
            ComPtr<ID2D1LinearGradientBrush> caBr;
            if (SUCCEEDED(rt->CreateLinearGradientBrush(
                    D2D1::LinearGradientBrushProperties({cxSweep - halfBand, rect.top},
                                                        {cxSweep + halfBand, rect.top + rh * 0.65f}),
                    caSc.Get(), caBr.Put()))) {
                rt->FillRectangle(rect, caBr.Get());
            }
        }

        if (pushedLayer) rt->PopLayer();
        else rt->PopAxisAlignedClip();
    };

    if (cyberChamfer && d2d) {
        float cut = std::min(12.0f, std::min(rect.right - rect.left, rect.bottom - rect.top) * 0.35f);
        ComPtr<ID2D1PathGeometry> geo;
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(d2d->CreatePathGeometry(geo.Put())) && SUCCEEDED(geo->Open(sink.Put()))) {
            sink->BeginFigure({rect.left + cut, rect.top + 0.5f}, D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine({rect.right - cut, rect.top + 0.5f});
            sink->AddLine({rect.right - 0.5f, rect.top + cut});
            sink->AddLine({rect.right - 0.5f, rect.bottom - cut});
            sink->AddLine({rect.right - cut, rect.bottom - 0.5f});
            sink->AddLine({rect.left + cut, rect.bottom - 0.5f});
            sink->AddLine({rect.left + 0.5f, rect.bottom - cut});
            sink->AddLine({rect.left + 0.5f, rect.top + cut});
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();

            if (bgBrush) rt->FillGeometry(geo.Get(), bgBrush.Get());
            drawLiquidEffects(geo.Get());
            if ((glowBorder || info.liquidGlass) && rimBrush) rt->DrawGeometry(geo.Get(), rimBrush.Get(), info.liquidGlass ? 1.35f : 1.6f);
            else {
                brush->SetColor(D2D1::ColorF(1, 1, 1, 0.22f));
                rt->DrawGeometry(geo.Get(), brush, 1.1f);
            }
        }
    } else {
        if (bgBrush) rt->FillRoundedRectangle(D2D1::RoundedRect(rect, effRad, effRad), bgBrush.Get());

        if (info.liquidGlass && d2d) {
            ComPtr<ID2D1RoundedRectangleGeometry> rrGeo;
            d2d->CreateRoundedRectangleGeometry(D2D1::RoundedRect(rect, effRad, effRad), rrGeo.Put());
            drawLiquidEffects(rrGeo.Get());
        } else {
            drawLiquidEffects(nullptr);
        }

        // Non-liquid styles draw glass top sheen outside drawLiquidEffects
        if (!info.liquidGlass) {
            D2D1_RECT_F sheenRect{rect.left + 2.0f, rect.top + 1.0f, rect.right - 2.0f, rect.top + (rect.bottom - rect.top) * 0.45f};
            D2D1_GRADIENT_STOP shStops[2] = {
                {0.0f, D2D1::ColorF(1, 1, 1, 0.11f * opacityMul)},
                {1.0f, D2D1::ColorF(1, 1, 1, 0.0f)}
            };
            ComPtr<ID2D1GradientStopCollection> shSc;
            if (SUCCEEDED(rt->CreateGradientStopCollection(shStops, 2, shSc.Put()))) {
                ComPtr<ID2D1LinearGradientBrush> shBr;
                if (SUCCEEDED(rt->CreateLinearGradientBrush(
                        D2D1::LinearGradientBrushProperties({sheenRect.left, sheenRect.top}, {sheenRect.left, sheenRect.bottom}),
                        shSc.Get(), shBr.Put()))) {
                    float sr = std::max(0.0f, effRad - 2.0f);
                    rt->FillRoundedRectangle(D2D1::RoundedRect(sheenRect, sr, sr), shBr.Get());
                }
            }
        }

        if (info.liquidGlass) {
            float beatRim = std::clamp(specBeat, 0.0f, 1.0f);
            if (rimBrush) {
                rt->DrawRoundedRectangle(D2D1::RoundedRect({rect.left + 0.65f, rect.top + 0.65f, rect.right - 0.65f, rect.bottom - 0.65f},
                                                           effRad, effRad), rimBrush.Get(), (glowBorder ? 1.45f : 1.15f) + beatRim * 0.78f);
            }
            brush->SetColor(D2D1::ColorF(1, 1, 1, std::min(0.62f, 0.34f + beatRim * 0.20f)));
            D2D1_RECT_F topArc{rect.left + effRad * 0.4f + 4.0f, rect.top + 0.8f, rect.right - effRad * 0.4f - 4.0f, rect.top + 2.0f};
            if (topArc.right > topArc.left) rt->FillRoundedRectangle(D2D1::RoundedRect(topArc, 0.6f, 0.6f), brush);
        } else if (glowBorder && rimBrush) {
            rt->DrawRoundedRectangle(D2D1::RoundedRect({rect.left + 0.75f, rect.top + 0.75f, rect.right - 0.75f, rect.bottom - 0.75f},
                                                       effRad, effRad), rimBrush.Get(), 1.5f);
            D2D1_RECT_F topGlow{rect.left + effRad * 0.45f + 4.0f, rect.top + 0.6f, rect.right - effRad * 0.45f - 4.0f, rect.top + 2.5f};
            if (topGlow.right > topGlow.left) rt->FillRoundedRectangle(D2D1::RoundedRect(topGlow, 1.0f, 1.0f), rimBrush.Get());
            if (info.neonBottomRail) {
                D2D1_RECT_F botGlow{rect.left + effRad * 0.45f + 4.0f, rect.bottom - 2.6f, rect.right - effRad * 0.45f - 4.0f, rect.bottom - 0.7f};
                if (botGlow.right > botGlow.left) rt->FillRoundedRectangle(D2D1::RoundedRect(botGlow, 1.0f, 1.0f), rimBrush.Get());
            }
        } else {
            brush->SetColor(D2D1::ColorF(1, 1, 1, 0.16f));
            rt->DrawRoundedRectangle(D2D1::RoundedRect({rect.left + 0.5f, rect.top + 0.5f, rect.right - 0.5f, rect.bottom - 0.5f},
                                                       effRad, effRad), brush, 1.0f);
        }
    }

    if (info.hudBrackets && !cyberChamfer) {
        brush->SetColor(accA);
        rt->DrawLine({rect.left + 4, rect.top + 4}, {rect.left + 12, rect.top + 4}, brush, 1.8f);
        rt->DrawLine({rect.left + 4, rect.top + 4}, {rect.left + 4, rect.top + 12}, brush, 1.8f);
        rt->DrawLine({rect.right - 4, rect.bottom - 4}, {rect.right - 12, rect.bottom - 4}, brush, 1.8f);
        rt->DrawLine({rect.right - 4, rect.bottom - 4}, {rect.right - 4, rect.bottom - 12}, brush, 1.8f);
    }
}

void TaskbarStyler::DrawStylePreview(ID2D1RenderTarget* rt, ID2D1Factory* d2d, ID2D1SolidColorBrush* brush,
                                     const D2D1_RECT_F& stage, int themeIdx, const WallSettings& s,
                                     float animSec, D2D1_COLOR_F adaptiveAccent) {
    if (!rt || !brush) return;
    D2D1_COLOR_F previewAccent = adaptiveAccent;
    D2D1_COLOR_F previewSecondary = {0.0f, 0.0f, 0.0f, 0.0f};
    if (themeIdx == 12) {
        // Preview card smoothly cycles between wallpaper accent and a vivid cover-art tone
        float cycle = 0.5f + 0.5f * std::sin(animSec * 0.9f);
        D2D1_COLOR_F demoCoverA{0.96f, 0.34f, 0.58f, 1.0f};
        D2D1_COLOR_F demoCoverB{0.98f, 0.72f, 0.24f, 1.0f};
        previewAccent = LerpColorF(adaptiveAccent, demoCoverA, cycle);
        previewSecondary = LerpColorF(
            {std::min(1.0f, adaptiveAccent.r * 0.6f + 0.2f), std::min(1.0f, adaptiveAccent.g * 0.6f + 0.3f), std::min(1.0f, adaptiveAccent.b * 0.6f + 0.35f), 1.0f},
            demoCoverB, cycle);
    }
    float opMul = (s.taskbarOpacity == 0) ? 0.55f : ((s.taskbarOpacity == 2) ? 1.15f : 0.88f);
    float sw = stage.right - stage.left;
    bool vertical = (s.dockPosition == 2 || s.dockPosition == 3);
    float rad = (s.dockCorners == 0) ? 2.0f : ((s.dockCorners == 1) ? 7.0f : 12.0f);

    auto drawMockIconsH = [&](float cx, float cy, int count) {
        float step = 13.0f;
        float startX = cx - (count - 1) * step * 0.5f;
        for (int i = 0; i < count; i++) {
            brush->SetColor(i == 0 ? D2D1::ColorF(0.24f, 0.78f, 0.98f, 0.96f)
                                   : (i == 2 ? previewAccent : D2D1::ColorF(1, 1, 1, 0.78f)));
            float sz = (s.dockShape == 2 && i == count / 2) ? 5.5f : 4.2f;
            float lift = (s.dockShape == 2 && i == count / 2) ? -2.0f : 0.0f;
            rt->FillRoundedRectangle(D2D1::RoundedRect({startX + i * step - sz, cy + lift - sz, startX + i * step + sz, cy + lift + sz}, 2.0f, 2.0f), brush);
        }
    };
    auto drawMockIconsV = [&](float cx, float cy, int count) {
        float step = 11.5f;
        float startY = cy - (count - 1) * step * 0.5f;
        for (int i = 0; i < count; i++) {
            brush->SetColor(i == 0 ? D2D1::ColorF(0.24f, 0.78f, 0.98f, 0.96f) : D2D1::ColorF(1, 1, 1, 0.78f));
            rt->FillRoundedRectangle(D2D1::RoundedRect({cx - 4.0f, startY + i * step - 4.0f, cx + 4.0f, startY + i * step + 4.0f}, 2.0f, 2.0f), brush);
        }
    };

    if (vertical) {
        float bx = (s.dockPosition == 2) ? (stage.left + 6.0f) : (stage.right - 28.0f);
        if (s.dockShape == 1) {
            D2D1_RECT_F topP{bx, stage.top + 8, bx + 22, stage.top + 28};
            D2D1_RECT_F midP{bx, stage.top + 34, bx + 22, stage.bottom - 30};
            D2D1_RECT_F botP{bx, stage.bottom - 24, bx + 22, stage.bottom - 6};
            D2D1_RECT_F unionSpan{bx, topP.top, bx + 22, botP.bottom};
            DrawShapeContainer(rt, d2d, brush, topP, themeIdx, s.dockShape, rad, opMul, s.taskbarGlow, animSec, previewAccent, previewSecondary, {}, 0.0f, 0.0f, &unionSpan);
            DrawShapeContainer(rt, d2d, brush, midP, themeIdx, s.dockShape, rad, opMul, s.taskbarGlow, animSec, previewAccent, previewSecondary, {}, 0.0f, 0.0f, &unionSpan);
            DrawShapeContainer(rt, d2d, brush, botP, themeIdx, s.dockShape, rad, opMul, s.taskbarGlow, animSec, previewAccent, previewSecondary, {}, 0.0f, 0.0f, &unionSpan);
            drawMockIconsV(bx + 11.0f, (midP.top + midP.bottom) * 0.5f, 3);
        } else {
            float m = (s.dockShape == 3) ? 0.0f : 8.0f;
            float bxReal = (s.dockShape == 3) ? ((s.dockPosition == 2) ? stage.left : (stage.right - 24.0f)) : bx;
            D2D1_RECT_F bar{bxReal, stage.top + m, bxReal + 22, stage.bottom - m};
            DrawShapeContainer(rt, d2d, brush, bar, themeIdx, s.dockShape, (s.dockShape == 3) ? 0.0f : rad, opMul, s.taskbarGlow, animSec, previewAccent, previewSecondary);
            drawMockIconsV(bxReal + 11.0f, (bar.top + bar.bottom) * 0.5f, 5);
        }
        return;
    }

    float by = (s.dockPosition == 1) ? (stage.top + 6.0f) : (stage.bottom - 30.0f);
    if (s.dockShape == 1) {
        // Split 3 islands!
        D2D1_RECT_F leftP{stage.left + 8, by, stage.left + 44, by + 24};
        D2D1_RECT_F midP{stage.left + sw * 0.28f, by, stage.right - sw * 0.28f, by + 24};
        D2D1_RECT_F rightP{stage.right - 52, by, stage.right - 8, by + 24};
        D2D1_RECT_F unionSpan{leftP.left, by, rightP.right, by + 24};
        DrawShapeContainer(rt, d2d, brush, leftP, themeIdx, s.dockShape, rad, opMul, s.taskbarGlow, animSec, previewAccent, previewSecondary, {}, 0.0f, 0.0f, &unionSpan);
        DrawShapeContainer(rt, d2d, brush, midP, themeIdx, s.dockShape, rad, opMul, s.taskbarGlow, animSec, previewAccent, previewSecondary, {}, 0.0f, 0.0f, &unionSpan);
        DrawShapeContainer(rt, d2d, brush, rightP, themeIdx, s.dockShape, rad, opMul, s.taskbarGlow, animSec, previewAccent, previewSecondary, {}, 0.0f, 0.0f, &unionSpan);
        drawMockIconsH((leftP.left + leftP.right) * 0.5f, by + 12.0f, 2);
        drawMockIconsH((midP.left + midP.right) * 0.5f, by + 12.0f, 5);
        brush->SetColor(D2D1::ColorF(1, 1, 1, 0.72f));
        rt->FillRoundedRectangle(D2D1::RoundedRect({rightP.left + 10, by + 10, rightP.right - 10, by + 14}, 2.0f, 2.0f), brush);
    } else if (s.dockShape == 3) {
        float yFull = (s.dockPosition == 1) ? stage.top : (stage.bottom - 24.0f);
        D2D1_RECT_F full{stage.left, yFull, stage.right, yFull + 24.0f};
        DrawShapeContainer(rt, d2d, brush, full, themeIdx, s.dockShape, 0.0f, opMul, s.taskbarGlow, animSec, previewAccent, previewSecondary);
        float icx = (s.dockAlign == 1) ? (stage.left + 44.0f) : ((stage.left + stage.right) * 0.5f);
        drawMockIconsH(icx, yFull + 12.0f, 6);
    } else {
        float pad = (s.dockShape == 2) ? sw * 0.16f : sw * 0.10f;
        D2D1_RECT_F cap{stage.left + pad, by, stage.right - pad, by + 24.0f};
        DrawShapeContainer(rt, d2d, brush, cap, themeIdx, s.dockShape, rad, opMul, s.taskbarGlow, animSec, previewAccent, previewSecondary);
        drawMockIconsH((cap.left + cap.right) * 0.5f, by + 12.0f, 6);
    }
}

bool TaskbarStyler::Init(HINSTANCE hInst, std::function<void()> onOpenFluidicWall,
                         std::function<void(int)> onPositionChanged) {
    hInst_ = hInst;
    onOpenFluidicWall_ = std::move(onOpenFluidicWall);
    onPositionChanged_ = std::move(onPositionChanged);
    startTime_ = std::chrono::steady_clock::now();

    waveSyncMap_ = CreateFileMappingW(INVALID_HANDLE_VALUE, nullptr, PAGE_READWRITE, 0, 256, L"Local\\FluidicWallWaveSync_v1");
    if (waveSyncMap_) {
        waveSyncView_ = MapViewOfFile(waveSyncMap_, FILE_MAP_WRITE, 0, 0, 256);
    }

    APPBARDATA abd{};
    abd.cbSize = sizeof(abd);
    UINT st = static_cast<UINT>(SHAppBarMessage(ABM_GETSTATE, &abd));
    stockAutoHideWasOn_ = ((st & ABS_AUTOHIDE) != 0);

    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.Put());
    if (d2d_) {
        d2d_->CreateStrokeStyle(
            D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND),
            nullptr, 0, roundStroke_.Put());
    }
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic_.Put()));
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite_.Put()));
    if (dwrite_) {
        dwrite_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-us", fmtClock_.Put());
        if (!fmtClock_) dwrite_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-us", fmtClock_.Put());
        if (fmtClock_) {
            fmtClock_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            fmtClock_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            fmtClock_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
        dwrite_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 10.0f, L"en-us", fmtSmall_.Put());
        if (fmtSmall_) {
            fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            fmtSmall_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            fmtSmall_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
        dwrite_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 11.5f, L"en-us", fmtTip_.Put());
        if (fmtTip_) {
            fmtTip_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
            fmtTip_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            fmtTip_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    }

    if (HMODULE ux = GetModuleHandleW(L"uxtheme.dll"); ux || (ux = LoadLibraryW(L"uxtheme.dll"))) {
        using SetPreferredAppModeFn = int(WINAPI*)(int);
        using FlushMenuThemesFn = void(WINAPI*)();
        if (auto pSetMode = reinterpret_cast<SetPreferredAppModeFn>(GetProcAddress(ux, MAKEINTRESOURCEA(135)))) {
            pSetMode(2); // ForceDark for native Windows 11 dark popup menus
        }
        if (auto pFlush = reinterpret_cast<FlushMenuThemesFn>(GetProcAddress(ux, MAKEINTRESOURCEA(136)))) {
            pFlush();
        }
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProcStatic;
    wc.hInstance = hInst_;
    wc.lpszClassName = L"FluidicWallDockWnd";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_LAYERED | WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
        wc.lpszClassName, L"FluidicWallDock",
        WS_POPUP,
        0, 0, 1, 1,
        nullptr, nullptr, hInst_, this);
    if (hwnd_) {
        RegisterHotKey(hwnd_, HOTKEY_DOCK_PEEK, MOD_ALT | MOD_NOREPEAT, VK_OEM_3);
        RegisterHotKey(hwnd_, HOTKEY_DOCK_FLIP, MOD_CONTROL | MOD_ALT | MOD_NOREPEAT, VK_OEM_3);
        uia_.Init(hwnd_, L"FluidicWall Dock", L"FluidicWallDock", UIA_ToolBarControlTypeId, WM_APP + 211);
    }

    WNDCLASSEXW pwc{};
    pwc.cbSize = sizeof(pwc);
    pwc.lpfnWndProc = PreviewWndProcStatic;
    pwc.hInstance = hInst_;
    pwc.lpszClassName = L"FluidicWallPreviewWnd";
    pwc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&pwc);

    previewHwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE | WS_EX_TOPMOST,
        pwc.lpszClassName, L"",
        WS_POPUP,
        0, 0, 1, 1,
        nullptr, nullptr, hInst_, this);
    if (previewHwnd_) {
        BOOL dark = TRUE;
        DWORD corner = kDwmCornerRound;
        COLORREF borderCol = 0x004A3828; // subtle cool-slate glass edge
        DwmSetWindowAttribute(previewHwnd_, kDwmUseImmersiveDarkMode, &dark, sizeof(dark));
        DwmSetWindowAttribute(previewHwnd_, kDwmWindowCornerPref, &corner, sizeof(corner));
        DwmSetWindowAttribute(previewHwnd_, kDwmBorderColor, &borderCol, sizeof(borderCol));
    }

    quickPanel_.Init(hInst_, onOpenFluidicWall_, [this]() {
        PollSystemStatus(true);
        if (hwnd_ && settings_.dockEnabled && !hiddenByFullscreen_) {
            RenderDock(HiResAnimSec());
        }
    });

    LoadDockOrder();

    // Seed documented user-editable theme.json & plugins folder templates once if missing
    std::wstring dataDir = GetWallDataDir();
    std::wstring themePath = dataDir + L"\\theme.json";
    if (GetFileAttributesW(themePath.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::ofstream tout(WideToUtf8(themePath), std::ios::binary | std::ios::trunc);
        if (tout.is_open()) {
            tout << "{\n"
                    "  \"enabled\": false,\n"
                    "  \"accentA\": \"#2EE0C8\",\n"
                    "  \"accentB\": \"#6185F5\",\n"
                    "  \"opacity\": 0.90,\n"
                    "  \"cornerRadius\": 22,\n"
                    "  \"glow\": true\n"
                    "}\n";
        }
    }
    std::wstring plugDir = dataDir + L"\\plugins";
    CreateDirectoryW(plugDir.c_str(), nullptr);
    std::wstring samplePlug = plugDir + L"\\github_shortcut.json";
    if (GetFileAttributesW(samplePlug.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::ofstream pout(WideToUtf8(samplePlug), std::ios::binary | std::ios::trunc);
        if (pout.is_open()) {
            pout << "{\n"
                    "  \"enabled\": false,\n"
                    "  \"id\": \"gh_home\",\n"
                    "  \"title\": \"GitHub\",\n"
                    "  \"badge\": \"GH\",\n"
                    "  \"command\": \"https://github.com\",\n"
                    "  \"args\": \"\"\n"
                    "}\n";
        }
    }
    LoadUserThemeJson();
    return hwnd_ != nullptr;
}

void TaskbarStyler::LoadDockOrder() {
    customOrder_.clear();
    std::wstring path = GetWallDataDir() + L"\\dock_order.dat";
    std::ifstream in(WideToUtf8(path), std::ios::binary);
    if (!in.is_open()) return;
    std::string line;
    while (std::getline(in, line)) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (!line.empty()) customOrder_.push_back(Utf8ToWide(line));
    }
}

void TaskbarStyler::SaveDockOrder() const {
    std::wstring path = GetWallDataDir() + L"\\dock_order.dat";
    std::ofstream out(WideToUtf8(path), std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return;
    for (const auto& k : customOrder_) {
        out << WideToUtf8(k) << "\n";
    }
}

void TaskbarStyler::SetStockAutoHide(bool enable) {
    if (enable) {
        if (!stockAutoHideWasOn_ && !weAppliedAutoHide_) {
            APPBARDATA abd{};
            abd.cbSize = sizeof(abd);
            abd.lParam = ABS_AUTOHIDE;
            SHAppBarMessage(ABM_SETSTATE, &abd);
            weAppliedAutoHide_ = true;
        }
    } else if (weAppliedAutoHide_) {
        APPBARDATA abd{};
        abd.cbSize = sizeof(abd);
        abd.lParam = ABS_ALWAYSONTOP;
        SHAppBarMessage(ABM_SETSTATE, &abd);
        weAppliedAutoHide_ = false;
    }
}

void TaskbarStyler::SetStockHidden(bool hide) {
    auto applyTray = [&](HWND tw) {
        if (!tw || !IsWindow(tw)) return;
        if (hide) {
            if (IsWindowVisible(tw)) ShowWindow(tw, SW_HIDE);
        } else {
            if (!IsWindowVisible(tw)) ShowWindow(tw, SW_SHOWNA);
        }
    };
    applyTray(FindWindowW(L"Shell_TrayWnd", nullptr));
    HWND sec = nullptr;
    while ((sec = FindWindowExW(nullptr, sec, L"Shell_SecondaryTrayWnd", nullptr)) != nullptr) {
        applyTray(sec);
    }
}

void TaskbarStyler::SyncWorkAreaAppBar(bool wantReserve) {
    if (!hwnd_ || !IsWindow(hwnd_)) return;
    if (!wantReserve) {
        if (appBarRegistered_) {
            APPBARDATA abd{};
            abd.cbSize = sizeof(abd);
            abd.hWnd = hwnd_;
            SHAppBarMessage(ABM_REMOVE, &abd);
            appBarRegistered_ = false;
            lastAppBarEdge_ = -1;
            lastAppBarRect_ = {};
        }
        return;
    }

    MONITORINFO mi = GetDockMonitorInfo(hwnd_);
    float dpiScale = std::max(1.0f, static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f);
    float icoBase = (settings_.dockIconSize == 0) ? 28.0f : ((settings_.dockIconSize == 2) ? 42.0f : 34.0f);
    float barThick = icoBase + 18.0f;
    float edgePad = (settings_.dockShape == 3) ? 0.0f : 8.0f;
    int reservePx = static_cast<int>(std::lround((barThick + edgePad + 4.0f) * dpiScale));

    UINT edge = ABE_BOTTOM;
    RECT rc = mi.rcMonitor;
    if (settings_.dockPosition == 1) { edge = ABE_TOP; rc.bottom = rc.top + reservePx; }
    else if (settings_.dockPosition == 2) { edge = ABE_LEFT; rc.right = rc.left + reservePx; }
    else if (settings_.dockPosition == 3) { edge = ABE_RIGHT; rc.left = rc.right - reservePx; }
    else { edge = ABE_BOTTOM; rc.top = rc.bottom - reservePx; }

    if (appBarRegistered_ && lastAppBarEdge_ == static_cast<int>(edge) && EqualRect(&lastAppBarRect_, &rc)) {
        return;
    }
    APPBARDATA abd{};
    abd.cbSize = sizeof(abd);
    abd.hWnd = hwnd_;
    abd.uCallbackMessage = WM_DOCK_APPBAR;
    abd.uEdge = edge;
    abd.rc = rc;
    if (!appBarRegistered_) {
        SHAppBarMessage(ABM_NEW, &abd);
        appBarRegistered_ = true;
    }
    SHAppBarMessage(ABM_QUERYPOS, &abd);
    if (edge == ABE_BOTTOM) abd.rc.top = abd.rc.bottom - reservePx;
    else if (edge == ABE_TOP) abd.rc.bottom = abd.rc.top + reservePx;
    else if (edge == ABE_LEFT) abd.rc.right = abd.rc.left + reservePx;
    else if (edge == ABE_RIGHT) abd.rc.left = abd.rc.right - reservePx;
    SHAppBarMessage(ABM_SETPOS, &abd);
    lastAppBarEdge_ = static_cast<int>(edge);
    lastAppBarRect_ = abd.rc;
}

void TaskbarStyler::LoadUserThemeJson() {
    auto now = std::chrono::steady_clock::now();
    if (userTheme_.lastCheck.time_since_epoch().count() != 0 &&
        now - userTheme_.lastCheck < std::chrono::milliseconds(1500)) {
        return;
    }
    userTheme_.lastCheck = now;
    std::wstring tp = GetWallDataDir() + L"\\theme.json";
    WIN32_FILE_ATTRIBUTE_DATA fad{};
    if (!GetFileAttributesExW(tp.c_str(), GetFileExInfoStandard, &fad)) return;
    if (fad.ftLastWriteTime.dwLowDateTime == userTheme_.mtime.dwLowDateTime &&
        fad.ftLastWriteTime.dwHighDateTime == userTheme_.mtime.dwHighDateTime) {
        return;
    }
    userTheme_.mtime = fad.ftLastWriteTime;
    std::ifstream in(WideToUtf8(tp), std::ios::binary);
    if (!in.is_open()) return;
    std::string raw((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    JsonVal j = ParseJson(raw);
    userTheme_.enabled = j.BoolVal("enabled", false);
    userTheme_.hasA = ParseHexColor(j.StrVal("accentA"), userTheme_.accentA);
    userTheme_.hasB = ParseHexColor(j.StrVal("accentB"), userTheme_.accentB);
    userTheme_.opacityMul = -1.0f;
    if (auto* ov = j.Get("opacity")) if (ov->type == JsonVal::Num) userTheme_.opacityMul = std::clamp(static_cast<float>(ov->num), 0.25f, 1.4f);
    userTheme_.radius = -1.0f;
    if (auto* rv = j.Get("cornerRadius")) if (rv->type == JsonVal::Num) userTheme_.radius = std::clamp(static_cast<float>(rv->num), 0.0f, 36.0f);
    userTheme_.glowOverride = -1;
    if (auto* gv = j.Get("glow")) if (gv->type == JsonVal::Bool) userTheme_.glowOverride = gv->b ? 1 : 0;
}

void TaskbarStyler::ShowTrayAppsMenu(float fx, float fy) {
    struct TrayApp { std::wstring label; HWND hwnd; DWORD pid; };
    std::vector<TrayApp> trayApps;
    std::vector<DWORD> seenPids;

    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* list = reinterpret_cast<std::vector<TrayApp>*>(lp);
        wchar_t cls[128]{};
        GetClassNameW(h, cls, 127);
        if (_wcsicmp(cls, L"Progman") == 0 || _wcsicmp(cls, L"WorkerW") == 0 ||
            _wcsicmp(cls, L"Shell_TrayWnd") == 0 || _wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
            _wcsicmp(cls, L"FluidicWallDockWnd") == 0 || _wcsicmp(cls, L"FluidicWallDesktopHostWnd") == 0 ||
            _wcsicmp(cls, L"FluidicIslandStageWnd") == 0 || _wcsicmp(cls, L"FluidicWallQuickWnd") == 0 ||
            _wcsicmp(cls, L"FluidicWallPreviewWnd") == 0) {
            return TRUE;
        }
        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        if (!pid) return TRUE;
        wchar_t ep[MAX_PATH]{};
        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (!hp) return TRUE;
        DWORD sz = MAX_PATH;
        BOOL gotPath = QueryFullProcessImageNameW(hp, 0, ep, &sz);
        CloseHandle(hp);
        if (!gotPath) return TRUE;
        std::wstring base = ExeBaseLower(ep);
        if (base.empty() || base == L"explorer.exe" || base == L"searchhost.exe" ||
            base == L"startmenuexperiencehost.exe" || base == L"shellexperiencehost.exe" ||
            base == L"textinputhost.exe" || base == L"widgets.exe" || base == L"lockapp.exe" ||
            base == L"applicationframehost.exe" || base == L"dwm.exe" || base == L"ctfmon.exe") {
            return TRUE;
        }
        if (IsWindowVisible(h) && !(GetWindowLongPtrW(h, GWL_EXSTYLE) & WS_EX_TOOLWINDOW)) return TRUE;

        wchar_t wt[128]{};
        GetWindowTextW(h, wt, 127);
        if (wt[0] == L'\0') {
            auto dot = base.rfind(L'.');
            std::wstring nm = (dot != std::wstring::npos) ? base.substr(0, dot) : base;
            if (!nm.empty()) nm[0] = towupper(nm[0]);
            wcsncpy_s(wt, nm.c_str(), 127);
        }
        for (const auto& ex : *list) if (ex.pid == pid) return TRUE;
        std::wstring lbl = wt;
        if (lbl.size() > 36) lbl = lbl.substr(0, 35) + L"\u2026";
        list->push_back({lbl, h, pid});
        return list->size() < 18;
    }, reinterpret_cast<LPARAM>(&trayApps));

    HMENU m = CreatePopupMenu();
    AppendMenuW(m, MF_STRING, CMD_DOCK_TRAY_WIN, L"Open Windows System Tray (Win+B)");
    if (!trayApps.empty()) AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
    for (size_t k = 0; k < trayApps.size(); k++) {
        AppendMenuW(m, MF_STRING, CMD_DOCK_TRAY_APP_BASE + static_cast<UINT>(k), trayApps[k].label.c_str());
    }
    POINT pt{static_cast<LONG>(fx * dpi_) + winX_, static_cast<LONG>(fy * dpi_) + winY_};
    SetForegroundWindow(hwnd_);
    UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
    DestroyMenu(m);

    if (cmd == CMD_DOCK_TRAY_WIN) {
        SetStockHidden(false);
        Sleep(40);
        SendWinCombo('B');
    } else if (cmd >= CMD_DOCK_TRAY_APP_BASE && cmd < CMD_DOCK_TRAY_APP_BASE + trayApps.size()) {
        size_t idx = cmd - CMD_DOCK_TRAY_APP_BASE;
        HWND tgt = trayApps[idx].hwnd;
        ForceForegroundWindow(tgt);
        SettleLaunchFocusAsync(trayApps[idx].pid, trayApps[idx].label, GetForegroundWindow());
    }
}

void TaskbarStyler::Shutdown() {
    SyncWorkAreaAppBar(false);
    StopMediaMonitor();
    if (waveSyncView_) {
        UnmapViewOfFile(waveSyncView_);
        waveSyncView_ = nullptr;
    }
    if (waveSyncMap_) {
        CloseHandle(waveSyncMap_);
        waveSyncMap_ = nullptr;
    }
    quickPanel_.Shutdown();
    HidePreview();
    EndGhostPeek();
    SetStockHidden(false);
    SetStockAutoHide(false);
    if (previewHwnd_) {
        DestroyWindow(previewHwnd_);
        previewHwnd_ = nullptr;
    }
    if (hwnd_) {
        uia_.Shutdown();
        UnregisterHotKey(hwnd_, HOTKEY_DOCK_PEEK);
        UnregisterHotKey(hwnd_, HOTKEY_DOCK_FLIP);
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    iconBmps_.clear();
    previewIconBmps_.clear();
    previewBrush_.Reset();
    previewRt_.Reset();
    for (auto& kv : ownedIcons_) {
        if (kv.second) DestroyIcon(kv.second);
    }
    ownedIcons_.clear();
    for (auto& kv : ownedBitmaps_) {
        if (kv.second) DeleteObject(kv.second);
    }
    ownedBitmaps_.clear();
    rt_.Reset();
    brush_.Reset();
    wicBmp_.Reset();
    roundStroke_.Reset();
    d2d_.Reset();
    dwrite_.Reset();
    fmtClock_.Reset();
    fmtSmall_.Reset();
    fmtTip_.Reset();
    wic_.Reset();
    if (dib_) { DeleteObject(dib_); dib_ = nullptr; }
    if (memDc_) { DeleteDC(memDc_); memDc_ = nullptr; }
    dibBits_ = nullptr;
    dibW_ = dibH_ = 0;
}

bool TaskbarStyler::SampleFilePalette(IWICImagingFactory* wic, const std::wstring& path,
                                      D2D1_COLOR_F& outPrimary, D2D1_COLOR_F& outSecondary) {
    if (!wic || path.empty()) return false;
    ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, dec.Put())))
        return false;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, frame.Put()))) return false;
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(wic->CreateFormatConverter(conv.Put()))) return false;
    if (FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                                WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
        return false;
    return ExtractDualPaletteFromWic(wic, conv.Get(), outPrimary, outSecondary);
}

void TaskbarStyler::StartMediaMonitor() {
    if (!mediaStopEvent_) mediaStopEvent_ = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    else ResetEvent(mediaStopEvent_);
    if (!mediaThread_) {
        mediaThread_ = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD {
            static_cast<TaskbarStyler*>(p)->MediaWorkerLoop();
            return 0;
        }, this, 0, nullptr);
    }
    if (!audioThread_) {
        audioThread_ = CreateThread(nullptr, 0, [](LPVOID p) -> DWORD {
            static_cast<TaskbarStyler*>(p)->AudioWorkerLoop();
            return 0;
        }, this, 0, nullptr);
    }
}

void TaskbarStyler::StopMediaMonitor() {
    if (mediaStopEvent_) SetEvent(mediaStopEvent_);
    if (mediaThread_) {
        WaitForSingleObject(mediaThread_, 2000);
        CloseHandle(mediaThread_);
        mediaThread_ = nullptr;
    }
    if (audioThread_) {
        WaitForSingleObject(audioThread_, 2000);
        CloseHandle(audioThread_);
        audioThread_ = nullptr;
    }
    if (mediaStopEvent_) {
        CloseHandle(mediaStopEvent_);
        mediaStopEvent_ = nullptr;
    }
    {
        std::lock_guard<std::mutex> lk(mediaMu_);
        mediaPlaying_ = false;
        mediaArtBytes_.clear();
    }
    {
        std::lock_guard<std::mutex> lk(specMu_);
        spectrum_.fill(0.0f);
        beatEnergy_ = 0.0f;
    }
}

void TaskbarStyler::AudioWorkerLoop() {
    HRESULT coHr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    constexpr int N = 1024;
    std::array<float, N> hann{};
    constexpr double kPi = 3.14159265358979323846;
    for (int i = 0; i < N; i++) {
        hann[i] = 0.5f * (1.0f - static_cast<float>(std::cos(2.0 * kPi * i / (N - 1))));
    }

    std::array<float, N> ring{};
    int ringPos = 0;
    std::array<float, N> re{};
    std::array<float, N> im{};

    std::array<float, 6> smoothed{};
    float rollingPeak = 0.04f;
    float avgBass = 0.0f;
    float beatSmooth = 0.0f;

    ComPtr<IMMDeviceEnumerator> enumerator;
    CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.Put()));

    std::wstring devId;
    ComPtr<IAudioClient> client;
    ComPtr<IAudioCaptureClient> capture;
    int sampleRate = 48000;
    int channels = 2;
    bool isFloat = true;
    int bytesPerSample = 4;
    int devCheckTicks = 0;
    int silentTicks = 0;

    while (WaitForSingleObject(mediaStopEvent_, (silentTicks > 40) ? 48 : 8) == WAIT_TIMEOUT) {
        if (!enumerator) {
            CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.Put()));
        }

        if (++devCheckTicks >= 120) {
            devCheckTicks = 0;
            if (enumerator) {
                ComPtr<IMMDevice> curDev;
                if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, curDev.Put())) && curDev) {
                    LPWSTR curRaw = nullptr;
                    if (SUCCEEDED(curDev->GetId(&curRaw)) && curRaw) {
                        if (devId != curRaw) {
                            client.Reset();
                            capture.Reset();
                        }
                        CoTaskMemFree(curRaw);
                    }
                }
            }
        }

        if (!capture) {
            if (!InitAudioLoopback(enumerator.Get(), devId, client, capture, sampleRate, channels, isFloat, bytesPerSample)) {
                for (float& s : smoothed) s *= 0.80f;
                beatSmooth *= 0.80f;
                std::lock_guard<std::mutex> lk(specMu_);
                spectrum_ = smoothed;
                beatEnergy_ = beatSmooth;
                continue;
            }
        }

        bool gotSignal = false;
        UINT32 packetFrames = 0;
        while (capture && SUCCEEDED(capture->GetNextPacketSize(&packetFrames)) && packetFrames > 0) {
            BYTE* data = nullptr;
            UINT32 numFrames = 0;
            DWORD flags = 0;
            HRESULT hr = capture->GetBuffer(&data, &numFrames, &flags, nullptr, nullptr);
            if (hr == AUDCLNT_E_DEVICE_INVALIDATED) {
                capture.Reset();
                client.Reset();
                break;
            }
            if (FAILED(hr)) break;

            bool silent = ((flags & AUDCLNT_BUFFERFLAGS_SILENT) != 0) || !data;
            if (!silent) gotSignal = true;
            for (UINT32 f = 0; f < numFrames; f++) {
                float mono = 0.0f;
                if (!silent) {
                    if (isFloat && bytesPerSample == 4) {
                        const float* fp = reinterpret_cast<const float*>(data + f * channels * 4);
                        int chUse = std::min(channels, 2);
                        for (int c = 0; c < chUse; c++) mono += fp[c];
                        mono /= static_cast<float>(chUse);
                    } else if (!isFloat && bytesPerSample == 2) {
                        const int16_t* sp = reinterpret_cast<const int16_t*>(data + f * channels * 2);
                        int chUse = std::min(channels, 2);
                        for (int c = 0; c < chUse; c++) mono += static_cast<float>(sp[c]) / 32768.0f;
                        mono /= static_cast<float>(chUse);
                    }
                }
                ring[ringPos] = mono;
                ringPos = (ringPos + 1) % N;
            }
            capture->ReleaseBuffer(numFrames);
        }

        if (gotSignal) {
            silentTicks = 0;
            for (int i = 0; i < N; i++) {
                int idx = (ringPos + i) % N;
                re[i] = ring[idx] * hann[i];
                im[i] = 0.0f;
            }
            Radix2Fft(re.data(), im.data(), N);

            static constexpr float kBandHz[7] = {38.0f, 115.0f, 260.0f, 620.0f, 1500.0f, 3800.0f, 11500.0f};
            static constexpr float kTilt[6] = {0.86f, 1.04f, 1.38f, 1.88f, 2.55f, 3.65f};
            float nyquistStep = static_cast<float>(sampleRate) / static_cast<float>(N);

            std::array<float, 6> bands{};
            float frameMax = 0.0f;
            for (int b = 0; b < 6; b++) {
                int b0 = std::clamp(static_cast<int>(std::round(kBandHz[b] / nyquistStep)), 1, N / 2 - 2);
                int b1 = std::clamp(static_cast<int>(std::round(kBandHz[b + 1] / nyquistStep)), b0 + 1, N / 2 - 1);
                float sumSq = 0.0f;
                float peakMag = 0.0f;
                int count = std::max(1, b1 - b0);
                for (int k = b0; k < b1; k++) {
                    float mag = std::sqrt(re[k] * re[k] + im[k] * im[k]) / (static_cast<float>(N) * 0.25f);
                    sumSq += mag * mag;
                    if (mag > peakMag) peakMag = mag;
                }
                float rms = std::sqrt(sumSq / static_cast<float>(count));
                float val = (0.62f * peakMag + 0.38f * rms) * kTilt[b];
                bands[b] = val;
                if (val > frameMax) frameMax = val;
            }

            if (frameMax > rollingPeak) {
                rollingPeak += (frameMax - rollingPeak) * 0.32f;
            } else {
                rollingPeak = std::max(0.014f, rollingPeak * 0.986f);
            }

            float beatTarget = 0.0f;
            if (frameMax < 0.0008f) {
                for (int b = 0; b < 6; b++) smoothed[b] *= 0.71f;
                beatSmooth *= 0.71f;
            } else {
                float ref = std::max(0.014f, rollingPeak * 0.79f);
                for (int b = 0; b < 6; b++) {
                    float norm = std::clamp(bands[b] / ref, 0.0f, 1.0f);
                    float shaped = std::pow(norm, 0.80f);
                    float k = (shaped > smoothed[b]) ? 0.72f : 0.28f;
                    smoothed[b] += (shaped - smoothed[b]) * k;
                }
                float punchRaw = std::clamp((bands[0] * 0.70f + bands[1] * 0.30f + bands[4] * 0.22f) / ref, 0.0f, 1.38f);
                avgBass += (punchRaw - avgBass) * 0.11f;
                float onset = std::max(0.0f, punchRaw - avgBass * 0.90f);
                beatTarget = std::clamp(onset * 2.55f + smoothed[0] * 0.42f, 0.0f, 1.0f);
                beatSmooth += (beatTarget - beatSmooth) * ((beatTarget > beatSmooth) ? 0.80f : 0.30f);
            }
        } else {
            silentTicks++;
            if (silentTicks >= 3) {
                for (float& s : smoothed) s *= 0.78f;
                beatSmooth *= 0.78f;
            }
            if (silentTicks > 10) rollingPeak = std::max(0.03f, rollingPeak * 0.97f);
        }

        {
            std::lock_guard<std::mutex> lk(specMu_);
            spectrum_ = smoothed;
            beatEnergy_ = beatSmooth;
        }
    }

    if (client) client->Stop();
    capture.Reset();
    client.Reset();
    enumerator.Reset();
    if (SUCCEEDED(coHr)) CoUninitialize();
}

void TaskbarStyler::MediaWorkerLoop() {
    RoInitialize(RO_INIT_MULTITHREADED);
    ComPtr<IInspectable> mgr = AcquireGsmtcManager();
    std::wstring lastKey;
    std::wstring curTitle, curArtist;
    std::vector<uint8_t> cachedArt;
    uint64_t artVer = 1;
    int artRetries = 0;

    do {
        if (!mgr) mgr = AcquireGsmtcManager();
        bool isPlaying = false;
        curTitle.clear();
        curArtist.clear();
        bool lostMgr = false;
        ComPtr<IInspectable> sess = PickPlayingSongSession(mgr.Get(), isPlaying, &lostMgr);
        if (lostMgr) mgr.Reset();
        if (sess && isPlaying) {
            using GetStrFn = HRESULT(STDMETHODCALLTYPE*)(void*, HSTRING*);
            using GetPropsAsyncFn = HRESULT(STDMETHODCALLTYPE*)(void*, IInspectable**);
            HSTRING appHs = nullptr;
            std::wstring appId;
            if (SUCCEEDED(VtblFn<GetStrFn>(sess.Get(), 6)(sess.Get(), &appHs))) appId = HStringToWide(appHs);

            ComPtr<IInspectable> propsOp;
            if (SUCCEEDED(VtblFn<GetPropsAsyncFn>(sess.Get(), 7)(sess.Get(), propsOp.Put())) && propsOp) {
                ComPtr<IInspectable> props;
                if (AwaitOpResult(propsOp.Get(), props.Put()) && props) {
                    std::wstring title, artist;
                    HSTRING tHs = nullptr, aHs = nullptr;
                    if (SUCCEEDED(VtblFn<GetStrFn>(props.Get(), 6)(props.Get(), &tHs))) title = HStringToWide(tHs);
                    if (SUCCEEDED(VtblFn<GetStrFn>(props.Get(), 9)(props.Get(), &aHs))) artist = HStringToWide(aHs);

                    int pbType = 0;
                    ComPtr<IInspectable> pbTypeRef;
                    using GetRefFn = HRESULT(STDMETHODCALLTYPE*)(void*, IInspectable**);
                    if (SUCCEEDED(VtblFn<GetRefFn>(props.Get(), 14)(props.Get(), pbTypeRef.Put())) && pbTypeRef) {
                        using GetValFn = HRESULT(STDMETHODCALLTYPE*)(void*, int*);
                        VtblFn<GetValFn>(pbTypeRef.Get(), 6)(pbTypeRef.Get(), &pbType);
                    }

                    // Match music apps cleanly, or any playing audio/media stream carrying cover art (skip pure video if non-music app)
                    std::wstring key = title + L"|" + artist + L"|" + appId;
                    if (key != lastKey) {
                        lastKey = key;
                        artRetries = 0;
                        cachedArt.clear();
                        artVer++;
                    }
                    bool allowThumb = IsKnownMusicApp(appId) || pbType != 2;
                    if (allowThumb && cachedArt.empty() && artRetries < 6) {
                        artRetries++;
                        ComPtr<IInspectable> thumb;
                        using GetThumbFn = HRESULT(STDMETHODCALLTYPE*)(void*, IInspectable**);
                        if (SUCCEEDED(VtblFn<GetThumbFn>(props.Get(), 15)(props.Get(), thumb.Put())) && thumb) {
                            cachedArt = ReadThumbnailBytes(thumb.Get());
                            if (!cachedArt.empty()) artVer++;
                        }
                    }
                    if (!allowThumb && !cachedArt.empty()) {
                        cachedArt.clear();
                        artVer++;
                    }
                    isPlaying = true;
                    curTitle = std::move(title);
                    curArtist = std::move(artist);
                } else {
                    isPlaying = false;
                }
            } else {
                isPlaying = false;
            }
        } else {
            lastKey.clear();
            if (!cachedArt.empty()) {
                cachedArt.clear();
                artVer++;
            }
        }

        {
            std::lock_guard<std::mutex> lk(mediaMu_);
            mediaPlaying_ = isPlaying;
            mediaArtVer_ = artVer;
            if (isPlaying) {
                mediaArtBytes_ = cachedArt;
                mediaTitle_ = curTitle;
                mediaArtist_ = curArtist;
            } else {
                mediaArtBytes_.clear();
                mediaTitle_.clear();
                mediaArtist_.clear();
            }
        }
    } while (WaitForSingleObject(mediaStopEvent_, 750) == WAIT_TIMEOUT);

    mgr.Reset();
    RoUninitialize();
}

bool TaskbarStyler::SyncMediaCoverState() {
    bool playing = false;
    uint64_t ver = 0;
    std::vector<uint8_t> bytesCopy;
    std::wstring mTitle, mArtist;
    {
        std::lock_guard<std::mutex> lk(mediaMu_);
        playing = mediaPlaying_;
        ver = mediaArtVer_;
        mTitle = mediaTitle_;
        mArtist = mediaArtist_;
        if (playing && ver != cachedMediaVer_ && !mediaArtBytes_.empty()) {
            bytesCopy = mediaArtBytes_;
        }
    }

    bool changed = (playing != cachedMediaPlaying_) || (mTitle != cachedMediaTitle_) || (mArtist != cachedMediaArtist_);
    cachedMediaPlaying_ = playing;
    cachedMediaTitle_ = mTitle;
    cachedMediaArtist_ = mArtist;

    if (!playing) {
        cachedMediaArt_.clear();
        if (hasSongPalette_) {
            hasSongPalette_ = false;
            changed = true;
        }
        if (changed && quickPanel_.IsOpen()) {
            quickPanel_.UpdateMedia({false, L"", L"", {}});
        }
        return changed;
    }

    if (ver != cachedMediaVer_) {
        cachedMediaVer_ = ver;
        changed = true;
        cachedMediaArt_ = bytesCopy;
        if (bytesCopy.empty()) {
            hasSongPalette_ = false;
        } else if (wic_) {
            ComPtr<IWICStream> stream;
            ComPtr<IWICBitmapDecoder> dec;
            ComPtr<IWICBitmapFrameDecode> frame;
            ComPtr<IWICFormatConverter> conv;
            if (SUCCEEDED(wic_->CreateStream(stream.Put())) &&
                SUCCEEDED(stream->InitializeFromMemory(bytesCopy.data(), static_cast<DWORD>(bytesCopy.size()))) &&
                SUCCEEDED(wic_->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, dec.Put())) &&
                SUCCEEDED(dec->GetFrame(0, frame.Put())) &&
                SUCCEEDED(wic_->CreateFormatConverter(conv.Put())) &&
                SUCCEEDED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA,
                                           WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) {
                D2D1_COLOR_F p1{}, p2{};
                if (ExtractDualPaletteFromWic(wic_.Get(), conv.Get(), p1, p2)) {
                    songPrimary_ = p1;
                    songSecondary_ = p2;
                    hasSongPalette_ = true;
                }
            }
        }
    }
    if (changed && quickPanel_.IsOpen()) {
        quickPanel_.UpdateMedia({cachedMediaPlaying_, cachedMediaTitle_, cachedMediaArtist_, cachedMediaArt_});
    }
    return changed;
}

void TaskbarStyler::PollSystemStatus(bool force) {
    auto now = std::chrono::steady_clock::now();
    if (!force && lastSysPoll_.time_since_epoch().count() != 0 &&
        std::chrono::duration_cast<std::chrono::milliseconds>(now - lastSysPoll_).count() < 1200) {
        return;
    }
    lastSysPoll_ = now;

    // 1. Battery status, AC state & remaining time
    SYSTEM_POWER_STATUS sps{};
    if (GetSystemPowerStatus(&sps) && sps.BatteryFlag != 128 && sps.BatteryLifePercent <= 100) {
        hasBat_ = true;
        batPct_ = static_cast<int>(sps.BatteryLifePercent);
        batCharging_ = ((sps.BatteryFlag & 8) != 0 || sps.ACLineStatus == 1);
        batMinutes_ = (!batCharging_ && sps.BatteryLifeTime != BATTERY_LIFE_UNKNOWN && sps.BatteryLifeTime > 0)
                    ? static_cast<int>(sps.BatteryLifeTime / 60)
                    : -1;
    } else {
        hasBat_ = false;
        batPct_ = 100;
        batCharging_ = false;
        batMinutes_ = -1;
    }

    // 2. Master render volume, mute state & active output device name
    std::wstring devName;
    if (auto vol = GetRenderEndpointVolume(&devName)) {
        float lv = 1.0f;
        BOOL muted = FALSE;
        bool okV = SUCCEEDED(vol->GetMasterVolumeLevelScalar(&lv));
        bool okM = SUCCEEDED(vol->GetMute(&muted));
        if (okV || okM) {
            hasVol_ = true;
            if (okV) volLevel_ = std::clamp(lv, 0.0f, 1.0f);
            if (okM) volMuted_ = (muted != FALSE);
            volDeviceName_ = std::move(devName);
        }
    } else {
        hasVol_ = false;
        volDeviceName_.clear();
    }

    // 3. Network connectivity: Ethernet vs Wi-Fi (with SSID & signal) vs Offline
    NetKind foundNet = NetKind::Offline;
    std::wstring ethFriendly;
    ULONG bufLen = 16384;
    std::vector<uint8_t> buf(bufLen);
    ULONG flags = GAA_FLAG_INCLUDE_GATEWAYS | GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG res = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                     reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &bufLen);
    if (res == ERROR_BUFFER_OVERFLOW) {
        buf.resize(bufLen);
        res = GetAdaptersAddresses(AF_UNSPEC, flags, nullptr,
                                   reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()), &bufLen);
    }
    if (res == NO_ERROR) {
        bool ethGw = false, wifiGw = false, ethUp = false, wifiUp = false;
        for (auto* aa = reinterpret_cast<PIP_ADAPTER_ADDRESSES>(buf.data()); aa; aa = aa->Next) {
            if (aa->OperStatus != IfOperStatusUp) continue;
            if (aa->IfType == IF_TYPE_SOFTWARE_LOOPBACK || aa->IfType == IF_TYPE_TUNNEL) continue;

            std::wstring desc = LowerStr(aa->Description ? aa->Description : L"");
            std::wstring fname = LowerStr(aa->FriendlyName ? aa->FriendlyName : L"");
            if (desc.find(L"virtual") != std::wstring::npos || desc.find(L"hyper-v") != std::wstring::npos ||
                desc.find(L"vmware") != std::wstring::npos || desc.find(L"virtualbox") != std::wstring::npos ||
                desc.find(L"bluetooth") != std::wstring::npos || desc.find(L"loopback") != std::wstring::npos ||
                desc.find(L"npcap") != std::wstring::npos || desc.find(L"wintun") != std::wstring::npos ||
                desc.find(L"tap-") != std::wstring::npos || desc.find(L"wireguard") != std::wstring::npos ||
                desc.find(L"tailscale") != std::wstring::npos || desc.find(L"zerotier") != std::wstring::npos ||
                fname.find(L"vethernet") != std::wstring::npos) {
                continue;
            }

            bool hasRealIp = false;
            for (auto* ua = aa->FirstUnicastAddress; ua; ua = ua->Next) {
                if (!ua->Address.lpSockaddr) continue;
                if (ua->Address.lpSockaddr->sa_family == AF_INET) {
                    auto* sin = reinterpret_cast<const sockaddr_in*>(ua->Address.lpSockaddr);
                    const uint8_t* b = reinterpret_cast<const uint8_t*>(&sin->sin_addr);
                    if (!(b[0] == 169 && b[1] == 254) && !(b[0] == 127)) {
                        hasRealIp = true;
                        break;
                    }
                } else if (ua->Address.lpSockaddr->sa_family == AF_INET6) {
                    auto* sin6 = reinterpret_cast<const sockaddr_in6*>(ua->Address.lpSockaddr);
                    if (!IN6_IS_ADDR_LINKLOCAL(&sin6->sin6_addr) && !IN6_IS_ADDR_LOOPBACK(&sin6->sin6_addr)) {
                        hasRealIp = true;
                        break;
                    }
                }
            }
            if (!hasRealIp) continue;

            bool hasGw = (aa->FirstGatewayAddress != nullptr);
            if (aa->IfType == IF_TYPE_IEEE80211) {
                wifiUp = true;
                if (hasGw) wifiGw = true;
            } else if (aa->IfType == IF_TYPE_ETHERNET_CSMACD || aa->IfType == IF_TYPE_GIGABITETHERNET) {
                ethUp = true;
                if (hasGw) ethGw = true;
                if (aa->FriendlyName && (hasGw || ethFriendly.empty())) ethFriendly = aa->FriendlyName;
            }
        }
        if (ethGw) foundNet = NetKind::Ethernet;
        else if (wifiGw) foundNet = NetKind::Wifi;
        else if (ethUp) foundNet = NetKind::Ethernet;
        else if (wifiUp) foundNet = NetKind::Wifi;
    }

    netKind_ = foundNet;
    if (netKind_ == NetKind::Wifi) {
        std::wstring ssid;
        int sig = QueryWifiStatus(&ssid);
        wifiSignal_ = (sig >= 0) ? sig : 100;
        wifiBars_ = (wifiSignal_ >= 70) ? 3 : ((wifiSignal_ >= 35) ? 2 : 1);
        wifiSsid_ = std::move(ssid);
        ethName_.clear();
    } else if (netKind_ == NetKind::Ethernet) {
        wifiSignal_ = 0;
        wifiBars_ = 0;
        wifiSsid_.clear();
        ethName_ = std::move(ethFriendly);
    } else {
        wifiSignal_ = 0;
        wifiBars_ = 0;
        wifiSsid_.clear();
        ethName_.clear();
    }
}

void TaskbarStyler::AdjustSystemVolume(float delta01) {
    if (auto vol = GetRenderEndpointVolume()) {
        float cur = volLevel_;
        if (SUCCEEDED(vol->GetMasterVolumeLevelScalar(&cur))) {
            float next = std::clamp(cur + delta01, 0.0f, 1.0f);
            vol->SetMasterVolumeLevelScalar(next, nullptr);
            if (delta01 > 0.0f && next > 0.005f) vol->SetMute(FALSE, nullptr);
            PollSystemStatus(true);
            RenderDock(HiResAnimSec());
        }
    }
}

void TaskbarStyler::ToggleSystemMute() {
    if (auto vol = GetRenderEndpointVolume()) {
        BOOL muted = FALSE;
        if (SUCCEEDED(vol->GetMute(&muted))) {
            vol->SetMute(!muted, nullptr);
            PollSystemStatus(true);
            RenderDock(HiResAnimSec());
        }
    }
}

std::wstring TaskbarStyler::BuildWifiTooltip() const {
    if (netKind_ == NetKind::Ethernet) {
        return ethName_.empty() ? L"Ethernet · Internet access" : (ethName_ + L" · Internet access");
    }
    if (netKind_ == NetKind::Wifi) {
        return wifiSsid_.empty() ? L"Wi-Fi · Internet access" : (wifiSsid_ + L" · Internet access");
    }
    return L"Not connected · No Internet access";
}

std::wstring TaskbarStyler::BuildVolumeTooltip() const {
    if (!hasVol_) return L"No audio output device";
    if (volMuted_ || volLevel_ < 0.01f) {
        return volDeviceName_.empty() ? L"Muted" : (volDeviceName_ + L": Muted");
    }
    int pct = static_cast<int>(std::lround(volLevel_ * 100.0f));
    return volDeviceName_.empty()
         ? (L"Volume: " + std::to_wstring(pct) + L"%")
         : (volDeviceName_ + L": " + std::to_wstring(pct) + L"%");
}

std::wstring TaskbarStyler::BuildBatteryTooltip() const {
    if (!hasBat_) return L"";
    if (batCharging_ && batPct_ >= 99) return L"Battery: 100% (Fully charged)";
    if (batCharging_) return L"Battery: " + std::to_wstring(batPct_) + L"% (Plugged in)";
    if (batMinutes_ > 0) {
        int hrs = batMinutes_ / 60;
        int mins = batMinutes_ % 60;
        std::wstring rem = (hrs > 0)
            ? (std::to_wstring(hrs) + L"h " + std::to_wstring(mins) + L"m remaining")
            : (std::to_wstring(mins) + L"m remaining");
        return L"Battery: " + std::to_wstring(batPct_) + L"% (" + rem + L")";
    }
    return L"Battery: " + std::to_wstring(batPct_) + L"% remaining";
}

std::wstring TaskbarStyler::BuildClockTooltip() const {
    SYSTEMTIME st{};
    GetLocalTime(&st);
    wchar_t buf[128] = {};
    if (GetDateFormatEx(LOCALE_NAME_USER_DEFAULT, DATE_LONGDATE, &st, nullptr, buf, 128, nullptr) > 0) {
        return buf;
    }
    wchar_t fb[32];
    swprintf_s(fb, L"%02d-%02d-%04d", st.wDay, st.wMonth, st.wYear);
    return fb;
}

std::wstring TaskbarStyler::BuildStatusTooltip() const {
    return BuildWifiTooltip() + L"  ·  " + BuildVolumeTooltip() + (hasBat_ ? (L"  ·  " + BuildBatteryTooltip()) : L"");
}

void TaskbarStyler::DrawStatusIcons(float leftX, float cy, bool vertical, bool isHovered) {
    if (!rt_ || !d2d_ || !brush_) return;
    float sc = vertical ? 0.72f : 1.0f;
    float baseAlpha = isHovered ? 0.98f : 0.88f;

    D2D1_COLOR_F cyan = D2D1::ColorF(0.24f, 0.86f, 0.98f, 0.96f);
    D2D1_COLOR_F mint = D2D1::ColorF(0.18f, 0.94f, 0.58f, 0.98f);
    D2D1_COLOR_F coral = D2D1::ColorF(0.96f, 0.34f, 0.36f, 0.96f);
    D2D1_COLOR_F amber = D2D1::ColorF(0.98f, 0.72f, 0.22f, 0.96f);

    float nx = vertical ? (leftX + 10.0f) : (leftX + 13.0f);
    float vx = vertical ? (leftX + 23.0f) : (leftX + 38.0f);
    float bx = vertical ? (leftX + 30.0f) : (leftX + 56.0f);

    if (vertical) {
        trayChevronRect_ = {};
        wifiRect_ = {nx - 8.0f, cy - 9.0f, nx + 8.0f, cy + 9.0f};
        volRect_ = {vx - 6.0f, cy - 9.0f, vx + 7.0f, cy + 9.0f};
        batRect_ = hasBat_ ? D2D1_RECT_F{bx - 2.0f, cy - 9.0f, bx + 16.0f, cy + 9.0f} : D2D1_RECT_F{};
    } else {
        trayChevronRect_ = {leftX - 18.0f, cy - 13.0f, leftX - 2.0f, cy + 13.0f};
        if (statusSubHover_ == 5) {
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.14f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(trayChevronRect_, 5.0f, 5.0f), brush_.Get());
        }
        float tcx = (trayChevronRect_.left + trayChevronRect_.right) * 0.5f;
        brush_->SetColor(D2D1::ColorF(1, 1, 1, statusSubHover_ == 5 ? 0.98f : 0.72f));
        rt_->DrawLine({tcx - 3.6f, cy + 1.8f}, {tcx, cy - 2.2f}, brush_.Get(), 1.55f, roundStroke_.Get());
        rt_->DrawLine({tcx, cy - 2.2f}, {tcx + 3.6f, cy + 1.8f}, brush_.Get(), 1.55f, roundStroke_.Get());

        wifiRect_ = {leftX - 1.0f, cy - 13.0f, leftX + 25.0f, cy + 13.0f};
        volRect_ = {leftX + 26.0f, cy - 13.0f, leftX + 47.0f, cy + 13.0f};
        batRect_ = hasBat_ ? D2D1_RECT_F{leftX + 49.0f, cy - 13.0f, leftX + 109.0f, cy + 13.0f} : D2D1_RECT_F{};
    }

    if (statusSubHover_ >= 1 && statusSubHover_ <= 3) {
        const D2D1_RECT_F& subR = (statusSubHover_ == 1) ? wifiRect_ : ((statusSubHover_ == 2) ? volRect_ : batRect_);
        if (subR.right > subR.left) {
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.14f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(subR, 6.0f, 6.0f), brush_.Get());
        }
    }

    // 1. Network Icon (Ethernet vs Wi-Fi waves vs Offline)
    ID2D1StrokeStyle* rStk = roundStroke_.Get();
    if (netKind_ == NetKind::Ethernet) {
        brush_->SetColor(cyan);
        float wTop = 4.2f * sc, hTop = 3.2f * sc;
        rt_->FillRoundedRectangle(D2D1::RoundedRect({nx - wTop, cy - 6.5f * sc, nx + wTop, cy - 6.5f * sc + hTop * 1.4f}, 1.2f, 1.2f), brush_.Get());
        rt_->DrawLine({nx, cy - 2.0f * sc}, {nx, cy + 0.8f * sc}, brush_.Get(), 1.4f * sc, rStk);
        rt_->DrawLine({nx - 5.5f * sc, cy + 0.8f * sc}, {nx + 5.5f * sc, cy + 0.8f * sc}, brush_.Get(), 1.4f * sc, rStk);
        rt_->DrawLine({nx - 3.6f * sc, cy + 0.8f * sc}, {nx - 3.6f * sc, cy + 3.0f * sc}, brush_.Get(), 1.3f * sc, rStk);
        rt_->DrawLine({nx + 3.6f * sc, cy + 0.8f * sc}, {nx + 3.6f * sc, cy + 3.0f * sc}, brush_.Get(), 1.3f * sc, rStk);
        rt_->FillRoundedRectangle(D2D1::RoundedRect({nx - 5.8f * sc, cy + 2.8f * sc, nx - 1.4f * sc, cy + 6.4f * sc}, 1.0f, 1.0f), brush_.Get());
        rt_->FillRoundedRectangle(D2D1::RoundedRect({nx + 1.4f * sc, cy + 2.8f * sc, nx + 5.8f * sc, cy + 6.4f * sc}, 1.0f, 1.0f), brush_.Get());
    } else {
        float dotY = cy + 5.2f * sc;
        bool online = (netKind_ == NetKind::Wifi);
        brush_->SetColor(online ? cyan : D2D1::ColorF(1, 1, 1, 0.36f));
        rt_->FillEllipse(D2D1::Ellipse({nx, dotY}, 1.75f * sc, 1.75f * sc), brush_.Get());

        for (int arc = 1; arc <= 3; arc++) {
            float r = (1.4f + arc * 3.0f) * sc;
            bool activeBar = online && (arc <= wifiBars_);
            brush_->SetColor(activeBar ? D2D1::ColorF(0.98f, 0.99f, 1.0f, baseAlpha) : D2D1::ColorF(1, 1, 1, online ? 0.20f : 0.34f));
            ComPtr<ID2D1PathGeometry> pg;
            ComPtr<ID2D1GeometrySink> sink;
            if (SUCCEEDED(d2d_->CreatePathGeometry(pg.Put())) && SUCCEEDED(pg->Open(sink.Put()))) {
                float a0 = -2.37f; // ~ -136 deg
                float a1 = -0.77f; // ~ -44 deg
                D2D1_POINT_2F p0{nx + std::cos(a0) * r, dotY + std::sin(a0) * r};
                D2D1_POINT_2F p1{nx + std::cos(a1) * r, dotY + std::sin(a1) * r};
                sink->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc(D2D1::ArcSegment(p1, D2D1::SizeF(r, r), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                rt_->DrawGeometry(pg.Get(), brush_.Get(), 1.85f * sc, rStk);
            }
        }
        if (!online) {
            // Crisp top-left to bottom-right cutout halo + rounded coral slash for Disconnected
            D2D1_POINT_2F s0{nx - 6.6f * sc, cy - 5.2f * sc};
            D2D1_POINT_2F s1{nx + 6.6f * sc, cy + 5.8f * sc};
            brush_->SetColor(D2D1::ColorF(0.04f, 0.06f, 0.10f, 0.92f));
            rt_->DrawLine(s0, s1, brush_.Get(), 3.6f * sc, rStk);
            brush_->SetColor(coral);
            rt_->DrawLine(s0, s1, brush_.Get(), 1.85f * sc, rStk);
        }
    }

    // 2. Volume Speaker + Waves
    {
        bool muted = (!hasVol_ || volMuted_ || volLevel_ < 0.01f);
        brush_->SetColor(muted ? D2D1::ColorF(1, 1, 1, 0.45f) : D2D1::ColorF(1, 1, 1, baseAlpha));
        ComPtr<ID2D1PathGeometry> spk;
        ComPtr<ID2D1GeometrySink> sink;
        if (SUCCEEDED(d2d_->CreatePathGeometry(spk.Put())) && SUCCEEDED(spk->Open(sink.Put()))) {
            sink->BeginFigure({vx - 7.0f * sc, cy - 2.3f * sc}, D2D1_FIGURE_BEGIN_FILLED);
            sink->AddLine({vx - 4.2f * sc, cy - 2.3f * sc});
            sink->AddLine({vx - 0.8f * sc, cy - 5.3f * sc});
            sink->AddLine({vx - 0.8f * sc, cy + 5.3f * sc});
            sink->AddLine({vx - 4.2f * sc, cy + 2.3f * sc});
            sink->AddLine({vx - 7.0f * sc, cy + 2.3f * sc});
            sink->EndFigure(D2D1_FIGURE_END_CLOSED);
            sink->Close();
            rt_->FillGeometry(spk.Get(), brush_.Get());
        }
        if (muted) {
            brush_->SetColor(coral);
            rt_->DrawLine({vx + 1.5f * sc, cy - 2.6f * sc}, {vx + 6.4f * sc, cy + 2.6f * sc}, brush_.Get(), 1.65f * sc, rStk);
            rt_->DrawLine({vx + 6.4f * sc, cy - 2.6f * sc}, {vx + 1.5f * sc, cy + 2.6f * sc}, brush_.Get(), 1.65f * sc, rStk);
        } else {
            int waves = (volLevel_ >= 0.66f) ? 3 : ((volLevel_ >= 0.30f) ? 2 : 1);
            for (int w = 1; w <= 3; w++) {
                if (vertical && w == 3) continue; // Keep vertical micro-glyph crisp
                float r = (1.2f + w * 2.4f) * sc;
                brush_->SetColor((w <= waves) ? D2D1::ColorF(0.32f, 0.88f, 1.0f, baseAlpha) : D2D1::ColorF(1, 1, 1, 0.22f));
                ComPtr<ID2D1PathGeometry> wg;
                ComPtr<ID2D1GeometrySink> ws;
                if (SUCCEEDED(d2d_->CreatePathGeometry(wg.Put())) && SUCCEEDED(wg->Open(ws.Put()))) {
                    float a0 = -0.82f;
                    float a1 = 0.82f;
                    D2D1_POINT_2F p0{vx - 0.4f * sc + std::cos(a0) * r, cy + std::sin(a0) * r};
                    D2D1_POINT_2F p1{vx - 0.4f * sc + std::cos(a1) * r, cy + std::sin(a1) * r};
                    ws->BeginFigure(p0, D2D1_FIGURE_BEGIN_HOLLOW);
                    ws->AddArc(D2D1::ArcSegment(p1, D2D1::SizeF(r, r), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                    ws->EndFigure(D2D1_FIGURE_END_OPEN);
                    ws->Close();
                    rt_->DrawGeometry(wg.Get(), brush_.Get(), 1.55f * sc, rStk);
                }
            }
        }
    }

    // 3. Battery Icon + Charging Bolt + Numeric %
    if (hasBat_) {
        float bw = 18.5f * sc;
        float bh = 10.0f * sc;
        D2D1_RECT_F batR{bx, cy - bh * 0.5f, bx + bw, cy + bh * 0.5f};
        brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.84f));
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(batR, 2.3f * sc, 2.3f * sc), brush_.Get(), 1.25f * sc);
        rt_->FillRoundedRectangle(D2D1::RoundedRect({batR.right + 0.6f * sc, cy - 2.2f * sc, batR.right + 2.4f * sc, cy + 2.2f * sc}, 0.8f, 0.8f), brush_.Get());

        D2D1_COLOR_F fillCol = batCharging_ ? mint : ((batPct_ <= 15) ? coral : ((batPct_ <= 30) ? amber : D2D1::ColorF(0.92f, 0.96f, 1.0f, 0.92f)));
        float innerMax = bw - 3.6f * sc;
        float fillW = std::max(2.0f * sc, innerMax * (static_cast<float>(batPct_) / 100.0f));
        brush_->SetColor(fillCol);
        rt_->FillRoundedRectangle(D2D1::RoundedRect({batR.left + 1.8f * sc, batR.top + 1.8f * sc, batR.left + 1.8f * sc + fillW, batR.bottom - 1.8f * sc}, 1.2f * sc, 1.2f * sc), brush_.Get());

        if (batCharging_) {
            // Crisp charging bolt overlay centered cleanly inside/above battery
            float lx = bx + bw * 0.50f;
            ComPtr<ID2D1PathGeometry> bolt;
            ComPtr<ID2D1GeometrySink> bs;
            if (SUCCEEDED(d2d_->CreatePathGeometry(bolt.Put())) && SUCCEEDED(bolt->Open(bs.Put()))) {
                bs->BeginFigure({lx + 0.8f * sc, cy - 6.6f * sc}, D2D1_FIGURE_BEGIN_FILLED);
                bs->AddLine({lx - 3.0f * sc, cy + 0.4f * sc});
                bs->AddLine({lx - 0.1f * sc, cy + 0.4f * sc});
                bs->AddLine({lx - 1.2f * sc, cy + 6.6f * sc});
                bs->AddLine({lx + 3.0f * sc, cy - 0.5f * sc});
                bs->AddLine({lx + 0.2f * sc, cy - 0.5f * sc});
                bs->EndFigure(D2D1_FIGURE_END_CLOSED);
                bs->Close();
                brush_->SetColor(D2D1::ColorF(0.05f, 0.08f, 0.12f, 0.85f));
                rt_->DrawGeometry(bolt.Get(), brush_.Get(), 1.4f * sc);
                brush_->SetColor(D2D1::ColorF(1.0f, 0.96f, 0.45f, 0.98f));
                rt_->FillGeometry(bolt.Get(), brush_.Get());
            }
        }

        if (!vertical && fmtSmall_) {
            wchar_t pBuf[16];
            swprintf_s(pBuf, L"%d%%", batPct_);
            brush_->SetColor(batCharging_ ? mint : D2D1::ColorF(1, 1, 1, baseAlpha));
            rt_->DrawTextW(pBuf, static_cast<UINT32>(wcslen(pBuf)), fmtSmall_.Get(),
                           {batR.right + 3.0f, cy - 8.0f, batR.right + 36.0f, cy + 8.0f}, brush_.Get());
        }
    }
}

void TaskbarStyler::StartGhostPeek() {
    if (!hwnd_ || !settings_.dockEnabled || hiddenByFullscreen_) return;
    quickPanel_.Close();
    HidePreview();
    ghostPeek_ = true;
    ghostStartTick_ = GetTickCount64();
    ghostClickDoneTick_ = 0;
    ghostOutStartTick_ = 0;
    ghostSawClick_ = false;
    bool btnDown = ((GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0) ||
                   ((GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0);
    ghostWaitRelease_ = btnDown;
    mouseInside_ = false;
    mousePt_ = {-1000.0f, -1000.0f};
    hoveredIdx_ = -1;
    peekHovered_ = false;
    LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
    if ((ex & WS_EX_TRANSPARENT) == 0) {
        SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex | WS_EX_TRANSPARENT);
    }
    RenderDock(HiResAnimSec());
}

void TaskbarStyler::EndGhostPeek() {
    bool wasActive = ghostPeek_;
    ghostPeek_ = false;
    ghostWaitRelease_ = false;
    ghostSawClick_ = false;
    ghostClickDoneTick_ = 0;
    ghostOutStartTick_ = 0;
    if (hwnd_) {
        LONG_PTR ex = GetWindowLongPtrW(hwnd_, GWL_EXSTYLE);
        if ((ex & WS_EX_TRANSPARENT) != 0) {
            SetWindowLongPtrW(hwnd_, GWL_EXSTYLE, ex & ~WS_EX_TRANSPARENT);
        }
        if (wasActive && settings_.dockEnabled && !hiddenByFullscreen_) {
            RenderDock(HiResAnimSec());
        }
    }
}

void TaskbarStyler::ToggleGhostPeek() {
    if (ghostPeek_) EndGhostPeek();
    else StartGhostPeek();
}

void TaskbarStyler::TickGhostPeek() {
    if (!ghostPeek_) return;
    ULONGLONG now = GetTickCount64();
    ULONGLONG elapsed = now - ghostStartTick_;
    bool lDown = (GetAsyncKeyState(VK_LBUTTON) & 0x8000) != 0;
    bool mDown = (GetAsyncKeyState(VK_MBUTTON) & 0x8000) != 0;

    if (ghostWaitRelease_) {
        if (!lDown && !mDown) ghostWaitRelease_ = false;
        return;
    }

    if (lDown) {
        ghostSawClick_ = true;
        ghostClickDoneTick_ = 0;
    } else if (ghostSawClick_) {
        if (ghostClickDoneTick_ == 0) ghostClickDoneTick_ = now;
        else if (now - ghostClickDoneTick_ >= 280) {
            EndGhostPeek();
            return;
        }
    }

    POINT cur{};
    if (GetCursorPos(&cur)) {
        bool inBand = (cur.x >= winX_ - 28 && cur.x <= winX_ + winW_ + 28 &&
                       cur.y >= winY_ - 42 && cur.y <= winY_ + winH_ + 42);
        if (!inBand && elapsed > 2500 && !ghostSawClick_) {
            if (ghostOutStartTick_ == 0) ghostOutStartTick_ = now;
            else if (now - ghostOutStartTick_ > 650) {
                EndGhostPeek();
                return;
            }
        } else {
            ghostOutStartTick_ = 0;
        }
    }

    if (elapsed > 9500 && !lDown) {
        EndGhostPeek();
    }
}

void TaskbarStyler::FlipDockTopBottom() {
    if (!hwnd_ || !settings_.dockEnabled) return;
    quickPanel_.Close();
    HidePreview();
    EndGhostPeek();
    settings_.dockPosition = (settings_.dockPosition == 1) ? 0 : 1;
    mouseInside_ = false;
    mousePt_ = {-1000.0f, -1000.0f};
    hoveredIdx_ = -1;
    peekHovered_ = false;
    RenderDock(HiResAnimSec());
    if (onPositionChanged_) onPositionChanged_(settings_.dockPosition);
}

void TaskbarStyler::ApplySettings(const WallSettings& settings, D2D1_COLOR_F adaptiveAccent, D2D1_COLOR_F secondaryAccent) {
    settings_ = settings;
    adaptiveAccent_ = adaptiveAccent;
    adaptiveSecondary_ = (secondaryAccent.a > 0.05f) ? secondaryAccent : D2D1::ColorF{
        std::min(1.0f, adaptiveAccent.r * 0.65f + 0.25f),
        std::min(1.0f, adaptiveAccent.g * 0.65f + 0.25f),
        std::min(1.0f, adaptiveAccent.b * 0.65f + 0.35f), 1.0f
    };
    // Keep idle/paused taskbar strictly matched to wallpaper (never override with app windows like Spotify)
    screenPalEnabled_ = false;
    screenTargetBlend_ = 0.0f;
    screenBlend_ = 0.0f;
    screenColorDirty_ = false;
    lastLiveThemeKey_.clear();

    // Media monitor runs whenever dock is enabled (supplies QuickPanel info + Liquid Cover spectrum)
    if (settings_.dockEnabled) StartMediaMonitor();
    else StopMediaMonitor();

    // Idle/paused taskbar strictly stays matched to wallpaper
    const TaskbarStyleInfo stInit = GetStyleInfo(settings_.taskbarStyle);
    bool wantSongInit = ((settings_.taskbarStyle == 11 || settings_.taskbarStyle == 12) && cachedMediaPlaying_ && hasSongPalette_);
    PublishLiveThemeState(wantSongInit ? songPrimary_   : (settings_.taskbarStyle <= 10 ? stInit.accentA : adaptiveAccent_),
                          wantSongInit ? songSecondary_ : (settings_.taskbarStyle <= 10 ? stInit.accentB : adaptiveSecondary_),
                          wantSongInit);

    if (!hwnd_) return;

    if (!settings_.dockEnabled) {
        quickPanel_.Close();
        HidePreview();
        EndGhostPeek();
        SyncWorkAreaAppBar(false);
        SetStockHidden(false);
        SetStockAutoHide(false);
        ShowWindow(hwnd_, SW_HIDE);
        return;
    }

    SetStockAutoHide(true);
    SetStockHidden(true);
    if (hiddenByFullscreen_) {
        quickPanel_.Close();
        HidePreview();
        EndGhostPeek();
        SyncWorkAreaAppBar(false);
        ShowWindow(hwnd_, SW_HIDE);
        return;
    }

    RebuildDockItems();
    PollSystemStatus(true);
    SyncWorkAreaAppBar(settings_.dockReserveSpace);
    posSyncNeeded_ = true;
    RenderDock(HiResAnimSec());
}

void TaskbarStyler::PublishWaveSyncShared(D2D1_COLOR_F liveA, D2D1_COLOR_F liveB, bool songActive, bool liquidGlass) {
    if (!waveSyncView_) return;
    struct SyncPkt {
        uint32_t magic;
        uint32_t version;
        uint64_t tickMs;
        int32_t  style;
        uint32_t primRgb;
        uint32_t secRgb;
        float    audioBlend;
        float    beatEnergy;
        float    spectrum[6];
        uint8_t  playing;
        uint8_t  liquidGlass;
        uint8_t  pad[2];
    };
    static_assert(sizeof(SyncPkt) <= 256, "SyncPkt overflow");
    auto toHex = [](float v) -> uint32_t {
        return static_cast<uint32_t>(std::clamp(static_cast<int>(std::lround(v * 255.0f)), 0, 255));
    };
    SyncPkt pkt{};
    pkt.magic = 0x53565746u; // 'FWVS'
    pkt.version = 1;
    pkt.tickMs = GetTickCount64();
    pkt.style = settings_.taskbarStyle;
    pkt.primRgb = (toHex(liveA.r) << 16) | (toHex(liveA.g) << 8) | toHex(liveA.b);
    pkt.secRgb = (toHex(liveB.r) << 16) | (toHex(liveB.g) << 8) | toHex(liveB.b);
    pkt.audioBlend = audioBlend_;
    pkt.beatEnergy = uiBeat_;
    for (int i = 0; i < 6; i++) pkt.spectrum[i] = uiSpectrum_[i];
    pkt.playing = songActive ? 1 : 0;
    pkt.liquidGlass = liquidGlass ? 1 : 0;
    memcpy(waveSyncView_, &pkt, sizeof(pkt));
}

// Sample colors from the active foreground window area using virtual-screen coordinates
// so dock accents follow video/content playing in browsers/media players (not desktop/dock).
void TaskbarStyler::PublishLiveThemeState(D2D1_COLOR_F liveA, D2D1_COLOR_F liveB, bool songActive) {
    auto toHex = [](float v) -> unsigned int {
        return static_cast<unsigned int>(std::clamp(static_cast<int>(std::lround(v * 255.0f)), 0, 255));
    };
    unsigned int pHex = (toHex(liveA.r) << 16) | (toHex(liveA.g) << 8) | toHex(liveA.b);
    unsigned int sHex = (toHex(liveB.r) << 16) | (toHex(liveB.g) << 8) | toHex(liveB.b);
    char keyBuf[96];
    snprintf(keyBuf, sizeof(keyBuf), "%d|%d|%06X|%06X", settings_.taskbarStyle, songActive ? 1 : 0, pHex, sHex);
    if (lastLiveThemeKey_ == keyBuf) return;
    lastLiveThemeKey_ = keyBuf;

    wchar_t appData[MAX_PATH] = {};
    if (!GetEnvironmentVariableW(L"LOCALAPPDATA", appData, MAX_PATH)) return;
    std::wstring dir = std::wstring(appData) + L"\\FluidicWall";
    CreateDirectoryW(dir.c_str(), nullptr);
    std::wstring outPath = dir + L"\\live_theme.dat";
    std::ofstream out(WideToUtf8(outPath), std::ios::binary | std::ios::trunc);
    if (!out.is_open()) return;
    char body[128];
    snprintf(body, sizeof(body), "style=%d\nplaying=%d\nprim=%06X\nsec=%06X\n",
             settings_.taskbarStyle, songActive ? 1 : 0, pHex, sHex);
    out << body;
}

void TaskbarStyler::SampleScreenPalette() {
    HWND fg = GetForegroundWindow();
    if (!fg || fg == hwnd_ || fg == previewHwnd_) {
        screenTargetBlend_ = 0.0f;
        return;
    }
    wchar_t cls[64] = {};
    GetClassNameW(fg, cls, 64);
    if (_wcsicmp(cls, L"Progman") == 0 || _wcsicmp(cls, L"WorkerW") == 0 ||
        _wcsicmp(cls, L"SHELLDLL_DefView") == 0 || _wcsicmp(cls, L"Shell_TrayWnd") == 0 ||
        _wcsicmp(cls, L"FluidicWallDockWnd") == 0 || _wcsicmp(cls, L"FluidicWallPreviewWnd") == 0 ||
        _wcsicmp(cls, L"FluidicWallQuickWnd") == 0) {
        screenTargetBlend_ = 0.0f;
        return;
    }

    RECT rc{};
    if (FAILED(DwmGetWindowAttribute(fg, DWMWA_EXTENDED_FRAME_BOUNDS, &rc, sizeof(rc)))) {
        if (!GetWindowRect(fg, &rc)) return;
    }
    int w = rc.right - rc.left, h = rc.bottom - rc.top;
    if (w < 80 || h < 80) return;

    MONITORINFO monMi = GetDockMonitorInfo(fg);
    constexpr int swatchW = 60, swatchH = 40;
    int sx = std::clamp(static_cast<int>(rc.left + w / 2 - swatchW / 2),
                        static_cast<int>(monMi.rcMonitor.left),
                        static_cast<int>(std::max<LONG>(monMi.rcMonitor.left, monMi.rcMonitor.right - swatchW)));
    int sy = std::clamp(static_cast<int>(rc.top + h / 2 - swatchH / 2),
                        static_cast<int>(monMi.rcMonitor.top),
                        static_cast<int>(std::max<LONG>(monMi.rcMonitor.top, monMi.rcMonitor.bottom - swatchH)));

    HDC hdcSrc = GetDC(nullptr);
    if (!hdcSrc) return;
    HDC hdcMem = CreateCompatibleDC(hdcSrc);
    HBITMAP hBmp = CreateCompatibleBitmap(hdcSrc, swatchW, swatchH);
    HBITMAP hOld = hBmp ? (HBITMAP)SelectObject(hdcMem, hBmp) : nullptr;

    BOOL bltOk = hOld && BitBlt(hdcMem, 0, 0, swatchW, swatchH, hdcSrc, sx, sy, SRCCOPY);

    std::vector<uint32_t> pixels(swatchW * swatchH);
    if (bltOk) {
        BITMAPINFO bmi{};
        bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bmi.bmiHeader.biWidth = swatchW;
        bmi.bmiHeader.biHeight = -swatchH;
        bmi.bmiHeader.biPlanes = 1;
        bmi.bmiHeader.biBitCount = 32;
        bmi.bmiHeader.biCompression = BI_RGB;
        GetDIBits(hdcMem, hBmp, 0, swatchH, pixels.data(), &bmi, DIB_RGB_COLORS);
    }

    if (hOld) SelectObject(hdcMem, hOld);
    if (hBmp) DeleteObject(hBmp);
    if (hdcMem) DeleteDC(hdcMem);
    ReleaseDC(nullptr, hdcSrc);

    if (!bltOk) {
        screenTargetBlend_ = 0.0f;
        return;
    }

    long rL = 0, gL = 0, bL = 0, nL = 0;
    long rR = 0, gR = 0, bR = 0, nR = 0;
    for (int y = 0; y < swatchH; y++) {
        for (int x = 0; x < swatchW; x++) {
            uint32_t p = pixels[static_cast<size_t>(y) * swatchW + x];
            int rr = (p >> 16) & 0xFF, gg = (p >> 8) & 0xFF, bb = p & 0xFF;
            float lum = 0.299f * rr + 0.587f * gg + 0.114f * bb;
            if (lum > 26.0f && lum < 242.0f) {
                if (x < swatchW / 2) { rL += rr; gL += gg; bL += bb; nL++; }
                else                 { rR += rr; gR += gg; bR += bb; nR++; }
            }
        }
    }

    long totalN = nL + nR;
    if (totalN > 400) {
        D2D1_COLOR_F newA = {
            static_cast<float>(rL + rR) / static_cast<float>(totalN) / 255.0f,
            static_cast<float>(gL + gR) / static_cast<float>(totalN) / 255.0f,
            static_cast<float>(bL + bR) / static_cast<float>(totalN) / 255.0f, 1.0f
        };
        D2D1_COLOR_F newB = (nR > 150) ? D2D1_COLOR_F{
            static_cast<float>(rR) / static_cast<float>(nR) / 255.0f,
            static_cast<float>(gR) / static_cast<float>(nR) / 255.0f,
            static_cast<float>(bR) / static_cast<float>(nR) / 255.0f, 1.0f
        } : D2D1_COLOR_F{
            std::max(0.0f, newA.r - 0.12f),
            std::max(0.0f, newA.g - 0.12f),
            std::min(1.0f, newA.b + 0.12f), 1.0f
        };
        float t = 0.22f;
        D2D1_COLOR_F nextA = LerpColorF(screenPalA_, newA, t);
        D2D1_COLOR_F nextB = LerpColorF(screenPalB_, newB, t);
        if (std::fabs(nextA.r - screenPalA_.r) > 0.008f ||
            std::fabs(nextA.g - screenPalA_.g) > 0.008f ||
            std::fabs(nextA.b - screenPalA_.b) > 0.008f ||
            std::fabs(nextB.r - screenPalB_.r) > 0.008f ||
            std::fabs(nextB.g - screenPalB_.g) > 0.008f ||
            std::fabs(nextB.b - screenPalB_.b) > 0.008f) {
            screenColorDirty_ = true;
        }
        screenPalA_ = nextA;
        screenPalB_ = nextB;
        screenTargetBlend_ = 1.0f;
    } else {
        screenTargetBlend_ = 0.0f;
    }
}

void TaskbarStyler::UpdateState(bool fullscreenCovered, bool pausedAnim) {
    animPaused_ = pausedAnim;
    if (!hwnd_ || !settings_.dockEnabled) return;

    auto now = std::chrono::steady_clock::now();
    bool mediaChanged = SyncMediaCoverState();
    screenTargetBlend_ = 0.0f;
    screenBlend_ = 0.0f;
    const TaskbarStyleInfo stInfo = GetStyleInfo(settings_.taskbarStyle);
    bool wantSongNow = ((settings_.taskbarStyle == 11 || settings_.taskbarStyle == 12) && cachedMediaPlaying_ && hasSongPalette_);
    D2D1_COLOR_F pubA = wantSongNow ? songPrimary_   : (settings_.taskbarStyle <= 10 ? stInfo.accentA : adaptiveAccent_);
    D2D1_COLOR_F pubB = wantSongNow ? songSecondary_ : (settings_.taskbarStyle <= 10 ? stInfo.accentB : adaptiveSecondary_);
    PublishLiveThemeState(pubA, pubB, wantSongNow);

    if (fullscreenCovered != hiddenByFullscreen_) {
        hiddenByFullscreen_ = fullscreenCovered;
        if (hiddenByFullscreen_) {
            quickPanel_.Close();
            HidePreview();
            EndGhostPeek();
            SyncWorkAreaAppBar(false);
            ShowWindow(hwnd_, SW_HIDE);
            return;
        } else {
            // Exiting fullscreen — bring the dock back
            posSyncNeeded_ = true;
            SyncWorkAreaAppBar(settings_.dockReserveSpace);
            ShowWindow(hwnd_, SW_SHOWNA);
        }
    }
    SetStockHidden(true);
    if (hiddenByFullscreen_) return;

    TickGhostPeek();
    UpdatePreviewHover();

    bool sysDue = (std::chrono::duration_cast<std::chrono::milliseconds>(now - lastSysPoll_).count() >= 1200);

    if ((!isDragging_ && std::chrono::duration_cast<std::chrono::milliseconds>(now - lastItemScan_).count() >= 1500) || mediaChanged || sysDue) {
        if (!isDragging_ && std::chrono::duration_cast<std::chrono::milliseconds>(now - lastItemScan_).count() >= 1500) {
            RebuildDockItems();
        }
        RenderDock(HiResAnimSec());
    }
}

bool TaskbarStyler::NeedsFastAnimation() const {
    if (!settings_.dockEnabled || hiddenByFullscreen_) return false;
    if (ghostPeek_ || ghostBlend_ > 0.005f || peekHovered_ || peekHoverAnim_ > 0.005f) return true;
    if (previewOpen_ || !pendingPreviewKey_.empty()) return true;
    if (isDragging_ || mouseInside_) return true;
    const TaskbarStyleInfo info = GetStyleInfo(settings_.taskbarStyle);
    if (info.liquidGlass && !animPaused_ && (cachedMediaPlaying_ || audioBlend_ > 0.02f || uiBeat_ > 0.02f)) return true;
    if (std::fabs(songBlend_ - ((info.liquidGlass && cachedMediaPlaying_ && hasSongPalette_) ? 1.0f : 0.0f)) > 0.008f) return true;
    if (std::fabs(screenBlend_ - screenTargetBlend_) > 0.008f || screenColorDirty_) return true;
    for (const auto& it : items_) {
        if (it.hoverAnim > 0.01f) return true;
        if (it.curMain >= 0.0f && std::fabs(it.curMain - it.targetMain) > 0.35f) return true;
    }
    return false;
}

bool TaskbarStyler::NeedsAnimation() const {
    if (NeedsFastAnimation()) return true;
    if (!settings_.dockEnabled || hiddenByFullscreen_) return false;
    const TaskbarStyleInfo info = GetStyleInfo(settings_.taskbarStyle);
    if (info.liquidGlass) return true;
    if (!animPaused_ && info.animated) return true;
    return false;
}

void TaskbarStyler::GetSyncedShaderTheme(D2D1_COLOR_F& outPrim, D2D1_COLOR_F& outSec, float& outBeat, float& outSyncMix,
                                         float* outBass, float* outMid, float* outHigh) const {
    const TaskbarStyleInfo info = GetStyleInfo(settings_.taskbarStyle);
    if (settings_.taskbarStyle <= 10) {
        outPrim = info.accentA;
        outSec = info.accentB;
        outSyncMix = (settings_.taskbarStyle == 0) ? 0.45f : 1.0f;
    } else {
        auto lerpC = [](const D2D1_COLOR_F& a, const D2D1_COLOR_F& b, float t) -> D2D1_COLOR_F {
            return {a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, 1.0f};
        };
        outPrim = lerpC(adaptiveAccent_, songPrimary_, songBlend_);
        outSec  = lerpC(adaptiveSecondary_, songSecondary_, songBlend_);
        outSyncMix = 1.0f;
    }
    outBeat = std::clamp(uiBeat_ * audioBlend_, 0.0f, 1.0f);
    if (outBass) *outBass = std::clamp(uiSpectrum_[0] * audioBlend_, 0.0f, 1.0f);
    if (outMid)  *outMid  = std::clamp((uiSpectrum_[1] * 0.45f + uiSpectrum_[2] * 0.55f) * audioBlend_, 0.0f, 1.0f);
    if (outHigh) *outHigh = std::clamp((uiSpectrum_[4] * 0.50f + uiSpectrum_[5] * 0.50f) * audioBlend_, 0.0f, 1.0f);
}

void TaskbarStyler::RenderTick() {
    if (!hwnd_ || !settings_.dockEnabled || hiddenByFullscreen_) return;
    TickGhostPeek();
    UpdatePreviewHover();
    RenderDock(HiResAnimSec());
}

HICON TaskbarStyler::ExtractIconForShortcut(const std::wstring& lnkPath, std::wstring& outTarget, std::wstring& outArgs, std::wstring& outTitle) {
    outTarget.clear();
    outArgs.clear();
    (void)outTitle;
    std::wstring iconLoc;
    int iconIdx = 0;

    ComPtr<IShellLinkW> psl;
    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(psl.Put())))) {
        ComPtr<IPersistFile> ppf;
        if (SUCCEEDED(psl->QueryInterface(IID_PPV_ARGS(ppf.Put()))) &&
            SUCCEEDED(ppf->Load(lnkPath.c_str(), STGM_READ))) {
            wchar_t tgt[MAX_PATH] = {};
            wchar_t args[MAX_PATH] = {};
            wchar_t iloc[MAX_PATH] = {};
            psl->GetPath(tgt, MAX_PATH, nullptr, SLGP_RAWPATH);
            psl->GetArguments(args, MAX_PATH);
            psl->GetIconLocation(iloc, MAX_PATH, &iconIdx);
            outTarget = tgt;
            outArgs = args;
            iconLoc = iloc;
        }
    }

    // Extract directly from icon resource or target .exe so Explorer doesn't stamp a shortcut arrow overlay!
    auto expandEnv = [](const std::wstring& s) -> std::wstring {
        if (s.empty()) return {};
        wchar_t buf[MAX_PATH] = {};
        ExpandEnvironmentStringsW(s.c_str(), buf, MAX_PATH);
        return buf;
    };
    std::wstring ilExp = expandEnv(iconLoc);
    if (!ilExp.empty()) {
        HICON bigIco = nullptr;
        if (ExtractIconExW(ilExp.c_str(), iconIdx, &bigIco, nullptr, 1) >= 1 && bigIco) {
            return bigIco;
        }
    }
    std::wstring tgtExp = expandEnv(outTarget);
    if (!tgtExp.empty()) {
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(tgtExp.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) {
            return sfi.hIcon;
        }
    }
    SHFILEINFOW sfi{};
    if (SHGetFileInfoW(lnkPath.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON)) {
        return sfi.hIcon;
    }
    return nullptr;
}

HICON TaskbarStyler::ExtractIconForWindow(HWND h, const std::wstring& exePath) {
    auto tryHwnd = [](HWND w) -> HICON {
        if (!w) return nullptr;
        ULONG_PTR res = 0;
        if (SendMessageTimeoutW(w, WM_GETICON, ICON_BIG, 0, SMTO_ABORTIFHUNG, 50, &res) && res)
            return reinterpret_cast<HICON>(res);
        if (SendMessageTimeoutW(w, WM_GETICON, ICON_SMALL2, 0, SMTO_ABORTIFHUNG, 50, &res) && res)
            return reinterpret_cast<HICON>(res);
        HICON hc = reinterpret_cast<HICON>(GetClassLongPtrW(w, GCLP_HICON));
        if (!hc) hc = reinterpret_cast<HICON>(GetClassLongPtrW(w, GCLP_HICONSM));
        return hc;
    };

    HICON ico = tryHwnd(h);
    if (ico) return ico;

    // For UWP ApplicationFrameWindow, inspect CoreWindow child
    HWND core = FindWindowExW(h, nullptr, L"Windows.UI.Core.CoreWindow", nullptr);
    if (core) {
        ico = tryHwnd(core);
        if (ico) return ico;
    }

    if (!exePath.empty()) {
        auto it = ownedIcons_.find(LowerStr(exePath));
        if (it != ownedIcons_.end()) return it->second;
        SHFILEINFOW sfi{};
        if (SHGetFileInfoW(exePath.c_str(), 0, &sfi, sizeof(sfi), SHGFI_ICON | SHGFI_LARGEICON) && sfi.hIcon) {
            ownedIcons_[LowerStr(exePath)] = sfi.hIcon;
            return sfi.hIcon;
        }
    }
    return LoadIconW(nullptr, IDI_APPLICATION);
}

ID2D1Bitmap* TaskbarStyler::BitmapForIconOn(ID2D1RenderTarget* targetRt,
                                            std::unordered_map<std::wstring, ComPtr<ID2D1Bitmap>>& cache,
                                            const std::wstring& key, HICON ico) {
    if (!targetRt || !wic_) return nullptr;
    auto it = cache.find(key);
    if (it != cache.end()) return it->second.Get();

    ComPtr<IWICBitmap> wb;
    auto bitIt = ownedBitmaps_.find(key);
    if (bitIt != ownedBitmaps_.end() && bitIt->second) {
        if (FAILED(wic_->CreateBitmapFromHBITMAP(bitIt->second, nullptr, WICBitmapUseAlpha, wb.Put()))) return nullptr;
    } else if (ico) {
        if (FAILED(wic_->CreateBitmapFromHICON(ico, wb.Put()))) return nullptr;
    } else {
        return nullptr;
    }

    ComPtr<IWICFormatConverter> conv;
    if (FAILED(wic_->CreateFormatConverter(conv.Put()))) return nullptr;
    if (FAILED(conv->Initialize(wb.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
        return nullptr;
    ComPtr<ID2D1Bitmap> bmp;
    if (FAILED(targetRt->CreateBitmapFromWicBitmap(conv.Get(), nullptr, bmp.Put()))) return nullptr;
    ID2D1Bitmap* raw = bmp.Get();
    cache[key] = std::move(bmp);
    return raw;
}

ID2D1Bitmap* TaskbarStyler::BitmapForIcon(const std::wstring& key, HICON ico) {
    return BitmapForIconOn(rt_.Get(), iconBmps_, key, ico);
}

void TaskbarStyler::HidePreview() {
    for (auto& c : previewCards_) {
        if (c.thumb) {
            DwmUnregisterThumbnail(c.thumb);
            c.thumb = nullptr;
        }
    }
    previewCards_.clear();
    previewOpen_ = false;
    previewMouseInside_ = false;
    previewHoverCard_ = -1;
    previewHoverClose_ = false;
    previewAppKey_.clear();
    previewAppId_.clear();
    previewAppIcon_ = nullptr;
    previewWinRect_ = RECT{};
    previewLeaveTick_ = 0;
    if (previewHwnd_ && IsWindowVisible(previewHwnd_)) {
        ShowWindow(previewHwnd_, SW_HIDE);
    }
}

void TaskbarStyler::ShowPreviewForDockItem(size_t itemIdx) {
    if (!previewHwnd_ || !hwnd_ || !d2d_ || !settings_.dockEnabled || hiddenByFullscreen_ || ghostPeek_ || isDragging_) {
        HidePreview();
        return;
    }
    if (itemIdx >= items_.size()) {
        HidePreview();
        return;
    }
    const DockItem& it = items_[itemIdx];
    if (it.kind != DockItem::Kind::App || !it.running || it.windows.empty()) {
        HidePreview();
        return;
    }

    for (auto& c : previewCards_) {
        if (c.thumb) {
            DwmUnregisterThumbnail(c.thumb);
            c.thumb = nullptr;
        }
    }
    previewCards_.clear();

    MONITORINFO mi = GetDockMonitorInfo(hwnd_);
    int monW = std::max(640L, mi.rcMonitor.right - mi.rcMonitor.left);
    float monDipW = static_cast<float>(monW) / dpi_;

    const size_t nCards = std::min<size_t>(6, it.windows.size());
    float pad = 10.0f;
    float gap = 8.0f;
    float maxStripDip = std::max(240.0f, monDipW - 32.0f);
    float cardW = std::clamp((maxStripDip - pad * 2.0f - gap * static_cast<float>(nCards - 1)) / static_cast<float>(nCards),
                             134.0f, 214.0f);
    float headerH = 26.0f;
    float thumbH = std::round(cardW * 0.56f);
    float cardH = headerH + thumbH + 8.0f;
    float popDipW = pad * 2.0f + cardW * static_cast<float>(nCards) + gap * static_cast<float>(nCards - 1);
    float popDipH = pad * 2.0f + cardH;

    int popPxW = std::max(1, static_cast<int>(std::lround(popDipW * dpi_)));
    int popPxH = std::max(1, static_cast<int>(std::lround(popDipH * dpi_)));

    int iconLeftPx = winX_ + static_cast<int>(std::lround(it.hitRect.left * dpi_));
    int iconTopPx = winY_ + static_cast<int>(std::lround(it.hitRect.top * dpi_));
    int iconRightPx = winX_ + static_cast<int>(std::lround(it.hitRect.right * dpi_));
    int iconBottomPx = winY_ + static_cast<int>(std::lround(it.hitRect.bottom * dpi_));
    int iconCxPx = (iconLeftPx + iconRightPx) / 2;
    int iconCyPx = (iconTopPx + iconBottomPx) / 2;
    int gapPx = static_cast<int>(std::lround(10.0f * dpi_));

    int popX = 0, popY = 0;
    if (settings_.dockPosition == 2) { // Left
        popX = iconRightPx + gapPx;
        popY = std::clamp(iconCyPx - popPxH / 2, static_cast<int>(mi.rcMonitor.top) + 8, static_cast<int>(mi.rcMonitor.bottom) - popPxH - 8);
    } else if (settings_.dockPosition == 3) { // Right
        popX = iconLeftPx - popPxW - gapPx;
        popY = std::clamp(iconCyPx - popPxH / 2, static_cast<int>(mi.rcMonitor.top) + 8, static_cast<int>(mi.rcMonitor.bottom) - popPxH - 8);
    } else if (settings_.dockPosition == 1) { // Top
        popX = std::clamp(iconCxPx - popPxW / 2, static_cast<int>(mi.rcMonitor.left) + 8, static_cast<int>(mi.rcMonitor.right) - popPxW - 8);
        popY = iconBottomPx + gapPx;
    } else { // Bottom
        popX = std::clamp(iconCxPx - popPxW / 2, static_cast<int>(mi.rcMonitor.left) + 8, static_cast<int>(mi.rcMonitor.right) - popPxW - 8);
        popY = iconTopPx - popPxH - gapPx;
    }

    D2D1_SIZE_U targetSz = D2D1::SizeU(static_cast<UINT32>(popPxW), static_cast<UINT32>(popPxH));
    if (!previewRt_) {
        D2D1_RENDER_TARGET_PROPERTIES rtProps = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
            96.0f * dpi_, 96.0f * dpi_);
        D2D1_HWND_RENDER_TARGET_PROPERTIES hProps = D2D1::HwndRenderTargetProperties(
            previewHwnd_, targetSz, D2D1_PRESENT_OPTIONS_IMMEDIATELY);
        if (SUCCEEDED(d2d_->CreateHwndRenderTarget(rtProps, hProps, previewRt_.Put())) && previewRt_) {
            previewRt_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), previewBrush_.Put());
        }
    } else {
        previewRt_->SetDpi(96.0f * dpi_, 96.0f * dpi_);
        previewRt_->Resize(targetSz);
    }

    previewAppKey_ = it.sortKey;
    previewAppId_ = it.id;
    previewAppIcon_ = it.icon;
    previewAnchorDip_ = it.hitRect;
    previewWinRect_ = {popX, popY, popX + popPxW, popY + popPxH};
    previewOpen_ = true;
    previewLeaveTick_ = 0;

    SetWindowPos(previewHwnd_, HWND_TOPMOST, popX, popY, popPxW, popPxH, SWP_NOACTIVATE | SWP_SHOWWINDOW);

    for (size_t k = 0; k < nCards; k++) {
        const DockWindowInfo& w = it.windows[k];
        PreviewCard c;
        c.targetHwnd = w.hwnd;
        c.title = w.title.empty() ? it.title : w.title;
        c.active = w.active;
        float cx0 = pad + static_cast<float>(k) * (cardW + gap);
        float cy0 = pad;
        c.cardRect = {cx0, cy0, cx0 + cardW, cy0 + cardH};
        c.closeRect = {c.cardRect.right - 22.0f, c.cardRect.top + 4.0f, c.cardRect.right - 4.0f, c.cardRect.top + 22.0f};
        c.thumbRect = {c.cardRect.left + 6.0f, c.cardRect.top + headerH, c.cardRect.right - 6.0f, c.cardRect.bottom - 6.0f};

        if (w.hwnd && IsWindow(w.hwnd)) {
            HTHUMBNAIL th = nullptr;
            if (SUCCEEDED(DwmRegisterThumbnail(previewHwnd_, w.hwnd, &th)) && th) {
                SIZE srcSz{};
                if (SUCCEEDED(DwmQueryThumbnailSourceSize(th, &srcSz)) && srcSz.cx > 0 && srcSz.cy > 0) {
                    float boxW = c.thumbRect.right - c.thumbRect.left;
                    float boxH = c.thumbRect.bottom - c.thumbRect.top;
                    float aspect = static_cast<float>(srcSz.cx) / static_cast<float>(srcSz.cy);
                    float drawW = boxW;
                    float drawH = drawW / aspect;
                    if (drawH > boxH) {
                        drawH = boxH;
                        drawW = drawH * aspect;
                    }
                    float dx = c.thumbRect.left + (boxW - drawW) * 0.5f;
                    float dy = c.thumbRect.top + (boxH - drawH) * 0.5f;
                    DWM_THUMBNAIL_PROPERTIES props{};
                    props.dwFlags = DWM_TNP_RECTDESTINATION | DWM_TNP_VISIBLE | DWM_TNP_OPACITY | DWM_TNP_SOURCECLIENTAREAONLY;
                    props.fVisible = TRUE;
                    props.opacity = 255;
                    props.fSourceClientAreaOnly = FALSE;
                    props.rcDestination = {
                        static_cast<LONG>(std::lround(dx * dpi_)),
                        static_cast<LONG>(std::lround(dy * dpi_)),
                        static_cast<LONG>(std::lround((dx + drawW) * dpi_)),
                        static_cast<LONG>(std::lround((dy + drawH) * dpi_))
                    };
                    if (SUCCEEDED(DwmUpdateThumbnailProperties(th, &props))) {
                        c.thumb = th;
                        c.hasThumb = true;
                    } else {
                        DwmUnregisterThumbnail(th);
                    }
                } else {
                    DwmUnregisterThumbnail(th);
                }
            }
        }
        previewCards_.push_back(std::move(c));
    }

    PaintPreview();
    InvalidateRect(previewHwnd_, nullptr, FALSE);
}

void TaskbarStyler::PaintPreview() {
    if (!previewRt_ || !previewBrush_ || !previewOpen_) return;
    D2D1_SIZE_F sz = previewRt_->GetSize();
    if (sz.width < 4.0f || sz.height < 4.0f) return;

    D2D1_COLOR_F acc = (settings_.taskbarStyle == 12 && hasSongPalette_ && cachedMediaPlaying_)
                     ? songPrimary_
                     : adaptiveAccent_;
    D2D1_COLOR_F acc2 = (settings_.taskbarStyle == 12 && hasSongPalette_ && cachedMediaPlaying_)
                      ? songSecondary_
                      : adaptiveSecondary_;

    previewRt_->BeginDraw();
    previewRt_->Clear(D2D1::ColorF(0.055f, 0.075f, 0.125f, 1.0f));

    ComPtr<ID2D1LinearGradientBrush> bgGrad;
    D2D1_GRADIENT_STOP stops[2] = {
        {0.0f, D2D1::ColorF(acc.r * 0.22f + 0.05f, acc.g * 0.22f + 0.07f, acc.b * 0.24f + 0.12f, 1.0f)},
        {1.0f, D2D1::ColorF(acc2.r * 0.10f + 0.04f, acc2.g * 0.10f + 0.05f, acc2.b * 0.14f + 0.09f, 1.0f)}
    };
    ComPtr<ID2D1GradientStopCollection> sc;
    if (SUCCEEDED(previewRt_->CreateGradientStopCollection(stops, 2, sc.Put())) &&
        SUCCEEDED(previewRt_->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0, 0}, {sz.width, sz.height}), sc.Get(), bgGrad.Put()))) {
        previewRt_->FillRectangle({0, 0, sz.width, sz.height}, bgGrad.Get());
    }

    ID2D1Bitmap* appBmp = BitmapForIconOn(previewRt_.Get(), previewIconBmps_, previewAppId_, previewAppIcon_);

    if (fmtTip_) fmtTip_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
    for (size_t i = 0; i < previewCards_.size(); i++) {
        const auto& c = previewCards_[i];
        bool hov = (static_cast<int>(i) == previewHoverCard_);

        D2D1_COLOR_F cardFill = hov
            ? D2D1::ColorF(0.13f, 0.17f, 0.26f, 0.96f)
            : (c.active ? D2D1::ColorF(0.10f, 0.14f, 0.22f, 0.96f) : D2D1::ColorF(0.08f, 0.11f, 0.18f, 0.92f));
        previewBrush_->SetColor(cardFill);
        previewRt_->FillRoundedRectangle(D2D1::RoundedRect(c.cardRect, 8.0f, 8.0f), previewBrush_.Get());

        if (c.active || hov) {
            previewBrush_->SetColor(c.active ? D2D1::ColorF(0.22f, 0.88f, 0.72f, 0.88f)
                                             : D2D1::ColorF(acc.r, acc.g, acc.b, 0.72f));
            previewRt_->DrawRoundedRectangle(D2D1::RoundedRect(c.cardRect, 8.0f, 8.0f), previewBrush_.Get(), 1.4f);
        } else {
            previewBrush_->SetColor(D2D1::ColorF(1, 1, 1, 0.10f));
            previewRt_->DrawRoundedRectangle(D2D1::RoundedRect(c.cardRect, 8.0f, 8.0f), previewBrush_.Get(), 1.0f);
        }

        float titleLeft = c.cardRect.left + 8.0f;
        if (appBmp) {
            D2D1_RECT_F miniIco{titleLeft, c.cardRect.top + 6.0f, titleLeft + 14.0f, c.cardRect.top + 20.0f};
            previewRt_->DrawBitmap(appBmp, miniIco, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            titleLeft += 18.0f;
        }
        float titleRight = c.closeRect.left - 3.0f;
        std::wstring disp = c.title;
        if (disp.size() > 26) {
            disp.resize(25);
            disp.push_back(L'\u2026');
        }
        if (fmtTip_ && titleRight > titleLeft + 12.0f) {
            previewBrush_->SetColor(D2D1::ColorF(1, 1, 1, hov || c.active ? 0.96f : 0.82f));
            previewRt_->DrawTextW(disp.c_str(), static_cast<UINT32>(disp.size()), fmtTip_.Get(),
                                  {titleLeft, c.cardRect.top + 3.0f, titleRight, c.cardRect.top + 23.0f},
                                  previewBrush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }

        if (hov && previewHoverClose_) {
            previewBrush_->SetColor(D2D1::ColorF(0.92f, 0.25f, 0.28f, 0.94f));
            previewRt_->FillRoundedRectangle(D2D1::RoundedRect(c.closeRect, 5.0f, 5.0f), previewBrush_.Get());
        } else if (hov) {
            previewBrush_->SetColor(D2D1::ColorF(1, 1, 1, 0.14f));
            previewRt_->FillRoundedRectangle(D2D1::RoundedRect(c.closeRect, 5.0f, 5.0f), previewBrush_.Get());
        }
        float xcx = (c.closeRect.left + c.closeRect.right) * 0.5f;
        float xcy = (c.closeRect.top + c.closeRect.bottom) * 0.5f;
        float xr = 3.2f;
        previewBrush_->SetColor(D2D1::ColorF(1, 1, 1, (hov && previewHoverClose_) ? 1.0f : (hov ? 0.90f : 0.50f)));
        previewRt_->DrawLine({xcx - xr, xcy - xr}, {xcx + xr, xcy + xr}, previewBrush_.Get(), 1.35f);
        previewRt_->DrawLine({xcx + xr, xcy - xr}, {xcx - xr, xcy + xr}, previewBrush_.Get(), 1.35f);

        previewBrush_->SetColor(D2D1::ColorF(0.03f, 0.04f, 0.08f, 0.92f));
        previewRt_->FillRoundedRectangle(D2D1::RoundedRect(c.thumbRect, 5.0f, 5.0f), previewBrush_.Get());
        if (!c.hasThumb && appBmp) {
            float mcx = (c.thumbRect.left + c.thumbRect.right) * 0.5f;
            float mcy = (c.thumbRect.top + c.thumbRect.bottom) * 0.5f - 6.0f;
            previewRt_->DrawBitmap(appBmp, {mcx - 18.0f, mcy - 18.0f, mcx + 18.0f, mcy + 18.0f}, 0.92f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
            if (fmtSmall_) {
                previewBrush_->SetColor(D2D1::ColorF(1, 1, 1, 0.56f));
                previewRt_->DrawTextW(L"Minimized", 9, fmtSmall_.Get(),
                                      {c.thumbRect.left, mcy + 20.0f, c.thumbRect.right, c.thumbRect.bottom},
                                      previewBrush_.Get());
            }
        }
    }
    if (fmtTip_) fmtTip_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);

    HRESULT hr = previewRt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        previewIconBmps_.clear();
        previewBrush_.Reset();
        previewRt_.Reset();
    }
}

void TaskbarStyler::UpdatePreviewHover() {
    if (!hwnd_ || !settings_.dockEnabled || hiddenByFullscreen_ || ghostPeek_ || isDragging_) {
        if (previewOpen_) HidePreview();
        pendingPreviewKey_.clear();
        return;
    }

    ULONGLONG now = GetTickCount64();
    int curAppIdx = -1;
    if (mouseInside_ && hoveredIdx_ >= 0 && hoveredIdx_ < static_cast<int>(items_.size())) {
        const auto& ht = items_[hoveredIdx_];
        if (ht.kind == DockItem::Kind::App && ht.running && !ht.windows.empty()) {
            curAppIdx = hoveredIdx_;
        }
    }

    if (curAppIdx >= 0) {
        const auto& ht = items_[curAppIdx];
        previewLeaveTick_ = 0;
        if (previewOpen_) {
            if (previewAppKey_ != ht.sortKey) {
                ShowPreviewForDockItem(static_cast<size_t>(curAppIdx));
            }
            return;
        }
        if (pendingPreviewKey_ != ht.sortKey) {
            pendingPreviewKey_ = ht.sortKey;
            pendingPreviewHoverStart_ = now;
        } else if (now - pendingPreviewHoverStart_ >= 110) {
            pendingPreviewKey_.clear();
            ShowPreviewForDockItem(static_cast<size_t>(curAppIdx));
        }
        return;
    }

    pendingPreviewKey_.clear();
    if (!previewOpen_) return;

    POINT cur{};
    if (!GetCursorPos(&cur)) return;

    RECT expPrev = previewWinRect_;
    InflateRect(&expPrev, 10, 10);
    if (PtInRect(&expPrev, cur) || previewMouseInside_) {
        previewLeaveTick_ = 0;
        return;
    }

    int aLeft = winX_ + static_cast<int>(std::lround(previewAnchorDip_.left * dpi_)) - 6;
    int aTop = winY_ + static_cast<int>(std::lround(previewAnchorDip_.top * dpi_)) - 6;
    int aRight = winX_ + static_cast<int>(std::lround(previewAnchorDip_.right * dpi_)) + 6;
    int aBottom = winY_ + static_cast<int>(std::lround(previewAnchorDip_.bottom * dpi_)) + 6;
    RECT bridge{aLeft, aTop, aRight, aBottom};
    if (settings_.dockPosition == 1) bridge.bottom = std::max(bridge.bottom, previewWinRect_.top + 6);
    else if (settings_.dockPosition == 2) bridge.right = std::max(bridge.right, previewWinRect_.left + 6);
    else if (settings_.dockPosition == 3) bridge.left = std::min(bridge.left, previewWinRect_.right - 6);
    else bridge.top = std::min(bridge.top, previewWinRect_.bottom - 6);

    if (PtInRect(&bridge, cur)) {
        previewLeaveTick_ = 0;
        return;
    }

    if (previewLeaveTick_ == 0) previewLeaveTick_ = now;
    else if (now - previewLeaveTick_ >= 200) {
        HidePreview();
    }
}

LRESULT CALLBACK TaskbarStyler::PreviewWndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    TaskbarStyler* s = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        s = static_cast<TaskbarStyler*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
    } else {
        s = reinterpret_cast<TaskbarStyler*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return s ? s->PreviewWndProc(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT TaskbarStyler::PreviewWndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            PaintPreview();
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_MOUSEMOVE: {
            if (!previewMouseInside_) {
                previewMouseInside_ = true;
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
            }
            previewLeaveTick_ = 0;
            float fx = static_cast<float>(GET_X_LPARAM(lp)) / dpi_;
            float fy = static_cast<float>(GET_Y_LPARAM(lp)) / dpi_;
            int nhov = -1;
            bool nclose = false;
            for (int i = 0; i < static_cast<int>(previewCards_.size()); i++) {
                if (PtInRectF(previewCards_[i].cardRect, fx, fy)) {
                    nhov = i;
                    nclose = PtInRectF(previewCards_[i].closeRect, fx, fy);
                    break;
                }
            }
            if (nhov != previewHoverCard_ || nclose != previewHoverClose_) {
                previewHoverCard_ = nhov;
                previewHoverClose_ = nclose;
                PaintPreview();
            }
            return 0;
        }
        case WM_MOUSELEAVE:
            previewMouseInside_ = false;
            previewHoverCard_ = -1;
            previewHoverClose_ = false;
            PaintPreview();
            return 0;
        case WM_LBUTTONUP: {
            float fx = static_cast<float>(GET_X_LPARAM(lp)) / dpi_;
            float fy = static_cast<float>(GET_Y_LPARAM(lp)) / dpi_;
            for (size_t i = 0; i < previewCards_.size(); i++) {
                const auto& c = previewCards_[i];
                if (!PtInRectF(c.cardRect, fx, fy)) continue;
                HWND target = c.targetHwnd;
                if (PtInRectF(c.closeRect, fx, fy)) {
                    if (target && IsWindow(target)) PostMessageW(target, WM_CLOSE, 0, 0);
                    if (previewCards_.size() <= 1) {
                        HidePreview();
                    } else {
                        for (auto& it : items_) {
                            if (it.kind == DockItem::Kind::App && it.sortKey == previewAppKey_) {
                                it.windows.erase(std::remove_if(it.windows.begin(), it.windows.end(),
                                    [target](const DockWindowInfo& w) { return w.hwnd == target; }), it.windows.end());
                                it.running = !it.windows.empty();
                                it.hwnd = it.windows.empty() ? nullptr : it.windows.front().hwnd;
                                break;
                            }
                        }
                        for (size_t idx = 0; idx < items_.size(); idx++) {
                            if (items_[idx].kind == DockItem::Kind::App && items_[idx].sortKey == previewAppKey_) {
                                ShowPreviewForDockItem(idx);
                                break;
                            }
                        }
                    }
                    lastItemScan_ = std::chrono::steady_clock::time_point{};
                } else {
                    ForceForegroundWindow(target);
                    HidePreview();
                }
                return 0;
            }
            return 0;
        }
        case WM_RBUTTONUP:
            HidePreview();
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}

void TaskbarStyler::RebuildDockItems() {
    lastItemScan_ = std::chrono::steady_clock::now();

    std::unordered_map<std::wstring, float> prevHov;
    std::unordered_map<std::wstring, float> prevCurMain;
    for (const auto& it : items_) {
        prevHov[it.id] = it.hoverAnim;
        if (it.curMain >= 0.0f) prevCurMain[it.sortKey.empty() ? it.id : it.sortKey] = it.curMain;
    }

    std::vector<DockItem> sysItems, appItems, clkItems;

    // 1. Start Menu button
    {
        DockItem d;
        d.kind = DockItem::Kind::Start;
        d.id = L"sys:start";
        d.sortKey = d.id;
        d.title = L"Start Menu";
        d.hoverAnim = prevHov[d.id];
        sysItems.push_back(std::move(d));
    }

    // 2. Search button
    if (settings_.dockShowSearch) {
        DockItem d;
        d.kind = DockItem::Kind::Search;
        d.id = L"sys:search";
        d.sortKey = d.id;
        d.title = L"Search (Win+S)";
        d.hoverAnim = prevHov[d.id];
        sysItems.push_back(std::move(d));
    }

    // 3. Pinned Shortcuts from User Pinned\TaskBar + Store/MSIX UWP pins from Taskband registry
    std::unordered_map<std::wstring, size_t> pinnedByExe;
    std::unordered_map<std::wstring, size_t> pinnedByTitle;
    std::unordered_map<std::wstring, size_t> pinnedByPkg;
    std::vector<std::wstring> unpinnedCustom;
    {
        std::wstring pinTxt = GetWallDataDir() + L"\\dock_pins.txt";
        std::ifstream pinIn(WideToUtf8(pinTxt), std::ios::binary);
        std::string line;
        while (std::getline(pinIn, line)) {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            if (line.size() < 2) continue;
            if (line[0] == '-') {
                unpinnedCustom.push_back(LowerStr(Utf8ToWide(line.substr(1))));
            } else if (line[0] == '+') {
                std::string rest = line.substr(1);
                auto p1 = rest.find('|');
                auto p2 = (p1 != std::string::npos) ? rest.find('|', p1 + 1) : std::string::npos;
                if (p1 != std::string::npos && p2 != std::string::npos) {
                    std::wstring sk = LowerStr(Utf8ToWide(rest.substr(0, p1)));
                    std::wstring ttl = Utf8ToWide(rest.substr(p1 + 1, p2 - p1 - 1));
                    std::wstring lp = Utf8ToWide(rest.substr(p2 + 1));
                    if (!sk.empty() && !lp.empty()) {
                        DockItem d;
                        d.kind = DockItem::Kind::App;
                        d.id = L"cpin:" + sk;
                        d.sortKey = sk;
                        d.title = ttl.empty() ? sk : ttl;
                        d.launchPath = lp;
                        d.pinned = true;
                        d.hoverAnim = prevHov[d.id];
                        auto cmIt = prevCurMain.find(d.sortKey);
                        if (cmIt != prevCurMain.end()) d.curMain = cmIt->second;
                        d.icon = ExtractIconForWindow(nullptr, lp);
                        std::wstring base = ExeBaseLower(lp);
                        if (!base.empty()) pinnedByExe[base] = appItems.size();
                        pinnedByTitle[LowerStr(d.title)] = appItems.size();
                        appItems.push_back(std::move(d));
                    }
                }
            }
        }
    }
    auto isUnpinnedCustom = [&](const std::wstring& sk) {
        std::wstring low = LowerStr(sk);
        return std::find(unpinnedCustom.begin(), unpinnedCustom.end(), low) != unpinnedCustom.end();
    };
    wchar_t appData[MAX_PATH] = {};
    if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
        std::wstring pinDir = std::wstring(appData) + L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar";
        WIN32_FIND_DATAW fd{};
        HANDLE hf = FindFirstFileW((pinDir + L"\\*.lnk").c_str(), &fd);
        if (hf != INVALID_HANDLE_VALUE) {
            do {
                if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                std::wstring full = pinDir + L"\\" + fd.cFileName;
                std::wstring title = fd.cFileName;
                if (title.size() > 4) title.resize(title.size() - 4);
                std::wstring tgt, args, unusedTitle;
                HICON ico = nullptr;
                std::wstring cacheKey = L"pin:" + LowerStr(full);
                auto icIt = ownedIcons_.find(cacheKey);
                if (icIt != ownedIcons_.end()) {
                    ico = icIt->second;
                    ComPtr<IShellLinkW> psl;
                    if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(psl.Put())))) {
                        ComPtr<IPersistFile> ppf;
                        if (SUCCEEDED(psl->QueryInterface(IID_PPV_ARGS(ppf.Put()))) && SUCCEEDED(ppf->Load(full.c_str(), STGM_READ))) {
                            wchar_t tb[MAX_PATH] = {}, ab[MAX_PATH] = {};
                            psl->GetPath(tb, MAX_PATH, nullptr, SLGP_RAWPATH);
                            psl->GetArguments(ab, MAX_PATH);
                            tgt = tb; args = ab;
                        }
                    }
                } else {
                    ico = ExtractIconForShortcut(full, tgt, args, unusedTitle);
                    if (ico) ownedIcons_[cacheKey] = ico;
                }

                DockItem d;
                d.kind = DockItem::Kind::App;
                d.id = cacheKey;
                d.sortKey = L"pin:" + LowerStr(fd.cFileName);
                d.title = title;
                d.launchPath = full;
                d.launchArgs = args;
                d.pinLnkPath = full;
                d.pinned = true;
                d.icon = ico;
                d.hoverAnim = prevHov[d.id];
                auto cmIt = prevCurMain.find(d.sortKey);
                if (cmIt != prevCurMain.end()) d.curMain = cmIt->second;
                std::wstring base = ExeBaseLower(tgt);
                if (!base.empty()) pinnedByExe[base] = appItems.size();
                if (_wcsicmp(title.c_str(), L"File Explorer") == 0) pinnedByExe[L"explorer.exe"] = appItems.size();
                pinnedByTitle[LowerStr(title)] = appItems.size();
                appItems.push_back(std::move(d));
            } while (FindNextFileW(hf, &fd));
            FindClose(hf);
        }
    }

    // 3b. Pinned Microsoft Store / MSIX UWP Apps (e.g., WhatsApp, Store, Settings) stored in Taskband\Favorites
    {
        HKEY hk = nullptr;
        if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Taskband", 0, KEY_READ, &hk) == ERROR_SUCCESS) {
            DWORD sz = 0, type = 0;
            if (RegQueryValueExW(hk, L"Favorites", nullptr, &type, nullptr, &sz) == ERROR_SUCCESS && type == REG_BINARY && sz > 16) {
                std::vector<uint8_t> fav(sz);
                if (RegQueryValueExW(hk, L"Favorites", nullptr, nullptr, fav.data(), &sz) == ERROR_SUCCESS) {
                    auto isAumidChar = [](uint8_t c) {
                        return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') ||
                               c == '.' || c == '_' || c == '-' || c == '!';
                    };
                    auto isAlnum = [](wchar_t c) {
                        return (c >= L'A' && c <= L'Z') || (c >= L'a' && c <= L'z') || (c >= L'0' && c <= L'9');
                    };
                    std::vector<std::wstring> foundAumids;
                    for (size_t i = 0; i + 1 < sz; ) {
                        if (isAumidChar(fav[i]) && fav[i + 1] == 0) {
                            std::wstring run;
                            size_t p = i;
                            while (p + 1 < sz && isAumidChar(fav[p]) && fav[p + 1] == 0) {
                                run.push_back(static_cast<wchar_t>(fav[p]));
                                p += 2;
                            }
                            while (!run.empty() && !isAlnum(run.front())) run.erase(run.begin());
                            while (!run.empty() && !isAlnum(run.back())) run.pop_back();
                            auto bang = run.find(L'!');
                            auto us = (bang != std::wstring::npos) ? run.rfind(L'_', bang) : std::wstring::npos;
                            if (bang != std::wstring::npos && us != std::wstring::npos &&
                                us > 2 && (bang - us - 1) == 13 && bang + 1 < run.size()) {
                                bool dup = false;
                                for (const auto& ex : foundAumids) {
                                    if (_wcsicmp(ex.c_str(), run.c_str()) == 0) { dup = true; break; }
                                }
                                if (!dup) foundAumids.push_back(run);
                                i = p;
                                continue;
                            }
                        }
                        i++;
                    }

                    for (const auto& aumid : foundAumids) {
                        std::wstring appsPath = L"shell:AppsFolder\\" + aumid;
                        ComPtr<IShellItem> psi;
                        if (FAILED(SHCreateItemFromParsingName(appsPath.c_str(), nullptr, IID_PPV_ARGS(psi.Put()))) || !psi)
                            continue;

                        PWSTR dispName = nullptr;
                        std::wstring title = aumid;
                        if (SUCCEEDED(psi->GetDisplayName(SIGDN_NORMALDISPLAY, &dispName)) && dispName) {
                            title = dispName;
                            CoTaskMemFree(dispName);
                        }
                        if (pinnedByTitle.count(LowerStr(title))) continue;

                        std::wstring cacheKey = L"uwp:" + LowerStr(aumid);
                        if (!ownedBitmaps_.count(cacheKey)) {
                            ComPtr<IShellItemImageFactory> imgFac;
                            if (SUCCEEDED(psi->QueryInterface(IID_PPV_ARGS(imgFac.Put()))) && imgFac) {
                                HBITMAP hb = nullptr;
                                if (SUCCEEDED(imgFac->GetImage({64, 64}, SIIGBF_ICONONLY | SIIGBF_BIGGERSIZEOK, &hb)) && hb) {
                                    ownedBitmaps_[cacheKey] = hb;
                                }
                            }
                        }

                        DockItem d;
                        d.kind = DockItem::Kind::App;
                        d.id = cacheKey;
                        d.sortKey = L"aumid:" + LowerStr(aumid);
                        if (isUnpinnedCustom(d.sortKey)) continue;
                        d.title = title;
                        d.launchPath = appsPath;
                        d.pinned = true;
                        d.hoverAnim = prevHov[d.id];
                        auto cmIt = prevCurMain.find(d.sortKey);
                        if (cmIt != prevCurMain.end()) d.curMain = cmIt->second;

                        auto us = aumid.find(L'_');
                        std::wstring pkgPrefix = (us != std::wstring::npos) ? LowerStr(aumid.substr(0, us)) : L"";
                        if (!pkgPrefix.empty()) pinnedByPkg[pkgPrefix] = appItems.size();
                        pinnedByTitle[LowerStr(title)] = appItems.size();
                        appItems.push_back(std::move(d));
                    }
                }
            }
            RegCloseKey(hk);
        }
    }

    // 3c. User Dock Plugins (%LOCALAPPDATA%\FluidicWall\plugins\*.json)
    {
        std::wstring plugDir = GetWallDataDir() + L"\\plugins";
        WIN32_FIND_DATAW pfd{};
        HANDLE ph = FindFirstFileW((plugDir + L"\\*.json").c_str(), &pfd);
        if (ph != INVALID_HANDLE_VALUE) {
            do {
                if (pfd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
                std::wstring fp = plugDir + L"\\" + pfd.cFileName;
                std::ifstream pin(WideToUtf8(fp), std::ios::binary);
                if (!pin.is_open()) continue;
                std::string raw((std::istreambuf_iterator<char>(pin)), std::istreambuf_iterator<char>());
                JsonVal pj = ParseJson(raw);
                if (!pj.BoolVal("enabled", false)) continue;
                std::string pid = pj.StrVal("id", WideToUtf8(pfd.cFileName));
                std::string cmd = pj.StrVal("command");
                if (cmd.empty()) continue;
                DockItem d;
                d.kind = DockItem::Kind::App;
                d.isPlugin = true;
                d.pinned = true;
                d.id = L"plugin:" + Utf8ToWide(pid);
                d.sortKey = d.id;
                d.title = Utf8ToWide(pj.StrVal("title", pid));
                d.pluginBadge = Utf8ToWide(pj.StrVal("badge", "PL"));
                if (d.pluginBadge.size() > 3) d.pluginBadge.resize(3);
                d.launchPath = Utf8ToWide(cmd);
                d.launchArgs = Utf8ToWide(pj.StrVal("args"));
                d.hoverAnim = prevHov[d.id];
                auto cmIt = prevCurMain.find(d.sortKey);
                if (cmIt != prevCurMain.end()) d.curMain = cmIt->second;
                appItems.push_back(std::move(d));
            } while (FindNextFileW(ph, &pfd));
            FindClose(ph);
        }
    }

    // 4. Running Top-Level Windows (visible or minimized taskbar apps, merged by app)
    HWND fg = GetForegroundWindow();
    std::unordered_map<std::wstring, size_t> unpinnedBySortKey;
    struct ScanW {
        TaskbarStyler* self;
        HWND fg;
        std::vector<DockItem>* items;
        std::unordered_map<std::wstring, size_t>* pinnedByExe;
        std::unordered_map<std::wstring, size_t>* pinnedByTitle;
        std::unordered_map<std::wstring, size_t>* pinnedByPkg;
        std::unordered_map<std::wstring, size_t>* unpinnedBySortKey;
        std::unordered_map<std::wstring, float>* prevCurMain;
    } sc{this, fg, &appItems, &pinnedByExe, &pinnedByTitle, &pinnedByPkg, &unpinnedBySortKey, &prevCurMain};

    EnumWindows([](HWND h, LPARAM lp) -> BOOL {
        auto* ctx = reinterpret_cast<ScanW*>(lp);
        if (!IsWindowVisible(h)) return TRUE;

        DWORD cloaked = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(h, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) && cloaked != 0)
            return TRUE;

        LONG_PTR ex = GetWindowLongPtrW(h, GWL_EXSTYLE);
        if (ex & WS_EX_TOOLWINDOW) {
            if (!(ex & WS_EX_APPWINDOW)) return TRUE;
        } else {
            if (GetWindow(h, GW_OWNER) != nullptr && !(ex & WS_EX_APPWINDOW)) return TRUE;
        }

        wchar_t cls[128] = {};
        GetClassNameW(h, cls, 128);
        if (_wcsicmp(cls, L"Progman") == 0 || _wcsicmp(cls, L"WorkerW") == 0 ||
            _wcsicmp(cls, L"Shell_TrayWnd") == 0 || _wcsicmp(cls, L"Shell_SecondaryTrayWnd") == 0 ||
            _wcsicmp(cls, L"FluidicIslandStageWnd") == 0 || _wcsicmp(cls, L"FluidicWallDockWnd") == 0 ||
            _wcsicmp(cls, L"FluidicWallPreviewWnd") == 0 || _wcsicmp(cls, L"FluidicWallQuickWnd") == 0 ||
            _wcsicmp(cls, L"FluidicWallDesktopHostWnd") == 0 || _wcsicmp(cls, L"FluidicWallTaskbarStyleWnd") == 0 ||
            _wcsicmp(cls, L"Windows.UI.Core.CoreWindow") == 0) {
            return TRUE;
        }

        wchar_t title[128] = {};
        int tlen = GetWindowTextW(h, title, 128);
        if (tlen == 0 || _wcsicmp(title, L"TranslucentTB") == 0) return TRUE;

        DWORD pid = 0;
        GetWindowThreadProcessId(h, &pid);
        std::wstring exePath;
        HANDLE hp = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
        if (hp) {
            wchar_t ep[MAX_PATH] = {};
            DWORD sz = MAX_PATH;
            if (QueryFullProcessImageNameW(hp, 0, ep, &sz)) exePath = ep;
            CloseHandle(hp);
        }
        std::wstring base = ExeBaseLower(exePath);
        if (base == L"translucenttb.exe" || base == L"searchhost.exe" || base == L"startmenuexperiencehost.exe" ||
            base == L"shellexperiencehost.exe" || base == L"textinputhost.exe" || base == L"widgets.exe") {
            return TRUE;
        }

        bool isFg = (h == ctx->fg);
        auto addWinToItem = [&](DockItem& target) {
            for (const auto& existing : target.windows) {
                if (existing.hwnd == h) return;
            }
            target.windows.push_back({h, title, isFg});
            target.running = true;
            if (!target.hwnd || isFg) target.hwnd = h;
            if (isFg) target.active = true;
            if (!target.icon && !ctx->self->ownedBitmaps_.count(target.id)) {
                target.icon = ctx->self->ExtractIconForWindow(h, exePath);
            }
        };

        size_t matchedIdx = SIZE_MAX;
        if (!base.empty()) {
            auto itExe = ctx->pinnedByExe->find(base);
            if (itExe != ctx->pinnedByExe->end()) matchedIdx = itExe->second;
        }
        if (matchedIdx == SIZE_MAX) {
            auto itTitle = ctx->pinnedByTitle->find(LowerStr(title));
            if (itTitle != ctx->pinnedByTitle->end()) matchedIdx = itTitle->second;
        }
        if (matchedIdx == SIZE_MAX && !exePath.empty()) {
            std::wstring lowExe = LowerStr(exePath);
            for (const auto& kv : *ctx->pinnedByPkg) {
                if (lowExe.find(kv.first) != std::wstring::npos) {
                    matchedIdx = kv.second;
                    break;
                }
            }
        }
        if (matchedIdx != SIZE_MAX) {
            addWinToItem((*ctx->items)[matchedIdx]);
            return TRUE;
        }

        std::wstring groupKey = (!base.empty() && base != L"applicationframehost.exe")
                              ? (L"exe:" + base)
                              : (L"uwp:" + LowerStr(title));
        auto git = ctx->unpinnedBySortKey->find(groupKey);
        if (git != ctx->unpinnedBySortKey->end()) {
            DockItem& gItem = (*ctx->items)[git->second];
            addWinToItem(gItem);
            if (isFg) gItem.title = title;
            return TRUE;
        }

        DockItem d;
        d.kind = DockItem::Kind::App;
        d.id = L"app:" + groupKey;
        d.sortKey = groupKey;
        d.title = title;
        d.launchPath = exePath;
        d.hoverAnim = 0.0f;
        addWinToItem(d);
        auto cmIt = ctx->prevCurMain->find(d.sortKey);
        if (cmIt != ctx->prevCurMain->end()) d.curMain = cmIt->second;
        (*ctx->unpinnedBySortKey)[groupKey] = ctx->items->size();
        ctx->items->push_back(std::move(d));
        return TRUE;
    }, reinterpret_cast<LPARAM>(&sc));

    // Apply persistent custom icon order & append any newly spotted apps
    for (const auto& a : appItems) {
        if (std::find(customOrder_.begin(), customOrder_.end(), a.sortKey) == customOrder_.end()) {
            customOrder_.push_back(a.sortKey);
        }
    }
    auto orderIdx = [&](const std::wstring& sk) -> size_t {
        auto it = std::find(customOrder_.begin(), customOrder_.end(), sk);
        return (it == customOrder_.end()) ? SIZE_MAX : static_cast<size_t>(it - customOrder_.begin());
    };
    std::stable_sort(appItems.begin(), appItems.end(), [&](const DockItem& a, const DockItem& b) {
        return orderIdx(a.sortKey) < orderIdx(b.sortKey);
    });

    for (auto& it : appItems) {
        if (!it.pinned && prevHov.count(it.id)) it.hoverAnim = prevHov[it.id];
    }

    // 5. Clock + Quick Status island
    if (settings_.dockShowClock) {
        DockItem d;
        d.kind = DockItem::Kind::Clock;
        d.id = L"sys:clock";
        d.sortKey = d.id;
        d.title = L"Quick Settings & Clock";
        d.hoverAnim = prevHov[d.id];
        clkItems.push_back(std::move(d));
    }

    std::vector<DockItem> newItems;
    newItems.reserve(sysItems.size() + appItems.size() + clkItems.size());
    for (auto& s : sysItems) newItems.push_back(std::move(s));
    for (auto& a : appItems) newItems.push_back(std::move(a));
    for (auto& c : clkItems) newItems.push_back(std::move(c));
    items_ = std::move(newItems);

    if (previewOpen_ && !previewAppKey_.empty()) {
        size_t matchIdx = SIZE_MAX;
        for (size_t i = 0; i < items_.size(); i++) {
            if (items_[i].kind == DockItem::Kind::App && items_[i].sortKey == previewAppKey_ &&
                items_[i].running && !items_[i].windows.empty()) {
                matchIdx = i;
                break;
            }
        }
        if (matchIdx == SIZE_MAX) {
            HidePreview();
        } else {
            const auto& curWins = items_[matchIdx].windows;
            bool changed = (curWins.size() != previewCards_.size());
            if (!changed) {
                for (size_t k = 0; k < previewCards_.size(); k++) {
                    if (previewCards_[k].targetHwnd != curWins[k].hwnd ||
                        previewCards_[k].active != curWins[k].active ||
                        previewCards_[k].title != curWins[k].title) {
                        changed = true;
                        break;
                    }
                }
            }
            if (changed) ShowPreviewForDockItem(matchIdx);
        }
    }
}

void TaskbarStyler::ComputeLayout(int monW, int monH, int& outX, int& outY, int& outW, int& outH) {
    bool vertical = (settings_.dockPosition == 2 || settings_.dockPosition == 3);
    float icoBase = (settings_.dockIconSize == 0) ? 28.0f : ((settings_.dockIconSize == 2) ? 42.0f : 34.0f);
    float barThick = icoBase + 18.0f;
    float bandDip = std::max(92.0f, barThick + 44.0f);
    int bandPx = static_cast<int>(bandDip * dpi_);
    if (vertical) {
        outW = bandPx;
        outH = monH;
        outY = 0;
        outX = (settings_.dockPosition == 2) ? 0 : (monW - outW);
    } else {
        outW = monW;
        outH = bandPx;
        outX = 0;
        outY = (settings_.dockPosition == 1) ? 0 : (monH - outH);
    }
}

void TaskbarStyler::RenderDock(float animSec) {
    if (!hwnd_ || !settings_.dockEnabled || hiddenByFullscreen_) return;

    MONITORINFO mi = GetDockMonitorInfo(hwnd_);
    int monW = std::max(640L, mi.rcMonitor.right - mi.rcMonitor.left);
    int monH = std::max(480L, mi.rcMonitor.bottom - mi.rcMonitor.top);
    dpi_ = std::max(1.0f, static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f);

    int nx = 0, ny = 0, nw = 0, nh = 0;
    ComputeLayout(monW, monH, nx, ny, nw, nh);
    nx += mi.rcMonitor.left;
    ny += mi.rcMonitor.top;

    if (nw != dibW_ || nh != dibH_) {
        rt_.Reset();
        brush_.Reset();
        iconBmps_.clear();
        wicBmp_.Reset();
        if (dib_) { DeleteObject(dib_); dib_ = nullptr; }
        if (!memDc_) memDc_ = CreateCompatibleDC(nullptr);

        BITMAPINFO bi{};
        bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bi.bmiHeader.biWidth = nw;
        bi.bmiHeader.biHeight = -nh;
        bi.bmiHeader.biPlanes = 1;
        bi.bmiHeader.biBitCount = 32;
        bi.bmiHeader.biCompression = BI_RGB;
        dib_ = CreateDIBSection(memDc_, &bi, DIB_RGB_COLORS, &dibBits_, nullptr, 0);
        if (!dib_ || !dibBits_) return;
        SelectObject(memDc_, dib_);
        dibW_ = nw; dibH_ = nh;

        if (FAILED(wic_->CreateBitmap(static_cast<UINT>(nw), static_cast<UINT>(nh),
                                      GUID_WICPixelFormat32bppPBGRA, WICBitmapCacheOnLoad, wicBmp_.Put())))
            return;
        D2D1_RENDER_TARGET_PROPERTIES props = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_SOFTWARE,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_PREMULTIPLIED),
            96.0f * dpi_, 96.0f * dpi_);
        if (FAILED(d2d_->CreateWicBitmapRenderTarget(wicBmp_.Get(), props, rt_.Put())))
            return;
        rt_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), brush_.Put());
    }

    if (nx != winX_ || ny != winY_ || nw != winW_ || nh != winH_) {
        winX_ = nx; winY_ = ny; winW_ = nw; winH_ = nh;
        posSyncNeeded_ = true;
    }

    if (!rt_ || !wicBmp_ || !dibBits_) return;

    float dipW = static_cast<float>(nw) / dpi_;
    float dipH = static_cast<float>(nh) / dpi_;
    bool vertical = (settings_.dockPosition == 2 || settings_.dockPosition == 3);
    float icoBase = (settings_.dockIconSize == 0) ? 28.0f : ((settings_.dockIconSize == 2) ? 42.0f : 34.0f);
    float slot = icoBase + 16.0f;
    float barThick = icoBase + 18.0f;
    float edgePad = (settings_.dockShape == 3) ? 0.0f : 8.0f;
    float rad = (settings_.dockShape == 3) ? 0.0f
              : ((settings_.dockCorners == 0) ? 3.0f : ((settings_.dockCorners == 1) ? 12.0f : barThick * 0.5f));
    float opMul = (settings_.taskbarOpacity == 0) ? 0.54f : ((settings_.taskbarOpacity == 2) ? 1.15f : 0.88f);

    auto nowTp = std::chrono::steady_clock::now();
    float dt = (lastRenderTime_.time_since_epoch().count() != 0)
             ? std::clamp(std::chrono::duration<float>(nowTp - lastRenderTime_).count(), 0.001f, 0.04f)
             : 0.016f;
    lastRenderTime_ = nowTp;

    // Honor Windows "Animation effects" / reduced-motion preference (cached 2.5s to avoid per-frame SPI call)
    static BOOL sAnimOn = TRUE;
    static std::chrono::steady_clock::time_point sLastAnimCheck{};
    if (sLastAnimCheck.time_since_epoch().count() == 0 ||
        nowTp - sLastAnimCheck >= std::chrono::milliseconds(2500)) {
        sLastAnimCheck = nowTp;
        SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &sAnimOn, 0);
    }
    BOOL animOn = sAnimOn;
    if (!animOn) animSec = 0.0f;

    // Update hover animations cleanly (frame-rate independent)
    float hovK = animOn ? (1.0f - std::exp(-dt * 18.0f)) : 1.0f;
    float gTgt = ghostPeek_ ? 1.0f : 0.0f;
    float gK = animOn ? (1.0f - std::exp(-dt * 24.0f)) : 1.0f;
    ghostBlend_ += (gTgt - ghostBlend_) * gK;
    if (std::fabs(ghostBlend_ - gTgt) < 0.01f) ghostBlend_ = gTgt;

    peekHovered_ = mouseInside_ && !ghostPeek_ && (peekRect_.right > peekRect_.left) && PtInRectF(peekRect_, mousePt_.x, mousePt_.y);
    float pTgt = peekHovered_ ? 1.0f : 0.0f;
    peekHoverAnim_ += (pTgt - peekHoverAnim_) * hovK;
    if (std::fabs(peekHoverAnim_ - pTgt) < 0.01f) peekHoverAnim_ = pTgt;

    statusSubHover_ = 0;
    if (mouseInside_ && !ghostPeek_ && !peekHovered_) {
        if (wifiRect_.right > wifiRect_.left && PtInRectF(wifiRect_, mousePt_.x, mousePt_.y)) statusSubHover_ = 1;
        else if (volRect_.right > volRect_.left && PtInRectF(volRect_, mousePt_.x, mousePt_.y)) statusSubHover_ = 2;
        else if (batRect_.right > batRect_.left && PtInRectF(batRect_, mousePt_.x, mousePt_.y)) statusSubHover_ = 3;
        else if (clockTextRect_.right > clockTextRect_.left && PtInRectF(clockTextRect_, mousePt_.x, mousePt_.y)) statusSubHover_ = 4;
        else if (trayChevronRect_.right > trayChevronRect_.left && PtInRectF(trayChevronRect_, mousePt_.x, mousePt_.y)) statusSubHover_ = 5;
    }

    hoveredIdx_ = -1;
    for (int i = 0; i < static_cast<int>(items_.size()); i++) {
        bool hov = mouseInside_ && !ghostPeek_ && PtInRectF(items_[i].hitRect, mousePt_.x, mousePt_.y);
        if (items_[i].kind == DockItem::Kind::Clock && peekHovered_) hov = false;
        if (hov) hoveredIdx_ = i;
        float tgt = hov ? 1.0f : 0.0f;
        items_[i].hoverAnim += (tgt - items_[i].hoverAnim) * hovK;
        if (std::fabs(items_[i].hoverAnim - tgt) < 0.01f) items_[i].hoverAnim = tgt;
    }

    // Partition items into [sysLeft (Start/Search)], [apps], [clock]
    static thread_local std::vector<size_t> sysIdx, appIdx, clkIdx;
    sysIdx.clear(); appIdx.clear(); clkIdx.clear();
    for (size_t i = 0; i < items_.size(); i++) {
        if (items_[i].kind == DockItem::Kind::Start || items_[i].kind == DockItem::Kind::Search) sysIdx.push_back(i);
        else if (items_[i].kind == DockItem::Kind::Clock) clkIdx.push_back(i);
        else appIdx.push_back(i);
    }

    PollSystemStatus(false);
    LoadUserThemeJson();
    float clockSpan = vertical ? (clkIdx.empty() ? 0.0f : 72.0f)
                               : (clkIdx.empty() ? 0.0f : (hasBat_ ? 256.0f : 220.0f));
    if (vertical || clkIdx.empty()) {
        peekRect_ = {};
        clockTextRect_ = {};
    }
    if (clkIdx.empty()) {
        wifiRect_ = {};
        volRect_ = {};
        batRect_ = {};
    }
    float sysSpan = static_cast<float>(sysIdx.size()) * slot;
    float appSpan = static_cast<float>(appIdx.size()) * slot;
    float gapGroup = (settings_.dockShape == 1) ? 14.0f : 10.0f;

    rt_->BeginDraw();
    rt_->Clear(D2D1::ColorF(0, 0, 0, 0));

    islandRects_.clear();
    float barMain = vertical ? dipH : dipW;

    auto assignLinear = [&](const std::vector<size_t>& group, float startPos, float crossCenterVal, bool isVert) {
        for (size_t k = 0; k < group.size(); k++) {
            float pos = startPos + static_cast<float>(k) * slot;
            auto& it = items_[group[k]];
            if (isVert) it.hitRect = {crossCenterVal - barThick * 0.5f, pos, crossCenterVal + barThick * 0.5f, pos + slot};
            else        it.hitRect = {pos, crossCenterVal - barThick * 0.5f, pos + slot, crossCenterVal + barThick * 0.5f};
            it.targetMain = pos + slot * 0.5f;
            if (it.curMain < 0.0f) it.curMain = it.targetMain;
        }
    };

    float crossCenter = vertical
        ? ((settings_.dockPosition == 2) ? (edgePad + barThick * 0.5f) : (dipW - edgePad - barThick * 0.5f))
        : ((settings_.dockPosition == 1) ? (edgePad + barThick * 0.5f) : (dipH - edgePad - barThick * 0.5f));

    auto makeBarRect = [&](float mainA, float mainB) -> D2D1_RECT_F {
        if (vertical) return {crossCenter - barThick * 0.5f, mainA, crossCenter + barThick * 0.5f, mainB};
        return {mainA, crossCenter - barThick * 0.5f, mainB, crossCenter + barThick * 0.5f};
    };

    std::array<float, 6> rawSpec{};
    float rawBeat = 0.0f;
    SyncMediaCoverState();
    {
        std::lock_guard<std::mutex> lk(specMu_);
        rawSpec = spectrum_;
        rawBeat = beatEnergy_;
    }
    float atkK = animOn ? (1.0f - std::exp(-dt * 28.0f)) : 1.0f;
    float relK = animOn ? (1.0f - std::exp(-dt * 8.5f)) : 1.0f;
    for (int b = 0; b < 6; b++) {
        float k = (rawSpec[b] > uiSpectrum_[b]) ? atkK : relK;
        uiSpectrum_[b] += (rawSpec[b] - uiSpectrum_[b]) * k;
    }
    float beatK = animOn ? ((rawBeat > uiBeat_) ? (1.0f - std::exp(-dt * 32.0f)) : (1.0f - std::exp(-dt * 9.0f))) : 1.0f;
    uiBeat_ += (rawBeat - uiBeat_) * beatK;

    const TaskbarStyleInfo styleInfo = GetStyleInfo(settings_.taskbarStyle);
    float wantSong = ((settings_.taskbarStyle == 11 || settings_.taskbarStyle == 12) && cachedMediaPlaying_ && hasSongPalette_) ? 1.0f : 0.0f;
    float specEnergy = 0.0f;
    for (float b : uiSpectrum_) specEnergy = std::max(specEnergy, b);
    float wantAudio = (styleInfo.liquidGlass && specEnergy > 0.015f) ? 1.0f : 0.0f;
    float songK = animOn ? (1.0f - std::exp(-dt * ((wantSong > songBlend_) ? 5.0f : 3.2f))) : 1.0f;
    float audioK = animOn ? (1.0f - std::exp(-dt * ((wantAudio > audioBlend_) ? 9.5f : 3.6f))) : 1.0f;
    float scrK = animOn ? (1.0f - std::exp(-dt * ((screenTargetBlend_ > screenBlend_) ? 4.5f : 5.5f))) : 1.0f;
    songBlend_ += (wantSong - songBlend_) * songK;
    if (std::fabs(songBlend_ - wantSong) < 0.008f) songBlend_ = wantSong;
    audioBlend_ += (wantAudio - audioBlend_) * audioK;
    if (std::fabs(audioBlend_ - wantAudio) < 0.008f) audioBlend_ = wantAudio;
    screenBlend_ += (screenTargetBlend_ - screenBlend_) * scrK;
    if (std::fabs(screenBlend_ - screenTargetBlend_) < 0.008f) screenBlend_ = screenTargetBlend_;
    screenColorDirty_ = false;
    D2D1_COLOR_F liveAccA = LerpColorF(adaptiveAccent_, songPrimary_, songBlend_);
    D2D1_COLOR_F liveAccB = LerpColorF(adaptiveSecondary_, songSecondary_, songBlend_);

    // Blend toward screen/video frame colors when dockFollowVideo is active (not fullscreen)
    if (screenPalEnabled_ && screenBlend_ > 0.001f) {
        liveAccA = LerpColorF(liveAccA, screenPalA_, screenBlend_);
        liveAccB = LerpColorF(liveAccB, screenPalB_, screenBlend_);
    }

    const float* liveSpec = (styleInfo.liquidGlass && audioBlend_ > 0.005f) ? uiSpectrum_.data() : nullptr;
    bool effGlow = settings_.taskbarGlow;
    if (userTheme_.enabled) {
        if (userTheme_.hasA) liveAccA = userTheme_.accentA;
        if (userTheme_.hasB) liveAccB = userTheme_.accentB;
        if (userTheme_.opacityMul > 0.0f) opMul = userTheme_.opacityMul;
        if (userTheme_.radius >= 0.0f && settings_.dockShape != 3) rad = userTheme_.radius;
        if (userTheme_.glowOverride >= 0) effGlow = (userTheme_.glowOverride != 0);
    }
    PublishWaveSyncShared(liveAccA, liveAccB, cachedMediaPlaying_, styleInfo.liquidGlass);

    if (settings_.dockShape == 1) {
        // Split Dynamic Islands: up to 3 discrete floating pills carved out of one continuous wave span!
        float midCenter = barMain * 0.5f;
        float appStart = (settings_.dockAlign == 1) ? (24.0f + (sysSpan > 0 ? sysSpan + 30.0f : 0.0f)) : (midCenter - appSpan * 0.5f);
        D2D1_RECT_F appPill = makeBarRect(appStart - 8.0f, appStart + appSpan + 8.0f);

        bool hasSysPill = !sysIdx.empty();
        D2D1_RECT_F sysPill{};
        float sx0 = 0.0f;
        if (hasSysPill) {
            sx0 = (settings_.dockShape == 1 && settings_.dockAlign == 2) ? 16.0f
                : (appPill.left - gapGroup - sysSpan - 14.0f);
            if (vertical) sx0 = std::max(10.0f, appPill.top - gapGroup - sysSpan - 14.0f);
            if (sx0 < 12.0f) sx0 = 12.0f;
            sysPill = makeBarRect(sx0, sx0 + sysSpan + 14.0f);
        }

        bool hasClkPill = !clkIdx.empty();
        D2D1_RECT_F clkPill{};
        if (hasClkPill) {
            float cx0 = (settings_.dockAlign == 2) ? (barMain - clockSpan - 24.0f)
                      : (vertical ? (appPill.bottom + gapGroup) : (appPill.right + gapGroup));
            if (cx0 + clockSpan + 12.0f > barMain - 12.0f) cx0 = barMain - clockSpan - 24.0f;
            clkPill = makeBarRect(cx0, cx0 + clockSpan + 12.0f);
        }

        bool hasSpan = false;
        D2D1_RECT_F unionSpan{};
        auto includeSpan = [&](const D2D1_RECT_F& r) {
            if (!hasSpan) {
                unionSpan = r;
                hasSpan = true;
            } else {
                unionSpan.left = std::min(unionSpan.left, r.left);
                unionSpan.top = std::min(unionSpan.top, r.top);
                unionSpan.right = std::max(unionSpan.right, r.right);
                unionSpan.bottom = std::max(unionSpan.bottom, r.bottom);
            }
        };
        if (!appIdx.empty()) includeSpan(appPill);
        if (hasSysPill) includeSpan(sysPill);
        if (hasClkPill) includeSpan(clkPill);
        const D2D1_RECT_F* spanPtr = hasSpan ? &unionSpan : nullptr;

        if (!appIdx.empty()) {
            DrawShapeContainer(rt_.Get(), d2d_.Get(), brush_.Get(), appPill, settings_.taskbarStyle, settings_.dockShape,
                               rad, opMul, effGlow, animSec, liveAccA, liveAccB, liveSpec, uiBeat_, audioBlend_, spanPtr);
            islandRects_.push_back(appPill);
            assignLinear(appIdx, appStart, crossCenter, vertical);
        }

        if (hasSysPill) {
            DrawShapeContainer(rt_.Get(), d2d_.Get(), brush_.Get(), sysPill, settings_.taskbarStyle, settings_.dockShape,
                               rad, opMul, effGlow, animSec, liveAccA, liveAccB, liveSpec, uiBeat_, audioBlend_, spanPtr);
            islandRects_.push_back(sysPill);
            assignLinear(sysIdx, sx0 + 7.0f, crossCenter, vertical);
        }

        if (hasClkPill) {
            DrawShapeContainer(rt_.Get(), d2d_.Get(), brush_.Get(), clkPill, settings_.taskbarStyle, settings_.dockShape,
                               rad, opMul, effGlow, animSec, liveAccA, liveAccB, liveSpec, uiBeat_, audioBlend_, spanPtr);
            islandRects_.push_back(clkPill);
            items_[clkIdx[0]].hitRect = clkPill;
        }
    } else if (settings_.dockShape == 3) {
        // Full Edge-to-Edge Bar
        D2D1_RECT_F fullBar = makeBarRect(0.0f, barMain);
        DrawShapeContainer(rt_.Get(), d2d_.Get(), brush_.Get(), fullBar, settings_.taskbarStyle, settings_.dockShape,
                           0.0f, opMul, effGlow, animSec, liveAccA, liveAccB, liveSpec, uiBeat_, audioBlend_);
        islandRects_.push_back(fullBar);

        if (!clkIdx.empty()) {
            D2D1_RECT_F clkRect = makeBarRect(barMain - clockSpan - 8.0f, barMain - 4.0f);
            items_[clkIdx[0]].hitRect = clkRect;
        }
        float leftGroupW = sysSpan + (sysSpan > 0 && appSpan > 0 ? 8.0f : 0.0f) + appSpan;
        float startP = (settings_.dockAlign == 1) ? 10.0f
                     : std::max(10.0f, (barMain - leftGroupW) * 0.5f);
        if (settings_.dockAlign == 2) {
            assignLinear(sysIdx, 10.0f, crossCenter, vertical);
            assignLinear(appIdx, std::max(18.0f + sysSpan, (barMain - appSpan) * 0.5f), crossCenter, vertical);
        } else {
            assignLinear(sysIdx, startP, crossCenter, vertical);
            assignLinear(appIdx, startP + sysSpan + (sysSpan > 0 ? 8.0f : 0.0f), crossCenter, vertical);
        }
    } else {
        // Unified Capsule / macOS Dock / Cyber Chamfer / Pure Icons Only
        float totalSpan = 16.0f + sysSpan + appSpan + clockSpan +
                          ((!sysIdx.empty() && !appIdx.empty()) ? 8.0f : 0.0f) +
                          ((!clkIdx.empty() && (!sysIdx.empty() || !appIdx.empty())) ? 10.0f : 0.0f);
        totalSpan = std::min(totalSpan, barMain - 24.0f);
        float startP = (settings_.dockAlign == 1) ? 14.0f : (barMain - totalSpan) * 0.5f;
        D2D1_RECT_F bar = makeBarRect(startP, startP + totalSpan);
        DrawShapeContainer(rt_.Get(), d2d_.Get(), brush_.Get(), bar, settings_.taskbarStyle, settings_.dockShape,
                           rad, opMul, effGlow, animSec, liveAccA, liveAccB, liveSpec, uiBeat_, audioBlend_);
        islandRects_.push_back(bar);

        float cur = startP + 8.0f;
        assignLinear(sysIdx, cur, crossCenter, vertical);
        if (!sysIdx.empty()) cur += sysSpan + 8.0f;
        assignLinear(appIdx, cur, crossCenter, vertical);
        if (!appIdx.empty()) cur += appSpan + 10.0f;
        if (!clkIdx.empty()) items_[clkIdx[0]].hitRect = makeBarRect(cur, cur + clockSpan);
    }

    // --- Update Smooth Main-Axis Slide Positions ---
    for (size_t idx : sysIdx) items_[idx].curMain = items_[idx].targetMain;
    for (size_t idx : clkIdx) items_[idx].curMain = (vertical ? (items_[idx].hitRect.top + items_[idx].hitRect.bottom) : (items_[idx].hitRect.left + items_[idx].hitRect.right)) * 0.5f;

    int draggedItemIdx = -1;
    if (!appIdx.empty()) {
        dragMinMain_ = items_[appIdx.front()].targetMain;
        dragMaxMain_ = items_[appIdx.back()].targetMain;
        for (size_t idx : appIdx) {
            auto& it = items_[idx];
            if (isDragging_ && !dragSortKey_.empty() && it.sortKey == dragSortKey_) {
                draggedItemIdx = static_cast<int>(idx);
                it.curMain = std::clamp(dragCurMain_ - dragGrabOffset_, dragMinMain_, dragMaxMain_);
            } else if (it.curMain < 0.0f) {
                it.curMain = it.targetMain;
            } else {
                float slideK = animOn ? (1.0f - std::exp(-dt * 24.0f)) : 1.0f;
                it.curMain += (it.targetMain - it.curMain) * slideK;
                if (std::fabs(it.curMain - it.targetMain) < 0.35f) it.curMain = it.targetMain;
            }
        }
    }

    // --- Draw Dividers inside single containers ---
    if (settings_.dockShape != 1 && settings_.dockShape != 4) {
        if (!sysIdx.empty() && !appIdx.empty()) {
            const auto& lastSys = items_[sysIdx.back()].hitRect;
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.14f));
            if (vertical) rt_->DrawLine({crossCenter - 12, lastSys.bottom + 4}, {crossCenter + 12, lastSys.bottom + 4}, brush_.Get(), 1.0f);
            else          rt_->DrawLine({lastSys.right + 4, crossCenter - 12}, {lastSys.right + 4, crossCenter + 12}, brush_.Get(), 1.0f);
        }
        if (!clkIdx.empty() && !appIdx.empty()) {
            const auto& lastApp = items_[appIdx.back()].hitRect;
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.14f));
            if (vertical) rt_->DrawLine({crossCenter - 12, lastApp.bottom + 5}, {crossCenter + 12, lastApp.bottom + 5}, brush_.Get(), 1.0f);
            else          rt_->DrawLine({lastApp.right + 5, crossCenter - 12}, {lastApp.right + 5, crossCenter + 12}, brush_.Get(), 1.0f);
        }
    }

    // --- Draw All Items with Hover & Drag Slide Physics ---
    D2D1_COLOR_F cyan = D2D1::ColorF(0.22f, 0.78f, 0.98f, 1.0f);
    D2D1_COLOR_F mint = D2D1::ColorF(0.20f, 0.92f, 0.64f, 1.0f);

    auto drawOneItem = [&](size_t i, bool isDraggedPass) {
        const auto& it = items_[i];
        float icx = vertical ? ((it.hitRect.left + it.hitRect.right) * 0.5f) : (it.curMain >= 0.0f ? it.curMain : (it.hitRect.left + it.hitRect.right) * 0.5f);
        float icy = vertical ? (it.curMain >= 0.0f ? it.curMain : (it.hitRect.top + it.hitRect.bottom) * 0.5f) : ((it.hitRect.top + it.hitRect.bottom) * 0.5f);

        if (it.kind == DockItem::Kind::Clock) {
            SYSTEMTIME st{};
            GetLocalTime(&st);
            int hr12 = st.wHour % 12;
            if (hr12 == 0) hr12 = 12;
            wchar_t tBuf[32], dBuf[32];

            if (statusSubHover_ == 0 && it.hoverAnim > 0.05f) {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.08f * it.hoverAnim));
                rt_->FillRoundedRectangle(D2D1::RoundedRect({it.hitRect.left + 3, it.hitRect.top + 3, it.hitRect.right - 3, it.hitRect.bottom - 3}, 8.0f, 8.0f), brush_.Get());
            }

            if (vertical) {
                swprintf_s(tBuf, L"%02d:%02d", st.wHour, st.wMinute);
                if (hasBat_) swprintf_s(dBuf, L"%d%%", batPct_);
                else swprintf_s(dBuf, L"%02d/%02d", st.wDay, st.wMonth);

                clockTextRect_ = it.hitRect;
                float topY = it.hitRect.top + 5.0f;
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.96f));
                if (fmtClock_) rt_->DrawTextW(tBuf, static_cast<UINT32>(wcslen(tBuf)), fmtClock_.Get(),
                                              {it.hitRect.left, topY, it.hitRect.right, topY + 18.0f}, brush_.Get());

                DrawStatusIcons(it.hitRect.left + 2.0f, icy + 3.0f, true, it.hoverAnim > 0.1f);

                D2D1_COLOR_F bTxtCol = (hasBat_ && batCharging_) ? mint : D2D1::ColorF(1, 1, 1, 0.70f);
                brush_->SetColor(bTxtCol);
                if (fmtSmall_) rt_->DrawTextW(dBuf, static_cast<UINT32>(wcslen(dBuf)), fmtSmall_.Get(),
                                              {it.hitRect.left, it.hitRect.bottom - 20.0f, it.hitRect.right, it.hitRect.bottom - 4.0f}, brush_.Get());
            } else {
                swprintf_s(tBuf, L"%d:%02d %s", hr12, st.wMinute, (st.wHour >= 12) ? L"PM" : L"AM");
                swprintf_s(dBuf, L"%02d-%02d-%04d", st.wDay, st.wMonth, st.wYear);

                float statusLeft = it.hitRect.left + 26.0f;
                DrawStatusIcons(statusLeft, icy, false, it.hoverAnim > 0.1f);

                float divX = statusLeft + (hasBat_ ? 112.0f : 74.0f);
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.16f));
                rt_->DrawLine({divX, icy - 10.0f}, {divX, icy + 10.0f}, brush_.Get(), 1.0f);

                float peekW = 22.0f;
                float clkLeft = divX + 4.0f;
                float clkRight = it.hitRect.right - peekW - 6.0f;
                peekRect_ = {clkRight + 2.0f, icy - 13.0f, it.hitRect.right - 4.0f, icy + 13.0f};
                clockTextRect_ = {clkLeft - 1.0f, icy - 13.0f, clkRight - 1.0f, icy + 13.0f};

                if (statusSubHover_ == 4 && clockTextRect_.right > clockTextRect_.left) {
                    brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.12f));
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(clockTextRect_, 6.0f, 6.0f), brush_.Get());
                }

                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.96f));
                if (fmtClock_) rt_->DrawTextW(tBuf, static_cast<UINT32>(wcslen(tBuf)), fmtClock_.Get(),
                                              {clkLeft, icy - 14.0f, clkRight, icy + 2.0f}, brush_.Get());
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.58f));
                if (fmtSmall_) rt_->DrawTextW(dBuf, static_cast<UINT32>(wcslen(dBuf)), fmtSmall_.Get(),
                                              {clkLeft, icy + 1.0f, clkRight, icy + 15.0f}, brush_.Get());

                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.12f));
                rt_->DrawLine({peekRect_.left - 1.0f, icy - 9.0f}, {peekRect_.left - 1.0f, icy + 9.0f}, brush_.Get(), 1.0f);

                if (peekHoverAnim_ > 0.04f) {
                    brush_->SetColor(D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.22f * peekHoverAnim_));
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(peekRect_, 7.0f, 7.0f), brush_.Get());
                }
                float pcx = (peekRect_.left + peekRect_.right) * 0.5f;
                float pcy = icy;
                float gAl = 0.55f + 0.42f * peekHoverAnim_;
                brush_->SetColor(D2D1::ColorF(cyan.r, cyan.g, cyan.b, gAl));
                rt_->FillRoundedRectangle(D2D1::RoundedRect({pcx - 0.5f, pcy - 0.5f, pcx + 5.2f, pcy + 4.8f}, 1.5f, 1.5f), brush_.Get());
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.72f + 0.26f * peekHoverAnim_));
                rt_->DrawRoundedRectangle(D2D1::RoundedRect({pcx - 5.2f, pcy - 4.8f, pcx + 0.8f, pcy + 0.6f}, 1.5f, 1.5f), brush_.Get(), 1.25f);
            }
            return;
        }

        float zoom = 1.0f;
        float lift = 0.0f;
        if (isDraggedPass) {
            zoom = 1.18f;
            lift = 5.0f;
        } else if ((settings_.dockHoverFx == 0 || settings_.dockShape == 2) && mouseInside_ && !isDragging_) {
            float dist = vertical ? std::fabs(mousePt_.y - icy) : std::fabs(mousePt_.x - icx);
            float wave = std::max(0.0f, 1.0f - dist / (slot * 2.1f));
            zoom = 1.0f + wave * wave * 0.42f;
            lift = wave * wave * 7.0f;
        } else if (settings_.dockHoverFx == 1 && !isDragging_) {
            zoom = 1.0f + it.hoverAnim * 0.14f;
            lift = it.hoverAnim * 6.0f;
        } else if ((settings_.dockHoverFx == 2 || settings_.dockHoverFx == 3) && !isDragging_) {
            zoom = 1.0f + it.hoverAnim * 0.10f;
            lift = it.hoverAnim * 2.0f;
        }

        float drawCx = icx;
        float drawCy = icy;
        if (vertical) drawCx += (settings_.dockPosition == 2) ? lift : -lift;
        else          drawCy += (settings_.dockPosition == 1) ? lift : -lift;

        float sz = icoBase * zoom * 0.5f;
        D2D1_RECT_F iconR{drawCx - sz, drawCy - sz, drawCx + sz, drawCy + sz};

        if (isDraggedPass) {
            D2D1_RECT_F dragHalo{iconR.left - 6, iconR.top - 6, iconR.right + 6, iconR.bottom + 6};
            brush_->SetColor(D2D1::ColorF(0, 0, 0, 0.36f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect({dragHalo.left + 1, dragHalo.top + 4, dragHalo.right + 1, dragHalo.bottom + 4}, 11.0f, 11.0f), brush_.Get());
            brush_->SetColor(D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.24f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(dragHalo, 11.0f, 11.0f), brush_.Get());
            brush_->SetColor(D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.85f));
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(dragHalo, 11.0f, 11.0f), brush_.Get(), 1.5f);
        } else if (it.active || it.running || it.hoverAnim > 0.05f) {
            D2D1_RECT_F bgPill{iconR.left - 5, iconR.top - 5, iconR.right + 5, iconR.bottom + 5};
            if (it.active) {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.24f));
                rt_->FillRoundedRectangle(D2D1::RoundedRect(bgPill, 9.0f, 9.0f), brush_.Get());
                brush_->SetColor(D2D1::ColorF(mint.r, mint.g, mint.b, 0.72f));
                rt_->DrawRoundedRectangle(D2D1::RoundedRect(bgPill, 9.0f, 9.0f), brush_.Get(), 1.25f);
            } else if (it.running) {
                brush_->SetColor(D2D1::ColorF(0.02f, 0.03f, 0.06f, 0.28f + 0.12f * it.hoverAnim));
                rt_->FillRoundedRectangle(D2D1::RoundedRect(bgPill, 9.0f, 9.0f), brush_.Get());
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.20f + 0.22f * it.hoverAnim));
                rt_->DrawRoundedRectangle(D2D1::RoundedRect(bgPill, 9.0f, 9.0f), brush_.Get(), 1.0f);
            } else {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.18f * it.hoverAnim));
                rt_->FillRoundedRectangle(D2D1::RoundedRect(bgPill, 9.0f, 9.0f), brush_.Get());
            }
            if (settings_.dockHoverFx == 2 && it.hoverAnim > 0.05f) {
                brush_->SetColor(D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.85f * it.hoverAnim));
                rt_->DrawRoundedRectangle(D2D1::RoundedRect(bgPill, 9.0f, 9.0f), brush_.Get(), 1.4f);
            }
        }

        if (it.kind == DockItem::Kind::App && it.windows.size() >= 2) {
            D2D1_RECT_F stackTab{drawCx - sz * 0.42f, iconR.top - 4.5f, drawCx + sz * 0.42f, iconR.top - 1.5f};
            if (vertical) {
                stackTab = (settings_.dockPosition == 2)
                         ? D2D1_RECT_F{iconR.right + 1.5f, drawCy - sz * 0.42f, iconR.right + 4.5f, drawCy + sz * 0.42f}
                         : D2D1_RECT_F{iconR.left - 4.5f, drawCy - sz * 0.42f, iconR.left - 1.5f, drawCy + sz * 0.42f};
            }
            brush_->SetColor(D2D1::ColorF(1, 1, 1, it.active ? 0.46f : 0.28f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(stackTab, 1.5f, 1.5f), brush_.Get());
        }

        if (it.kind == DockItem::Kind::Start) {
            float g = sz * 0.10f;
            float q = sz * 0.55f;
            brush_->SetColor(D2D1::ColorF(0.24f, 0.78f, 0.98f, 0.96f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect({drawCx - q, drawCy - q, drawCx - g, drawCy - g}, 2.0f, 2.0f), brush_.Get());
            rt_->FillRoundedRectangle(D2D1::RoundedRect({drawCx + g, drawCy - q, drawCx + q, drawCy - g}, 2.0f, 2.0f), brush_.Get());
            brush_->SetColor(D2D1::ColorF(0.40f, 0.62f, 0.98f, 0.96f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect({drawCx - q, drawCy + g, drawCx - g, drawCy + q}, 2.0f, 2.0f), brush_.Get());
            rt_->FillRoundedRectangle(D2D1::RoundedRect({drawCx + g, drawCy + g, drawCx + q, drawCy + q}, 2.0f, 2.0f), brush_.Get());
        } else if (it.kind == DockItem::Kind::Search) {
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.90f));
            rt_->DrawEllipse(D2D1::Ellipse({drawCx - 2, drawCy - 2}, sz * 0.42f, sz * 0.42f), brush_.Get(), 1.8f);
            rt_->DrawLine({drawCx + sz * 0.16f, drawCy + sz * 0.16f}, {drawCx + sz * 0.52f, drawCy + sz * 0.52f}, brush_.Get(), 2.0f);
        } else if (it.isPlugin) {
            brush_->SetColor(D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.24f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(iconR, 8.0f, 8.0f), brush_.Get());
            brush_->SetColor(cyan);
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(iconR, 8.0f, 8.0f), brush_.Get(), 1.25f);
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.96f));
            if (fmtClock_) rt_->DrawTextW(it.pluginBadge.c_str(), static_cast<UINT32>(it.pluginBadge.size()),
                                          fmtClock_.Get(), iconR, brush_.Get());
        } else if (ID2D1Bitmap* bmp = BitmapForIcon(it.id, it.icon)) {
            rt_->DrawBitmap(bmp, iconR, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        }

        if (it.running) {
            auto drawPillIndicator = [&](D2D1_RECT_F r, D2D1_COLOR_F fgCol) {
                float radInd = std::min(r.right - r.left, r.bottom - r.top) * 0.5f;
                brush_->SetColor(D2D1::ColorF(0.01f, 0.02f, 0.04f, 0.78f));
                rt_->FillRoundedRectangle(D2D1::RoundedRect({r.left - 1.5f, r.top - 1.2f, r.right + 1.5f, r.bottom + 1.2f}, radInd + 1.2f, radInd + 1.2f), brush_.Get());
                brush_->SetColor(fgCol);
                rt_->FillRoundedRectangle(D2D1::RoundedRect(r, radInd, radInd), brush_.Get());
            };
            D2D1_COLOR_F activeInd = D2D1::ColorF(0.32f, 0.98f, 0.74f, 1.0f);
            D2D1_COLOR_F openInd = D2D1::ColorF(0.96f, 0.98f, 1.0f, 0.96f);

            int winCnt = static_cast<int>(it.windows.size());
            if (winCnt >= 2) {
                int nDots = std::min(3, winCnt);
                int activeSlot = -1;
                for (int d = 0; d < nDots; d++) {
                    if (it.windows[d].active) { activeSlot = d; break; }
                }
                if (activeSlot < 0 && it.active) activeSlot = nDots - 1;
                float step = 8.5f;
                float startOff = -0.5f * static_cast<float>(nDots - 1) * step;
                for (int d = 0; d < nDots; d++) {
                    bool isActDot = (d == activeSlot);
                    float half = isActDot ? 4.2f : 2.5f;
                    float thick = isActDot ? 1.8f : 1.6f;
                    float off = startOff + static_cast<float>(d) * step;
                    if (vertical) {
                        float ix = (settings_.dockPosition == 2) ? (it.hitRect.left + 4.0f) : (it.hitRect.right - 4.0f);
                        drawPillIndicator({ix - thick, icy + off - half, ix + thick, icy + off + half}, isActDot ? activeInd : openInd);
                    } else {
                        float iy = (settings_.dockPosition == 1) ? (it.hitRect.top + 4.0f) : (it.hitRect.bottom - 4.0f);
                        drawPillIndicator({icx + off - half, iy - thick, icx + off + half, iy + thick}, isActDot ? activeInd : openInd);
                    }
                }
            } else {
                float indLen = it.active ? 9.0f : 5.5f;
                float thick = it.active ? 1.8f : 1.6f;
                D2D1_COLOR_F col = it.active ? activeInd : openInd;
                if (vertical) {
                    float ix = (settings_.dockPosition == 2) ? (it.hitRect.left + 4.0f) : (it.hitRect.right - 4.0f);
                    drawPillIndicator({ix - thick, icy - indLen, ix + thick, icy + indLen}, col);
                } else {
                    float iy = (settings_.dockPosition == 1) ? (it.hitRect.top + 4.0f) : (it.hitRect.bottom - 4.0f);
                    drawPillIndicator({icx - indLen, iy - thick, icx + indLen, iy + thick}, col);
                }
            }
        }
    };

    for (size_t i = 0; i < items_.size(); i++) {
        if (static_cast<int>(i) == draggedItemIdx) continue;
        drawOneItem(i, false);
    }
    if (draggedItemIdx >= 0 && draggedItemIdx < static_cast<int>(items_.size())) {
        drawOneItem(static_cast<size_t>(draggedItemIdx), true);
    }

    // --- Floating Hover Tooltip Pill (hidden for apps showing live thumbnail preview) ---
    bool suppressForPreview = previewOpen_ && !peekHovered_ && hoveredIdx_ >= 0 &&
                              hoveredIdx_ < static_cast<int>(items_.size()) &&
                              items_[hoveredIdx_].kind == DockItem::Kind::App &&
                              items_[hoveredIdx_].sortKey == previewAppKey_;
    if (((hoveredIdx_ >= 0 && hoveredIdx_ < static_cast<int>(items_.size())) || peekHovered_) && !vertical && fmtTip_ && !ghostPeek_ && !suppressForPreview) {
        D2D1_RECT_F tipHit = peekHovered_ ? peekRect_ : items_[hoveredIdx_].hitRect;
        std::wstring tipTxt;
        if (peekHovered_) {
            tipTxt = L"Peek Behind (Alt+`) · Right-click: Flip";
        } else if (items_[hoveredIdx_].kind == DockItem::Kind::Clock) {
            if (statusSubHover_ == 1 && wifiRect_.right > wifiRect_.left) {
                tipHit = wifiRect_;
                tipTxt = BuildWifiTooltip();
            } else if (statusSubHover_ == 2 && volRect_.right > volRect_.left) {
                tipHit = volRect_;
                tipTxt = BuildVolumeTooltip();
            } else if (statusSubHover_ == 3 && batRect_.right > batRect_.left) {
                tipHit = batRect_;
                tipTxt = BuildBatteryTooltip();
            } else if (statusSubHover_ == 5 && trayChevronRect_.right > trayChevronRect_.left) {
                tipHit = trayChevronRect_;
                tipTxt = L"System Tray Apps & Hidden Icons";
                tipHit = clockTextRect_;
                tipTxt = BuildClockTooltip();
            } else {
                tipTxt = BuildStatusTooltip();
            }
        } else {
            tipTxt = items_[hoveredIdx_].title;
        }
        if (!tipTxt.empty()) {
            float maxTw = (peekHovered_ || items_[hoveredIdx_].kind == DockItem::Kind::Clock) ? 400.0f : 240.0f;
            float tw = std::clamp(static_cast<float>(tipTxt.size()) * 6.5f + 26.0f, 84.0f, maxTw);
            float hcx = std::clamp((tipHit.left + tipHit.right) * 0.5f, tw * 0.5f + 8.0f, dipW - tw * 0.5f - 8.0f);
            float ty = (settings_.dockPosition == 1)
                     ? std::min(dipH - 26.0f, edgePad + barThick + 6.0f)
                     : std::max(2.0f, crossCenter - barThick * 0.5f - 30.0f);
            D2D1_RECT_F tipR{hcx - tw * 0.5f, ty, hcx + tw * 0.5f, ty + 24.0f};
            brush_->SetColor(D2D1::ColorF(0.05f, 0.07f, 0.11f, 0.94f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(tipR, 7.0f, 7.0f), brush_.Get());
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.16f));
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(tipR, 7.0f, 7.0f), brush_.Get(), 1.0f);
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.96f));
            rt_->DrawTextW(tipTxt.c_str(), static_cast<UINT32>(tipTxt.size()), fmtTip_.Get(), tipR, brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
        }
    }

    rt_->EndDraw();

    ComPtr<IWICBitmapLock> lock;
    WICRect wr{0, 0, nw, nh};
    if (SUCCEEDED(wicBmp_->Lock(&wr, WICBitmapLockRead, lock.Put()))) {
        UINT bufSz = 0, stride = 0;
        BYTE* src = nullptr;
        lock->GetStride(&stride);
        lock->GetDataPointer(&bufSz, &src);
        if (src) {
            UINT rowBytes = static_cast<UINT>(nw * 4);
            BYTE* dst = static_cast<BYTE*>(dibBits_);
            if (stride == rowBytes) {
                memcpy(dst, src, static_cast<size_t>(rowBytes) * static_cast<size_t>(nh));
            } else {
                for (int y = 0; y < nh; y++) memcpy(dst + y * rowBytes, src + y * stride, rowBytes);
            }
        }
    }

    POINT ptDst{winX_, winY_};
    POINT ptSrc{0, 0};
    SIZE sz{nw, nh};
    BYTE constAlpha = static_cast<BYTE>(std::clamp(std::lround(255.0f * (1.0f - 0.86f * ghostBlend_)), 35L, 255L));
    BLENDFUNCTION bf{AC_SRC_OVER, 0, constAlpha, AC_SRC_ALPHA};
    UpdateLayeredWindow(hwnd_, nullptr, &ptDst, &sz, memDc_, &ptSrc, 0, &bf, ULW_ALPHA);
    if (posSyncNeeded_) {
        posSyncNeeded_ = false;
        SetWindowPos(hwnd_, HWND_TOPMOST, winX_, winY_, winW_, winH_,
                     SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    }

    if (items_.size() != lastUiaItemCount_ || lastUiaSync_.time_since_epoch().count() == 0 ||
        std::chrono::duration_cast<std::chrono::milliseconds>(nowTp - lastUiaSync_).count() >= 250) {
        lastUiaSync_ = nowTp;
        lastUiaItemCount_ = items_.size();
        std::vector<fluidic_uia::ElementDesc> uiaItems;
    uiaItems.reserve(items_.size() + 1);
    int nextUiaId = 1;
    for (size_t i = 0; i < items_.size(); i++) {
        const auto& it = items_[i];
        if (it.hitRect.right <= it.hitRect.left || it.hitRect.bottom <= it.hitRect.top) continue;
        fluidic_uia::ElementDesc d;
        d.runtimeId = nextUiaId++;
        if (it.kind == DockItem::Kind::Start) {
            d.name = L"Start";
            d.automationId = L"DockStart";
        } else if (it.kind == DockItem::Kind::Search) {
            d.name = L"Search";
            d.automationId = L"DockSearch";
        } else if (it.kind == DockItem::Kind::Clock) {
            d.name = L"System Status and Clock";
            d.automationId = L"DockStatusClock";
        } else {
            d.name = it.title.empty() ? L"Dock Item" : it.title;
            d.automationId = it.sortKey.empty() ? L"DockApp" : it.sortKey;
        }
        d.controlType = UIA_ButtonControlTypeId;
        d.rect.left = static_cast<double>(winX_) + static_cast<double>(it.hitRect.left * dpi_);
        d.rect.top = static_cast<double>(winY_) + static_cast<double>(it.hitRect.top * dpi_);
        d.rect.width = static_cast<double>((it.hitRect.right - it.hitRect.left) * dpi_);
        d.rect.height = static_cast<double>((it.hitRect.bottom - it.hitRect.top) * dpi_);
        d.invocable = true;
        d.tagA = 0;
        d.tagB = static_cast<int>(i);
        d.centerDipX = (it.hitRect.left + it.hitRect.right) * 0.5f;
        d.centerDipY = (it.hitRect.top + it.hitRect.bottom) * 0.5f;
        uiaItems.push_back(std::move(d));
    }
    if (peekRect_.right > peekRect_.left && peekRect_.bottom > peekRect_.top) {
        fluidic_uia::ElementDesc pd;
        pd.runtimeId = nextUiaId++;
        pd.name = L"Ghost Peek";
        pd.automationId = L"DockGhostPeek";
        pd.controlType = UIA_ButtonControlTypeId;
        pd.rect.left = static_cast<double>(winX_) + static_cast<double>(peekRect_.left * dpi_);
        pd.rect.top = static_cast<double>(winY_) + static_cast<double>(peekRect_.top * dpi_);
        pd.rect.width = static_cast<double>((peekRect_.right - peekRect_.left) * dpi_);
        pd.rect.height = static_cast<double>((peekRect_.bottom - peekRect_.top) * dpi_);
        pd.invocable = true;
        pd.tagA = 1;
        pd.centerDipX = (peekRect_.left + peekRect_.right) * 0.5f;
        pd.centerDipY = (peekRect_.top + peekRect_.bottom) * 0.5f;
        uiaItems.push_back(std::move(pd));
    }
    UiaRect uiaRoot{};
    if (!islandRects_.empty()) {
        D2D1_RECT_F u = islandRects_[0];
        for (size_t k = 1; k < islandRects_.size(); k++) {
            u.left = std::min(u.left, islandRects_[k].left);
            u.top = std::min(u.top, islandRects_[k].top);
            u.right = std::max(u.right, islandRects_[k].right);
            u.bottom = std::max(u.bottom, islandRects_[k].bottom);
        }
        uiaRoot.left = static_cast<double>(winX_) + static_cast<double>(u.left * dpi_);
        uiaRoot.top = static_cast<double>(winY_) + static_cast<double>(u.top * dpi_);
        uiaRoot.width = static_cast<double>((u.right - u.left) * dpi_);
        uiaRoot.height = static_cast<double>((u.bottom - u.top) * dpi_);
    }
    uia_.UpdateSnapshot(uiaRoot, std::move(uiaItems));
    }
}

void TaskbarStyler::OnDockClick(int x, int y, bool rightClick) {
    float fx = static_cast<float>(x);
    float fy = static_cast<float>(y);
    for (size_t i = 0; i < items_.size(); i++) {
        const auto& it = items_[i];
        if (!PtInRectF(it.hitRect, fx, fy)) continue;

        if (it.kind == DockItem::Kind::Start) {
            HidePreview();
            if (!rightClick) SendWinCombo(0);
            else SendWinCombo('X');
            return;
        }
        if (it.kind == DockItem::Kind::Search) {
            HidePreview();
            if (!rightClick) SendWinCombo('S');
            return;
        }
        if (it.kind == DockItem::Kind::Clock) {
            HidePreview();
            if (!rightClick) {
                if (trayChevronRect_.right > trayChevronRect_.left && PtInRectF(trayChevronRect_, fx, fy)) {
                    ShowTrayAppsMenu(trayChevronRect_.left, trayChevronRect_.top);
                    return;
                }
                MONITORINFO mi = GetDockMonitorInfo(hwnd_);

                D2D1_RECT_F aDip = it.hitRect;
                QuickPage initPage = QuickPage::Main;
                if (wifiRect_.right > wifiRect_.left && PtInRectF(wifiRect_, fx, fy)) {
                    aDip = wifiRect_;
                    initPage = QuickPage::Wifi;
                } else if (volRect_.right > volRect_.left && PtInRectF(volRect_, fx, fy)) {
                    aDip = volRect_;
                    initPage = QuickPage::Audio;
                } else if (batRect_.right > batRect_.left && PtInRectF(batRect_, fx, fy)) {
                    aDip = batRect_;
                }

                QuickLaunchAnchor anc{};
                anc.anchorScreenPx = {
                    winX_ + static_cast<LONG>(std::lround(aDip.left * dpi_)),
                    winY_ + static_cast<LONG>(std::lround(aDip.top * dpi_)),
                    winX_ + static_cast<LONG>(std::lround(aDip.right * dpi_)),
                    winY_ + static_cast<LONG>(std::lround(aDip.bottom * dpi_))
                };
                anc.monitorPx = mi.rcMonitor;
                anc.dockPosition = settings_.dockPosition;
                anc.dpi = dpi_;
                anc.accentA = (settings_.taskbarStyle == 12 && cachedMediaPlaying_ && hasSongPalette_)
                            ? LerpColorF(adaptiveAccent_, songPrimary_, songBlend_)
                            : adaptiveAccent_;
                anc.accentB = (settings_.taskbarStyle == 12 && cachedMediaPlaying_ && hasSongPalette_)
                            ? LerpColorF(adaptiveSecondary_, songSecondary_, songBlend_)
                            : adaptiveSecondary_;
                if (screenPalEnabled_ && screenBlend_ > 0.05f) {
                    anc.accentA = LerpColorF(anc.accentA, screenPalA_, screenBlend_);
                    anc.accentB = LerpColorF(anc.accentB, screenPalB_, screenBlend_);
                }
                anc.styleIdx = settings_.taskbarStyle;

                QuickMediaState qm{};
                qm.playing = cachedMediaPlaying_;
                qm.title = cachedMediaTitle_;
                qm.artist = cachedMediaArtist_;
                qm.artBytes = cachedMediaArt_;
                quickPanel_.OpenOrToggle(anc, initPage, &qm);
            } else {
                HMENU m = CreatePopupMenu();
                bool hitWifi = (wifiRect_.right > wifiRect_.left && PtInRectF(wifiRect_, fx, fy));
                bool hitVol = (volRect_.right > volRect_.left && PtInRectF(volRect_, fx, fy));
                bool hitBat = (batRect_.right > batRect_.left && PtInRectF(batRect_, fx, fy));

                if (hitWifi) {
                    AppendMenuW(m, MF_STRING, CMD_DOCK_NET, L"Network and Internet settings");
                } else if (hitVol) {
                    AppendMenuW(m, MF_STRING, CMD_DOCK_MUTE, (volMuted_ ? L"Unmute volume" : L"Mute volume"));
                    AppendMenuW(m, MF_STRING, CMD_DOCK_VOL_MIXER, L"Open volume mixer");
                    AppendMenuW(m, MF_STRING, CMD_DOCK_QUICK, L"Sound settings");
                } else if (hitBat) {
                    AppendMenuW(m, MF_STRING, CMD_DOCK_POWER, L"Power and battery settings");
                } else {
                    AppendMenuW(m, MF_STRING, CMD_DOCK_DATETIME, L"Adjust date and time");
                    AppendMenuW(m, MF_STRING, CMD_DOCK_CUSTOMIZE, L"Taskbar settings");
                }

                POINT pt{};
                GetCursorPos(&pt);
                SetForegroundWindow(hwnd_);
                UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
                DestroyMenu(m);

                if (cmd == CMD_DOCK_MUTE) ToggleSystemMute();
                else if (cmd == CMD_DOCK_VOL_MIXER) ShellExecuteW(hwnd_, L"open", L"ms-settings:apps-volume", nullptr, nullptr, SW_SHOWNORMAL);
                else if (cmd == CMD_DOCK_QUICK) ShellExecuteW(hwnd_, L"open", L"ms-settings:sound", nullptr, nullptr, SW_SHOWNORMAL);
                else if (cmd == CMD_DOCK_NET) ShellExecuteW(hwnd_, L"open", L"ms-settings:network", nullptr, nullptr, SW_SHOWNORMAL);
                else if (cmd == CMD_DOCK_POWER) ShellExecuteW(hwnd_, L"open", L"ms-settings:powersleep", nullptr, nullptr, SW_SHOWNORMAL);
                else if (cmd == CMD_DOCK_DATETIME) ShellExecuteW(hwnd_, L"open", L"ms-settings:dateandtime", nullptr, nullptr, SW_SHOWNORMAL);
                else if (cmd == CMD_DOCK_CUSTOMIZE && onOpenFluidicWall_) onOpenFluidicWall_();
            }
            return;
        }
        if (it.kind == DockItem::Kind::App) {
            auto launchDockItem = [&](const DockItem& item) {
                AllowSetForegroundWindow(ASFW_ANY);
                HWND beforeFg = GetForegroundWindow();
                if (item.launchPath.rfind(L"shell:AppsFolder\\", 0) == 0) {
                    std::wstring aumid = item.launchPath.substr(17);
                    ComPtr<IApplicationActivationManager> aam;
                    if (SUCCEEDED(CoCreateInstance(CLSID_ApplicationActivationManager, nullptr, CLSCTX_LOCAL_SERVER, IID_PPV_ARGS(aam.Put()))) && aam) {
                        CoAllowSetForegroundWindow(aam.Get(), nullptr);
                        DWORD pid = 0;
                        if (SUCCEEDED(aam->ActivateApplication(aumid.c_str(), nullptr, AO_NONE, &pid))) {
                            if (pid) AllowSetForegroundWindow(pid);
                            SettleLaunchFocusAsync(pid, item.title, beforeFg);
                            return;
                        }
                    }
                    ShellExecuteW(hwnd_, L"open", L"explorer.exe", item.launchPath.c_str(), nullptr, SW_SHOWNORMAL);
                    SettleLaunchFocusAsync(0, item.title, beforeFg);
                } else if (!item.launchPath.empty()) {
                    ShellExecuteW(hwnd_, L"open", item.launchPath.c_str(),
                                  item.launchArgs.empty() ? nullptr : item.launchArgs.c_str(), nullptr, SW_SHOWNORMAL);
                    SettleLaunchFocusAsync(0, item.title, beforeFg);
                }
            };
            if (!rightClick) {
                if (it.windows.size() >= 2) {
                    size_t nextIdx = 0;
                    for (size_t k = 0; k < it.windows.size(); k++) {
                        if (IsOwnedOrSelfFg(it.windows[k].hwnd)) {
                            nextIdx = (k + 1) % it.windows.size();
                            break;
                        }
                    }
                    HWND target = it.windows[nextIdx].hwnd;
                    ForceForegroundWindow(target);
                    lastItemScan_ = std::chrono::steady_clock::time_point{};
                } else if (it.hwnd && IsWindow(it.hwnd)) {
                    if (IsOwnedOrSelfFg(it.hwnd) && !IsIconic(it.hwnd)) {
                        ShowWindow(it.hwnd, SW_MINIMIZE);
                    } else {
                        ForceForegroundWindow(it.hwnd);
                    }
                    HidePreview();
                } else {
                    HidePreview();
                    launchDockItem(it);
                    lastItemScan_ = std::chrono::steady_clock::time_point{};
                }
            } else {
                HidePreview();
                std::vector<JumpListItem> jumpItems = it.isPlugin ? std::vector<JumpListItem>{}
                                                                  : CollectAppJumpList(it.launchPath, it.title);
                HMENU m = CreatePopupMenu();
                if (!jumpItems.empty()) {
                    AppendMenuW(m, MF_STRING | MF_GRAYED, 0, L"Recent");
                    for (size_t ji = 0; ji < jumpItems.size(); ji++) {
                        AppendMenuW(m, MF_STRING, CMD_DOCK_JUMPLIST_BASE + static_cast<UINT>(ji), jumpItems[ji].label.c_str());
                    }
                    AppendMenuW(m, MF_SEPARATOR, 0, nullptr);
                }
                std::wstring appName = it.title.empty() ? L"Application" : it.title;
                if (appName.size() > 32) {
                    appName.resize(31);
                    appName.push_back(L'\u2026');
                }
                if (!it.launchPath.empty()) AppendMenuW(m, MF_STRING, CMD_DOCK_NEW, appName.c_str());

                bool canUnpin = (it.pinned && !it.isPlugin);
                bool canPin = (!it.pinned && !it.launchPath.empty());
                if (canUnpin) AppendMenuW(m, MF_STRING, CMD_DOCK_PIN, L"Unpin from dock");
                else if (canPin) AppendMenuW(m, MF_STRING, CMD_DOCK_PIN, L"Pin to dock");

                if (it.windows.size() >= 2) {
                    AppendMenuW(m, MF_STRING, CMD_DOCK_CLOSE_ALL, L"Close all windows");
                } else if (it.hwnd && IsWindow(it.hwnd)) {
                    AppendMenuW(m, MF_STRING, CMD_DOCK_CLOSE, L"Close window");
                }

                POINT pt{};
                GetCursorPos(&pt);
                SetForegroundWindow(hwnd_);
                UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
                DestroyMenu(m);

                if (cmd >= CMD_DOCK_JUMPLIST_BASE && cmd < CMD_DOCK_JUMPLIST_BASE + jumpItems.size()) {
                    size_t ji = cmd - CMD_DOCK_JUMPLIST_BASE;
                    AllowSetForegroundWindow(ASFW_ANY);
                    HWND bfg = GetForegroundWindow();
                    ShellExecuteW(hwnd_, L"open", jumpItems[ji].targetPath.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                    SettleLaunchFocusAsync(0, it.title, bfg);
                } else if (cmd == CMD_DOCK_NEW && !it.launchPath.empty()) {
                    launchDockItem(it);
                } else if (cmd == CMD_DOCK_PIN) {
                    auto updatePinFile = [&](bool doPin) {
                        std::wstring pinTxt = GetWallDataDir() + L"\\dock_pins.txt";
                        std::vector<std::string> lines;
                        {
                            std::ifstream in(WideToUtf8(pinTxt), std::ios::binary);
                            std::string l;
                            std::string skLow = WideToUtf8(LowerStr(it.sortKey));
                            while (std::getline(in, l)) {
                                if (!l.empty() && l.back() == '\r') l.pop_back();
                                if (l.empty()) continue;
                                std::string chk = (l[0] == '-') ? l.substr(1) : (l[0] == '+' ? l.substr(1, l.find('|') - 1) : l);
                                for (auto& ch : chk) ch = static_cast<char>(tolower(static_cast<unsigned char>(ch)));
                                if (chk != skLow) lines.push_back(l);
                            }
                        }
                        if (doPin) {
                            lines.push_back("+" + WideToUtf8(it.sortKey) + "|" + WideToUtf8(it.title) + "|" + WideToUtf8(it.launchPath));
                        } else {
                            lines.push_back("-" + WideToUtf8(it.sortKey));
                        }
                        std::ofstream out(WideToUtf8(pinTxt), std::ios::binary | std::ios::trunc);
                        for (const auto& l : lines) out << l << "\n";
                    };
                    if (canUnpin) {
                        if (!it.pinLnkPath.empty()) DeleteFileW(it.pinLnkPath.c_str());
                        updatePinFile(false);
                    } else if (canPin) {
                        if (it.launchPath.rfind(L"shell:AppsFolder\\", 0) != 0) {
                            wchar_t appData[MAX_PATH] = {};
                            if (SUCCEEDED(SHGetFolderPathW(nullptr, CSIDL_APPDATA, nullptr, 0, appData))) {
                                std::wstring pinDir = std::wstring(appData) + L"\\Microsoft\\Internet Explorer\\Quick Launch\\User Pinned\\TaskBar";
                                std::wstring name = ExeBaseLower(it.launchPath);
                                auto dot = name.rfind(L'.');
                                if (dot != std::wstring::npos) name.resize(dot);
                                if (name.empty()) name = L"App";
                                else name[0] = towupper(name[0]);
                                std::wstring lnkOut = pinDir + L"\\" + name + L".lnk";
                                ComPtr<IShellLinkW> psl;
                                if (SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(psl.Put()))) && psl) {
                                    psl->SetPath(it.launchPath.c_str());
                                    if (!it.launchArgs.empty()) psl->SetArguments(it.launchArgs.c_str());
                                    ComPtr<IPersistFile> ppf;
                                    if (SUCCEEDED(psl->QueryInterface(IID_PPV_ARGS(ppf.Put()))) && ppf) {
                                        ppf->Save(lnkOut.c_str(), TRUE);
                                    }
                                }
                            }
                        }
                        updatePinFile(true);
                    }
                    RebuildDockItems();
                    RenderDock(HiResAnimSec());
                } else if (cmd == CMD_DOCK_CLOSE && it.hwnd) {
                    PostMessageW(it.hwnd, WM_CLOSE, 0, 0);
                } else if (cmd == CMD_DOCK_CLOSE_ALL) {
                    for (const auto& w : it.windows) {
                        if (w.hwnd && IsWindow(w.hwnd)) PostMessageW(w.hwnd, WM_CLOSE, 0, 0);
                    }
                }
            }
            return;
        }
    }
    if (rightClick) {
        for (const auto& r : islandRects_) {
            if (PtInRectF(r, fx, fy)) {
                HidePreview();
                HMENU m = CreatePopupMenu();
                AppendMenuW(m, MF_STRING, CMD_DOCK_CUSTOMIZE, L"Taskbar settings");
                POINT pt{};
                GetCursorPos(&pt);
                SetForegroundWindow(hwnd_);
                UINT cmd = TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0, hwnd_, nullptr);
                DestroyMenu(m);
                if (cmd == CMD_DOCK_CUSTOMIZE && onOpenFluidicWall_) onOpenFluidicWall_();
                return;
            }
        }
    }
}

LRESULT CALLBACK TaskbarStyler::WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    TaskbarStyler* s = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        s = static_cast<TaskbarStyler*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(s));
    } else {
        s = reinterpret_cast<TaskbarStyler*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return s ? s->WndProc(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT TaskbarStyler::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_DOCK_APPBAR:
            if (wp == ABN_POSCHANGED) {
                SyncWorkAreaAppBar(settings_.dockEnabled && settings_.dockReserveSpace && !hiddenByFullscreen_);
            } else if (wp == ABN_FULLSCREENAPP && settings_.dockEnabled && !hiddenByFullscreen_) {
                SetWindowPos(hwnd, lp ? HWND_BOTTOM : HWND_TOPMOST, 0, 0, 0, 0,
                             SWP_NOACTIVATE | SWP_NOMOVE | SWP_NOSIZE);
            }
            return 0;
        case WM_GETOBJECT:
            if (static_cast<long>(lp) == static_cast<long>(UiaRootObjectId)) {
                return uia_.HandleGetObject(hwnd, wp, lp);
            }
            break;
        case WM_APP + 211: {
            fluidic_uia::ElementDesc d;
            if (uia_.FindByRuntimeId(static_cast<int>(wp), d)) {
                if (d.tagA == 1) StartGhostPeek();
                else OnDockClick(static_cast<int>(std::lround(d.centerDipX)), static_cast<int>(std::lround(d.centerDipY)), false);
            }
            return 0;
        }
        case WM_MOUSEACTIVATE:
            return MA_NOACTIVATE;
        case WM_MOUSEMOVE: {
            mousePt_ = {static_cast<float>(GET_X_LPARAM(lp)) / dpi_, static_cast<float>(GET_Y_LPARAM(lp)) / dpi_};
            if (!mouseInside_) {
                mouseInside_ = true;
                TRACKMOUSEEVENT tme{sizeof(tme), TME_LEAVE, hwnd, 0};
                TrackMouseEvent(&tme);
            }
            bool vertical = (settings_.dockPosition == 2 || settings_.dockPosition == 3);
            if (!dragSortKey_.empty()) {
                float curM = vertical ? mousePt_.y : mousePt_.x;
                dragCurMain_ = curM;
                if (!isDragging_ && std::fabs(dragCurMain_ - dragStartMain_) > 6.0f) {
                    isDragging_ = true;
                    HidePreview();
                }
                if (isDragging_) {
                    // Use unclamped pointer-tracked center for swap checks so dragging into first/last slots triggers cleanly
                    float dragCenter = dragCurMain_ - dragGrabOffset_;
                    int curIdx = -1;
                    for (int i = 0; i < static_cast<int>(items_.size()); i++) {
                        if (items_[i].kind == DockItem::Kind::App && items_[i].sortKey == dragSortKey_) {
                            curIdx = i;
                            break;
                        }
                    }
                    auto swapNeighbors = [&](int aIdx, int bIdx) {
                        auto itA = std::find(customOrder_.begin(), customOrder_.end(), items_[aIdx].sortKey);
                        auto itB = std::find(customOrder_.begin(), customOrder_.end(), items_[bIdx].sortKey);
                        if (itA != customOrder_.end() && itB != customOrder_.end()) std::iter_swap(itA, itB);
                        std::swap(items_[aIdx], items_[bIdx]);
                        std::swap(items_[aIdx].targetMain, items_[bIdx].targetMain);
                        std::swap(items_[aIdx].hitRect, items_[bIdx].hitRect);
                    };
                    while (curIdx > 0 && items_[curIdx - 1].kind == DockItem::Kind::App &&
                           dragCenter <= items_[curIdx - 1].targetMain) {
                        swapNeighbors(curIdx, curIdx - 1);
                        curIdx--;
                    }
                    while (curIdx >= 0 && curIdx + 1 < static_cast<int>(items_.size()) &&
                           items_[curIdx + 1].kind == DockItem::Kind::App &&
                           dragCenter >= items_[curIdx + 1].targetMain) {
                        swapNeighbors(curIdx, curIdx + 1);
                        curIdx++;
                    }
                }
            }
            if (isDragging_ || !NeedsFastAnimation()) {
                RenderDock(HiResAnimSec());
            }
            UpdatePreviewHover();
            return 0;
        }
        case WM_MOUSELEAVE:
            if (dragSortKey_.empty()) {
                mouseInside_ = false;
                mousePt_ = {-1000.0f, -1000.0f};
                hoveredIdx_ = -1;
                if (!NeedsFastAnimation()) {
                    RenderDock(HiResAnimSec());
                }
                UpdatePreviewHover();
            }
            return 0;
        case WM_HOTKEY:
            if (wp == HOTKEY_DOCK_PEEK) {
                ToggleGhostPeek();
                return 0;
            }
            if (wp == HOTKEY_DOCK_FLIP) {
                FlipDockTopBottom();
                return 0;
            }
            return 0;
        case WM_MBUTTONUP: {
            float fx = static_cast<float>(GET_X_LPARAM(lp)) / dpi_;
            float fy = static_cast<float>(GET_Y_LPARAM(lp)) / dpi_;
            for (const auto& r : islandRects_) {
                if (PtInRectF(r, fx, fy)) {
                    ToggleGhostPeek();
                    return 0;
                }
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            int cx = static_cast<int>(GET_X_LPARAM(lp) / dpi_);
            int cy = static_cast<int>(GET_Y_LPARAM(lp) / dpi_);
            bool vertical = (settings_.dockPosition == 2 || settings_.dockPosition == 3);
            float fx = static_cast<float>(cx), fy = static_cast<float>(cy);
            if (peekRect_.right > peekRect_.left && PtInRectF(peekRect_, fx, fy)) {
                return 0;
            }
            for (const auto& it : items_) {
                if (PtInRectF(it.hitRect, fx, fy)) {
                    if (it.kind == DockItem::Kind::App) {
                        dragSortKey_ = it.sortKey;
                        isDragging_ = false;
                        float curM = vertical ? fy : fx;
                        dragStartMain_ = curM;
                        dragCurMain_ = curM;
                        float slotCenter = (it.curMain >= 0.0f) ? it.curMain : (vertical ? (it.hitRect.top + it.hitRect.bottom) : (it.hitRect.left + it.hitRect.right)) * 0.5f;
                        dragGrabOffset_ = curM - slotCenter;
                        SetCapture(hwnd);
                    } else {
                        OnDockClick(cx, cy, false);
                    }
                    break;
                }
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            int cx = static_cast<int>(GET_X_LPARAM(lp) / dpi_);
            int cy = static_cast<int>(GET_Y_LPARAM(lp) / dpi_);
            // Snapshot & clear drag state BEFORE ReleaseCapture(), which synchronously fires WM_CAPTURECHANGED
            bool hadDragKey = !dragSortKey_.empty();
            bool wasDrag = isDragging_;
            dragSortKey_.clear();
            isDragging_ = false;
            if (GetCapture() == hwnd) ReleaseCapture();
            if (hadDragKey) {
                if (wasDrag) {
                    SaveDockOrder();
                    RenderDock(HiResAnimSec());
                } else {
                    OnDockClick(cx, cy, false);
                }
            } else if (peekRect_.right > peekRect_.left && PtInRectF(peekRect_, static_cast<float>(cx), static_cast<float>(cy))) {
                StartGhostPeek();
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            dragSortKey_.clear();
            isDragging_ = false;
            return 0;
        case WM_RBUTTONUP: {
            int rx = static_cast<int>(GET_X_LPARAM(lp) / dpi_);
            int ry = static_cast<int>(GET_Y_LPARAM(lp) / dpi_);
            if (peekRect_.right > peekRect_.left && PtInRectF(peekRect_, static_cast<float>(rx), static_cast<float>(ry))) {
                FlipDockTopBottom();
                return 0;
            }
            OnDockClick(rx, ry, true);
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT pt{GET_X_LPARAM(lp), GET_Y_LPARAM(lp)};
            ScreenToClient(hwnd, &pt);
            float fx = static_cast<float>(pt.x) / dpi_;
            float fy = static_cast<float>(pt.y) / dpi_;
            for (const auto& it : items_) {
                if (it.kind == DockItem::Kind::Clock && PtInRectF(it.hitRect, fx, fy)) {
                    int delta = GET_WHEEL_DELTA_WPARAM(wp);
                    AdjustSystemVolume((delta > 0) ? 0.04f : -0.04f);
                    return 0;
                }
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
