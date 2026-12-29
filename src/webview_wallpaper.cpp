#include "webview_wallpaper.hpp"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunknown-pragmas"
#include "../third_party/webview2/WebView2.h"
#pragma clang diagnostic pop
#include <cstdio>
#include <atomic>

namespace {

typedef HRESULT(STDAPICALLTYPE* CreateEnvOptionsInternalFn)(
    bool checkEdge, UINT32 runtimeType, PCWSTR userDataFolder,
    IUnknown* options, ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* handler);

typedef HRESULT(STDAPICALLTYPE* CreateEnvWithOptionsFn)(
    PCWSTR browserExecutableFolder, PCWSTR userDataFolder,
    ICoreWebView2EnvironmentOptions* environmentOptions,
    ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler* handler);

std::wstring FindEdgeWebViewRuntimeDll() {
    static const wchar_t* kRegPath = L"SOFTWARE\\WOW6432Node\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}";
    static const wchar_t* kRegPath64 = L"SOFTWARE\\Microsoft\\EdgeUpdate\\Clients\\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}";
    for (HKEY root : {HKEY_LOCAL_MACHINE, HKEY_CURRENT_USER}) {
        for (const wchar_t* sub : {kRegPath, kRegPath64}) {
            wchar_t loc[MAX_PATH]{}, pv[64]{};
            DWORD cbl = sizeof(loc), cbp = sizeof(pv);
            if (RegGetValueW(root, sub, L"location", RRF_RT_REG_SZ, nullptr, loc, &cbl) == ERROR_SUCCESS &&
                RegGetValueW(root, sub, L"pv", RRF_RT_REG_SZ, nullptr, pv, &cbp) == ERROR_SUCCESS) {
                std::wstring dll = std::wstring(loc) + L"\\" + pv + L"\\EBWebView\\x64\\EmbeddedBrowserWebView.dll";
                if (GetFileAttributesW(dll.c_str()) != INVALID_FILE_ATTRIBUTES) return dll;
            }
        }
    }
    return {};
}

std::wstring ToFileOrHttpUrl(const std::wstring& s) {
    if (s.rfind(L"http://", 0) == 0 || s.rfind(L"https://", 0) == 0 || s.rfind(L"file://", 0) == 0)
        return s;
    std::wstring abs = s;
    wchar_t full[MAX_PATH * 2]{};
    if (GetFullPathNameW(s.c_str(), MAX_PATH * 2, full, nullptr) > 0) abs = full;
    std::wstring url = L"file:///";
    for (wchar_t c : abs) {
        if (c == L'\\') url += L'/';
        else if (c == L' ') url += L"%20";
        else url += c;
    }
    return url;
}

} // namespace

struct WebWallpaperHost::Impl {
    HWND hostHwnd = nullptr;
    HMODULE mod = nullptr;
    bool usingLoader = false;
    bool envPending = false;
    bool alive = true;
    int width = 1920;
    int height = 1080;
    std::wstring url;
    bool paused = false;

    ComPtr<ICoreWebView2Environment> env;
    ComPtr<ICoreWebView2Controller> ctrl;
    ComPtr<ICoreWebView2> wv;

    void ApplyBoundsAndVis() {
        if (!ctrl) return;
        RECT r{0, 0, std::max(1, width), std::max(1, height)};
        ctrl->put_Bounds(r);
        ctrl->put_IsVisible(paused ? FALSE : TRUE);
    }

    void NavigateUrl() {
        if (wv && !url.empty()) {
            wv->Navigate(url.c_str());
        }
    }
};

namespace {

struct EnvHandler final : public ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler {
    std::atomic<LONG> refs{1};
    std::weak_ptr<WebWallpaperHost::Impl> impl;
    explicit EnvHandler(std::weak_ptr<WebWallpaperHost::Impl> i) : impl(std::move(i)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (riid == IID_IUnknown || riid == IID_ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler) {
            *ppv = this; AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --refs;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT res, ICoreWebView2Environment* env) override;
};

struct CtrlHandler final : public ICoreWebView2CreateCoreWebView2ControllerCompletedHandler {
    std::atomic<LONG> refs{1};
    std::weak_ptr<WebWallpaperHost::Impl> impl;
    explicit CtrlHandler(std::weak_ptr<WebWallpaperHost::Impl> i) : impl(std::move(i)) {}
    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (riid == IID_IUnknown || riid == IID_ICoreWebView2CreateCoreWebView2ControllerCompletedHandler) {
            *ppv = this; AddRef(); return S_OK;
        }
        *ppv = nullptr; return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return ++refs; }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = --refs;
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE Invoke(HRESULT res, ICoreWebView2Controller* ctrl) override {
        auto sp = impl.lock();
        if (!sp || !sp->alive || FAILED(res) || !ctrl) return S_OK;
        sp->ctrl = ctrl;
        ctrl->AddRef();
        ICoreWebView2* w = nullptr;
        if (SUCCEEDED(ctrl->get_CoreWebView2(&w)) && w) {
            sp->wv = w;
            w->AddRef();
            ICoreWebView2Settings* st = nullptr;
            if (SUCCEEDED(w->get_Settings(&st)) && st) {
                st->put_AreDefaultContextMenusEnabled(FALSE);
                st->put_AreDevToolsEnabled(FALSE);
                st->put_IsStatusBarEnabled(FALSE);
                st->put_IsZoomControlEnabled(FALSE);
                st->Release();
            }
            w->Release();
        }
        sp->ApplyBoundsAndVis();
        sp->NavigateUrl();
        return S_OK;
    }
};

HRESULT STDMETHODCALLTYPE EnvHandler::Invoke(HRESULT res, ICoreWebView2Environment* env) {
    auto sp = impl.lock();
    if (!sp || !sp->alive) return S_OK;
    sp->envPending = false;
    if (FAILED(res) || !env || !IsWindow(sp->hostHwnd)) return S_OK;
    sp->env = env;
    env->AddRef();
    auto* ch = new CtrlHandler(impl);
    env->CreateCoreWebView2Controller(sp->hostHwnd, ch);
    ch->Release();
    return S_OK;
}

} // namespace

WebWallpaperHost::WebWallpaperHost() = default;
WebWallpaperHost::~WebWallpaperHost() { Shutdown(); }

bool WebWallpaperHost::LoadSource(HWND hostHwnd, const std::wstring& pathOrUrl, int width, int height) {
    if (!hostHwnd || pathOrUrl.empty()) return false;
    std::wstring url = ToFileOrHttpUrl(pathOrUrl);
    if (!impl_) {
        impl_ = std::make_shared<Impl>();
        impl_->hostHwnd = hostHwnd;
        impl_->width = std::max(1, width);
        impl_->height = std::max(1, height);
        impl_->url = url;
        impl_->paused = paused_;

        std::wstring userData = GetWallDataDir() + L"\\WebView2Data";
        CreateDirectoryW(userData.c_str(), nullptr);

        wchar_t exeDir[MAX_PATH]{};
        GetModuleFileNameW(nullptr, exeDir, MAX_PATH);
        std::wstring ed(exeDir);
        auto sl = ed.find_last_of(L"\\/");
        std::wstring loaderPath = (sl != std::wstring::npos) ? (ed.substr(0, sl + 1) + L"WebView2Loader.dll") : L"WebView2Loader.dll";
        HMODULE ldr = LoadLibraryW(loaderPath.c_str());
        if (ldr) {
            auto fn = reinterpret_cast<CreateEnvWithOptionsFn>(GetProcAddress(ldr, "CreateCoreWebView2EnvironmentWithOptions"));
            if (fn) {
                impl_->mod = ldr;
                impl_->usingLoader = true;
                impl_->envPending = true;
                auto* eh = new EnvHandler(std::weak_ptr<Impl>(impl_));
                HRESULT hr = fn(nullptr, userData.c_str(), nullptr, eh);
                eh->Release();
                if (SUCCEEDED(hr)) {
                    active_ = true;
                    return true;
                }
            }
            FreeLibrary(ldr);
        }

        std::wstring rtDll = FindEdgeWebViewRuntimeDll();
        if (rtDll.empty()) {
            impl_.reset();
            return false;
        }
        HMODULE eb = LoadLibraryW(rtDll.c_str());
        if (!eb) {
            impl_.reset();
            return false;
        }
        auto fnInt = reinterpret_cast<CreateEnvOptionsInternalFn>(GetProcAddress(eb, "CreateWebViewEnvironmentWithOptionsInternal"));
        if (!fnInt) {
            FreeLibrary(eb);
            impl_.reset();
            return false;
        }
        impl_->mod = eb;
        impl_->envPending = true;
        auto* eh = new EnvHandler(std::weak_ptr<Impl>(impl_));
        HRESULT hr = fnInt(true, 0, userData.c_str(), nullptr, eh);
        eh->Release();
        if (FAILED(hr)) {
            Shutdown();
            return false;
        }
        active_ = true;
        return true;
    }

    impl_->width = std::max(1, width);
    impl_->height = std::max(1, height);
    impl_->url = url;
    impl_->paused = paused_;
    impl_->ApplyBoundsAndVis();
    impl_->NavigateUrl();
    active_ = true;
    return true;
}

void WebWallpaperHost::Resize(int width, int height) {
    if (!impl_) return;
    impl_->width = std::max(1, width);
    impl_->height = std::max(1, height);
    impl_->ApplyBoundsAndVis();
}

void WebWallpaperHost::SetPaused(bool paused) {
    paused_ = paused;
    if (!impl_) return;
    impl_->paused = paused;
    impl_->ApplyBoundsAndVis();
    if (impl_->wv) {
        impl_->wv->ExecuteScript(
            paused ? L"if(window.fluidicPause)window.fluidicPause(true);" : L"if(window.fluidicPause)window.fluidicPause(false);",
            nullptr);
    }
}

void WebWallpaperHost::PostTelemetry(float beat, float bass, float mid, float high,
                                     D2D1_COLOR_F accentA, D2D1_COLOR_F accentB,
                                     float cursorX01, float cursorY01) {
    if (!active_ || paused_ || !impl_ || !impl_->wv) return;
    auto now = std::chrono::steady_clock::now();
    if (now - lastTelemetry_ < std::chrono::milliseconds(32)) return;
    lastTelemetry_ = now;

    auto toHex = [](D2D1_COLOR_F c) {
        int r = std::clamp(static_cast<int>(c.r * 255.0f), 0, 255);
        int g = std::clamp(static_cast<int>(c.g * 255.0f), 0, 255);
        int b = std::clamp(static_cast<int>(c.b * 255.0f), 0, 255);
        wchar_t buf[16]{};
        swprintf_s(buf, L"#%02X%02X%02X", r, g, b);
        return std::wstring(buf);
    };
    wchar_t js[512]{};
    swprintf_s(js,
               L"window.fluidicState={beat:%.3f,bass:%.3f,mid:%.3f,high:%.3f,mx:%.3f,my:%.3f,accentA:'%s',accentB:'%s'};"
               L"if(window.fluidicOnAudio)window.fluidicOnAudio(window.fluidicState);"
               L"if(window.livelyAudioListener)window.livelyAudioListener([%.3f,%.3f,%.3f,%.3f]);",
               beat, bass, mid, high, cursorX01, cursorY01, toHex(accentA).c_str(), toHex(accentB).c_str(),
               bass, mid, high, beat);
    impl_->wv->ExecuteScript(js, nullptr);
}

void WebWallpaperHost::Shutdown() {
    active_ = false;
    if (!impl_) return;
    impl_->alive = false;
    if (impl_->ctrl) {
        impl_->ctrl->Close();
        impl_->ctrl.Reset();
    }
    impl_->wv.Reset();
    impl_->env.Reset();
    if (impl_->mod) {
        FreeLibrary(impl_->mod);
        impl_->mod = nullptr;
    }
    impl_.reset();
}
