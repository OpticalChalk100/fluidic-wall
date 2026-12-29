#include "gallery.hpp"
#include "video_shader_renderer.hpp"
#include "taskbar_styler.hpp"
#include <commdlg.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <windowsx.h>
#include <cmath>
#include <cstdio>

#ifndef DWMWA_USE_IMMERSIVE_DARK_MODE
#define DWMWA_USE_IMMERSIVE_DARK_MODE 20
#endif
#ifndef DWMWA_SYSTEMBACKDROP_TYPE
#define DWMWA_SYSTEMBACKDROP_TYPE 38
#endif
#ifndef EM_SETCUEBANNER
#define EM_SETCUEBANNER 0x1501
#endif

namespace {
constexpr UINT WM_THUMB_READY = WM_APP + 10;
constexpr UINT WM_DOWNLOAD_DONE = WM_APP + 11;
constexpr UINT WM_CATALOG_READY = WM_APP + 12;
constexpr UINT WM_DOWNLOAD_PROG = WM_APP + 13;
constexpr UINT_PTR TIMER_GALLERY_ANIM = 77;
constexpr int ID_SEARCH_EDIT = 5001;
constexpr float SIDEBAR_W = 224.0f;
constexpr float TOPBAR_H = 66.0f;
constexpr float QUICKBAR_H = 38.0f;
constexpr float FOOTER_H = 54.0f;
constexpr size_t MAX_THUMB_CACHE = 48;
}

GalleryWindow::GalleryWindow(WallpaperStore& store, ApplyLocalCb onApply, SettingsChangedCb onSettings,
                             TogglePauseCb onTogglePause, NextShaderCb onNextShader, DeleteLocalCb onDelete)
    : store_(store), onApply_(std::move(onApply)), onSettings_(std::move(onSettings)),
      onTogglePause_(std::move(onTogglePause)), onNextShader_(std::move(onNextShader)), onDelete_(std::move(onDelete)) {
    lastAnimTick_ = std::chrono::steady_clock::now();
}

GalleryWindow::~GalleryWindow() { Close(); }

void GalleryWindow::UpdateSettingsSnapshot(const WallSettings& currentSettings, bool autoPaused, const std::wstring& autoPauseReason) {
    bool nsfwChanged = (settings_.allowNsfw != currentSettings.allowNsfw);
    settings_ = currentSettings;
    autoPaused_ = autoPaused;
    autoPauseReason_ = autoPauseReason;
    if (nsfwChanged && storeLoaded_) {
        RebuildCategories();
        RebuildFiltered();
    }
    if (hwnd_) {
        if (!animTimerOn_) { SetTimer(hwnd_, TIMER_GALLERY_ANIM, 16, nullptr); animTimerOn_ = true; }
        InvalidateRect(hwnd_, nullptr, FALSE);
    }
}

void GalleryWindow::ShowToast(const std::wstring& msg) {
    toastText_ = msg;
    toastRemaining_ = 2.8f;
    toastAlpha_ = std::max(toastAlpha_, 0.1f);
    if (hwnd_ && !animTimerOn_) {
        SetTimer(hwnd_, TIMER_GALLERY_ANIM, 16, nullptr);
        animTimerOn_ = true;
    }
}

void GalleryWindow::Open(HINSTANCE hInst, const WallSettings& currentSettings) {
    hInst_ = hInst;
    settings_ = currentSettings;
    switchMuteAnim_ = settings_.muteAudio ? 0.0f : 1.0f;
    switchNsfwAnim_ = settings_.allowNsfw ? 1.0f : 0.0f;
    switchAutoAnim_ = settings_.launchAtLogin ? 1.0f : 0.0f;

    if (hwnd_) {
        if (IsIconic(hwnd_)) ShowWindow(hwnd_, SW_RESTORE);
        SetForegroundWindow(hwnd_);
        InvalidateRect(hwnd_, nullptr, FALSE);
        return;
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProcStatic;
    wc.hInstance = hInst;
    wc.lpszClassName = L"FluidicWallGalleryWnd";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    wc.hIcon = LoadIconW(hInst, MAKEINTRESOURCEW(101));
    wc.hIconSm = wc.hIcon;
    RegisterClassExW(&wc);

    RECT wa{0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN)};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &wa, 0);
    int waW = std::max(640, static_cast<int>(wa.right - wa.left));
    int waH = std::max(480, static_cast<int>(wa.bottom - wa.top));
    int initW = std::min(1120, waW - 40);
    int initH = std::min(720, waH - 40);
    hwnd_ = CreateWindowExW(
        0, wc.lpszClassName, L"FluidicWall — Wallpaper Engine & Store",
        WS_OVERLAPPEDWINDOW,
        wa.left + (waW - initW) / 2, wa.top + (waH - initH) / 2, initW, initH,
        nullptr, nullptr, hInst, this);
    if (!hwnd_) return;

    DragAcceptFiles(hwnd_, TRUE);

    HICON appIco = LoadIconW(hInst, MAKEINTRESOURCEW(101));
    if (appIco) {
        SendMessageW(hwnd_, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(appIco));
        SendMessageW(hwnd_, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(appIco));
    }

    BOOL dark = TRUE;
    DwmSetWindowAttribute(hwnd_, DWMWA_USE_IMMERSIVE_DARK_MODE, &dark, sizeof(dark));
    DWORD backdrop = 2; // Mica
    DwmSetWindowAttribute(hwnd_, DWMWA_SYSTEMBACKDROP_TYPE, &backdrop, sizeof(backdrop));

    dpi_ = std::max(1.0f, static_cast<float>(GetDpiForWindow(hwnd_)) / 96.0f);
    int pw = std::min(static_cast<int>(1120.0f * dpi_), std::max(640, waW - 40));
    int ph = std::min(static_cast<int>(720.0f * dpi_), std::max(480, waH - 40));
    SetWindowPos(hwnd_, nullptr, wa.left + (waW - pw) / 2, wa.top + (waH - ph) / 2, pw, ph, SWP_NOZORDER);

    darkEditBg_ = CreateSolidBrush(RGB(16, 21, 32));
    searchEdit_ = CreateWindowExW(
        0, L"EDIT", L"", WS_CHILD | WS_VISIBLE | ES_AUTOHSCROLL,
        0, 0, 200, 24,
        hwnd_, reinterpret_cast<HMENU>(static_cast<INT_PTR>(ID_SEARCH_EDIT)), hInst, nullptr);
    editFont_ = CreateFontW(static_cast<int>(-13.5f * dpi_), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE,
                            DEFAULT_CHARSET, OUT_DEFAULT_PRECIS, CLIP_DEFAULT_PRECIS, CLEARTYPE_QUALITY,
                            DEFAULT_PITCH | FF_DONTCARE, L"Segoe UI");
    SendMessageW(searchEdit_, WM_SETFONT, reinterpret_cast<WPARAM>(editFont_), TRUE);
    SendMessageW(searchEdit_, EM_SETCUEBANNER, TRUE, reinterpret_cast<LPARAM>(L"Search wallpapers...  (Ctrl+F)"));

    InitD2D();
    LayoutControls();
    tbRunning_ = TaskbarStyler::IsTranslucentTbRunning();
    nativeAlign_ = TaskbarStyler::GetNativeTaskbarAlign();
    nativeSearch_ = TaskbarStyler::GetNativeSearchMode();
    nativeTaskView_ = TaskbarStyler::GetNativeTaskView();
    localItems_ = store_.ScanLocalAndBuiltin();
    RefreshInstalledIndex();
    RebuildFiltered();
    EnsureVisibleThumbnails();

    if (!storeLoaded_ && !storeLoading_) {
        storeLoading_ = true;
        HWND targetHwnd = hwnd_;
        auto* self = this;
        QueueUserWorkItem([](LPVOID p) -> DWORD {
            auto* pr = static_cast<std::pair<GalleryWindow*, HWND>*>(p);
            std::vector<StoreEntry> entries;
            std::vector<CategoryCount> cats;
            bool ok = pr->first->store_.LoadOrFetchCatalog(entries, cats, false);
            if (IsWindow(pr->second)) {
                auto* payload = new std::pair<std::vector<StoreEntry>, std::vector<CategoryCount>>(std::move(entries), std::move(cats));
                if (!PostMessageW(pr->second, WM_CATALOG_READY, ok ? 1 : 0, reinterpret_cast<LPARAM>(payload))) delete payload;
            }
            delete pr;
            return 0;
        }, new std::pair<GalleryWindow*, HWND>(self, targetHwnd), WT_EXECUTEDEFAULT);
    }

    SetTimer(hwnd_, TIMER_GALLERY_ANIM, 16, nullptr);
    animTimerOn_ = true;
    ShowWindow(hwnd_, SW_SHOW);
    UpdateWindow(hwnd_);
}

void GalleryWindow::Close() {
    if (hwnd_) {
        KillTimer(hwnd_, TIMER_GALLERY_ANIM);
        animTimerOn_ = false;
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    searchEdit_ = nullptr;
    if (darkEditBg_) { DeleteObject(darkEditBg_); darkEditBg_ = nullptr; }
    if (editFont_) { DeleteObject(editFont_); editFont_ = nullptr; }
    thumbBitmaps_.clear();
    thumbOrder_.clear();
    cardHover_.clear();
    rt_.Reset();
    brush_.Reset();
    d2d_.Reset();
    dwrite_.Reset();
    wic_.Reset();
}

void GalleryWindow::ToggleFullscreen() {
    if (!hwnd_) return;
    if (!isBorderlessFs_) {
        savedPlacement_.length = sizeof(savedPlacement_);
        GetWindowPlacement(hwnd_, &savedPlacement_);
        LONG_PTR st = GetWindowLongPtrW(hwnd_, GWL_STYLE);
        SetWindowLongPtrW(hwnd_, GWL_STYLE, st & ~WS_OVERLAPPEDWINDOW);
        MONITORINFO mi{};
        mi.cbSize = sizeof(mi);
        GetMonitorInfoW(MonitorFromWindow(hwnd_, MONITOR_DEFAULTTONEAREST), &mi);
        SetWindowPos(hwnd_, HWND_TOP, mi.rcMonitor.left, mi.rcMonitor.top,
                     mi.rcMonitor.right - mi.rcMonitor.left, mi.rcMonitor.bottom - mi.rcMonitor.top,
                     SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        isBorderlessFs_ = true;
    } else {
        LONG_PTR st = GetWindowLongPtrW(hwnd_, GWL_STYLE);
        SetWindowLongPtrW(hwnd_, GWL_STYLE, st | WS_OVERLAPPEDWINDOW);
        SetWindowPlacement(hwnd_, &savedPlacement_);
        SetWindowPos(hwnd_, nullptr, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_FRAMECHANGED);
        isBorderlessFs_ = false;
    }
}

void GalleryWindow::InitD2D() {
    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.Put());
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite_.Put()));
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic_.Put()));

    RECT rc{};
    GetClientRect(hwnd_, &rc);
    D2D1_SIZE_U sz = D2D1::SizeU(std::max(1L, rc.right - rc.left), std::max(1L, rc.bottom - rc.top));
    d2d_->CreateHwndRenderTarget(D2D1::RenderTargetProperties(), D2D1::HwndRenderTargetProperties(hwnd_, sz), rt_.Put());
    rt_->SetDpi(96.0f * dpi_, 96.0f * dpi_);
    rt_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), brush_.Put());

    auto mk = [&](float s, DWRITE_FONT_WEIGHT wt, DWRITE_TEXT_ALIGNMENT al, ComPtr<IDWriteTextFormat>& out) {
        dwrite_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, wt, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, s, L"en-us", out.Put());
        if (!out) dwrite_->CreateTextFormat(L"Segoe UI", nullptr, wt, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, s, L"en-us", out.Put());
        if (out) {
            out->SetTextAlignment(al);
            out->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            out->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
            DWRITE_TRIMMING trim{DWRITE_TRIMMING_GRANULARITY_CHARACTER, 0, 0};
            ComPtr<IDWriteInlineObject> ell;
            dwrite_->CreateEllipsisTrimmingSign(out.Get(), ell.Put());
            out->SetTrimming(&trim, ell.Get());
        }
    };
    mk(18.0f, DWRITE_FONT_WEIGHT_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, fmtBrand_);
    mk(15.5f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, fmtTitle_);
    mk(13.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_LEADING, fmtBody_);
    mk(11.2f, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_TEXT_ALIGNMENT_LEADING, fmtSmall_);
    mk(10.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, fmtMicro_);
    mk(12.0f, DWRITE_FONT_WEIGHT_MEDIUM, DWRITE_TEXT_ALIGNMENT_CENTER, fmtCenter_);
    mk(12.0f, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_TEXT_ALIGNMENT_CENTER, fmtCenterBold_);
}

void GalleryWindow::LayoutControls() {
    if (!hwnd_) return;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    int cw = std::max(1L, rc.right - rc.left);
    int ch = std::max(1L, rc.bottom - rc.top);
    width_ = static_cast<int>(cw / dpi_);
    height_ = static_cast<int>(ch / dpi_);
    if (rt_) {
        rt_->Resize(D2D1::SizeU(static_cast<UINT>(cw), static_cast<UINT>(ch)));
    }
    if (searchEdit_) {
        float mainL = SIDEBAR_W + 20.0f;
        float mainR = static_cast<float>(width_ - 20);
        float searchRight = mainR - 378.0f;
        int sx = static_cast<int>((mainL + 36.0f) * dpi_);
        int sy = static_cast<int>(21.0f * dpi_);
        int sw = std::max(100, static_cast<int>((searchRight - mainL - 62.0f) * dpi_));
        MoveWindow(searchEdit_, sx, sy, sw, static_cast<int>(22 * dpi_), TRUE);
        ShowWindow(searchEdit_, (tab_ >= 3) ? SW_HIDE : SW_SHOW);
    }
}

bool GalleryWindow::IsCardActive(const LocalWallpaper& w) const {
    if (settings_.activeKind != w.kind) return false;
    if (w.kind == WallpaperKind::Shader && w.shaderIndex >= 0) {
        return settings_.mediaPath.empty() && settings_.shaderIndex == w.shaderIndex;
    }
    return !w.path.empty() && _wcsicmp(settings_.mediaPath.c_str(), w.path.c_str()) == 0;
}

std::wstring GalleryWindow::ActiveThumbPath() const {
    if (settings_.activeKind == WallpaperKind::Shader && settings_.mediaPath.empty()) {
        return store_.GetThumbDir() + L"\\shader_" + std::to_wstring(settings_.shaderIndex) + L".png";
    }
    for (const auto& w : localItems_) {
        if (IsCardActive(w) && !w.thumbPath.empty()) return w.thumbPath;
    }
    if (settings_.activeKind == WallpaperKind::Image || settings_.activeKind == WallpaperKind::Gif) {
        return settings_.mediaPath;
    }
    return {};
}

void GalleryWindow::RefreshInstalledIndex() {
    installedByTitle_.clear();
    for (size_t i = 0; i < localItems_.size(); i++) {
        const auto& it = localItems_[i];
        if (it.id.rfind(L"local:", 0) == 0) {
            std::wstring key = it.id.substr(6);
            for (auto& c : key) c = towlower(c);
            installedByTitle_[key] = i;
        }
        std::wstring t = it.title;
        for (auto& c : t) c = towlower(c);
        installedByTitle_.try_emplace(t, i);
    }
}

int GalleryWindow::QuickSelectCategory(const std::string& name) {
    if (name.empty()) return 0;
    for (size_t i = 0; i < categories_.size(); i++) {
        if (_stricmp(categories_[i].name.c_str(), name.c_str()) == 0) {
            return static_cast<int>(i) + 1;
        }
    }
    return 0;
}

void GalleryWindow::RebuildCategories() {
    std::string prevCatName;
    if (catIndex_ > 0 && catIndex_ <= static_cast<int>(categories_.size())) {
        prevCatName = categories_[catIndex_ - 1].name;
    }

    categories_.clear();
    visibleStoreCount_ = 0;
    int adultCount = 0;
    int nsfwCount = 0;
    std::vector<std::pair<std::string, int>> orderedCats;
    std::unordered_map<std::string, size_t> catPos;

    for (const auto& e : storeEntries_) {
        if (e.isNsfw && !settings_.allowNsfw) continue;
        visibleStoreCount_++;
        if (e.isNsfw) nsfwCount++;
        else if (e.isAdult) adultCount++;
        auto it = catPos.find(e.category);
        if (it == catPos.end()) {
            catPos[e.category] = orderedCats.size();
            orderedCats.push_back({e.category, 1});
        } else {
            orderedCats[it->second].second++;
        }
    }

    if (adultCount > 0) categories_.push_back({"Adult", adultCount});
    if (settings_.allowNsfw && nsfwCount > 0) categories_.push_back({"NSFW", nsfwCount});
    for (const auto& kv : orderedCats) categories_.push_back({kv.first, kv.second});

    int newIdx = 0;
    if (!prevCatName.empty() && (prevCatName != "NSFW" || settings_.allowNsfw)) {
        for (size_t i = 0; i < categories_.size(); i++) {
            if (categories_[i].name == prevCatName) {
                newIdx = static_cast<int>(i) + 1;
                break;
            }
        }
    }
    catIndex_ = newIdx;
    int maxOff = std::max(0, static_cast<int>(categories_.size()) + 1 - 11);
    catScrollOffset_ = std::clamp(catScrollOffset_, 0, maxOff);
}

void GalleryWindow::RebuildFiltered() {
    filteredLocal_.clear();
    filteredStore_.clear();
    page_ = 0;
    contentFade_ = 0.0f;

    std::wstring q = searchQuery_;
    for (auto& c : q) c = towlower(c);
    auto matchStr = [&](const std::wstring& hay) {
        if (q.empty()) return true;
        std::wstring low = hay;
        for (auto& c : low) c = towlower(c);
        return low.find(q) != std::wstring::npos;
    };

    for (size_t i = 0; i < localItems_.size(); i++) {
        const auto& it = localItems_[i];
        if (tab_ == 0 && !(it.kind == WallpaperKind::Shader && it.shaderIndex >= 0)) continue;
        if (tab_ == 1 && (it.kind == WallpaperKind::Shader && it.shaderIndex >= 0)) continue;
        if (matchStr(it.title) || matchStr(it.author)) filteredLocal_.push_back(i);
    }

    if (tab_ == 2) {
        std::string wantCat = (catIndex_ > 0 && catIndex_ <= static_cast<int>(categories_.size()))
                            ? categories_[catIndex_ - 1].name : "";
        for (size_t i = 0; i < storeEntries_.size(); i++) {
            const auto& e = storeEntries_[i];
            if (e.isNsfw && !settings_.allowNsfw) continue;
            if (!wantCat.empty()) {
                if (wantCat == "NSFW") {
                    if (!e.isNsfw) continue;
                } else if (wantCat == "Adult") {
                    if (!e.isAdult || e.isNsfw) continue;
                } else if (e.category != wantCat) {
                    continue;
                }
            }
            if (matchStr(e.title)) filteredStore_.push_back(i);
        }
    }
    EnsureVisibleThumbnails();
}

void GalleryWindow::EnsureVisibleThumbnails() {
    if (!hwnd_) return;
    int cols = (width_ >= 1480) ? 5 : ((width_ >= 1180) ? 4 : 3);
    int rows = (height_ >= 820) ? 4 : 3;
    int perPage = cols * rows;

    if (tab_ == 2) {
        size_t start = static_cast<size_t>(page_) * perPage;
        size_t end = std::min(start + perPage, filteredStore_.size());
        for (size_t k = start; k < end; k++) {
            const auto& e = storeEntries_[filteredStore_[k]];
            std::wstring key = L"store:" + Utf8ToWide(e.id);
            {
                std::lock_guard<std::mutex> lk(thumbMu_);
                if (thumbPaths_.count(key)) continue;
                if (std::find(thumbPending_.begin(), thumbPending_.end(), key) != thumbPending_.end()) continue;
                thumbPending_.push_back(key);
            }
            struct Arg { GalleryWindow* self; HWND hwnd; StoreEntry entry; std::wstring key; };
            auto* arg = new Arg{this, hwnd_, e, key};
            QueueUserWorkItem([](LPVOID p) -> DWORD {
                std::unique_ptr<Arg> a(static_cast<Arg*>(p));
                std::wstring outPath;
                if (a->self->store_.DownloadThumbnail(a->entry, outPath) && IsWindow(a->hwnd)) {
                    auto* pair = new std::pair<std::wstring, std::wstring>(a->key, outPath);
                    if (!PostMessageW(a->hwnd, WM_THUMB_READY, 0, reinterpret_cast<LPARAM>(pair))) delete pair;
                } else {
                    std::lock_guard<std::mutex> lk(a->self->thumbMu_);
                    auto& v = a->self->thumbPending_;
                    v.erase(std::remove(v.begin(), v.end(), a->key), v.end());
                }
                return 0;
            }, arg, WT_EXECUTEDEFAULT);
        }
    } else if (tab_ == 1) {
        size_t start = static_cast<size_t>(page_) * perPage;
        size_t end = std::min(start + perPage, filteredLocal_.size());
        for (size_t k = start; k < end; k++) {
            const auto& item = localItems_[filteredLocal_[k]];
            if (item.kind != WallpaperKind::Video || !item.thumbPath.empty()) continue;
            std::wstring key = L"loc:" + item.path;
            {
                std::lock_guard<std::mutex> lk(thumbMu_);
                if (thumbPaths_.count(key)) continue;
                if (std::find(thumbPending_.begin(), thumbPending_.end(), key) != thumbPending_.end()) continue;
                thumbPending_.push_back(key);
            }
            struct Arg { GalleryWindow* self; HWND hwnd; LocalWallpaper item; std::wstring key; };
            auto* arg = new Arg{this, hwnd_, item, key};
            QueueUserWorkItem([](LPVOID p) -> DWORD {
                std::unique_ptr<Arg> a(static_cast<Arg*>(p));
                std::wstring outPath;
                if (a->self->store_.EnsureVideoThumbnail(a->item, outPath) && IsWindow(a->hwnd)) {
                    auto* pair = new std::pair<std::wstring, std::wstring>(a->key, outPath);
                    if (!PostMessageW(a->hwnd, WM_THUMB_READY, 0, reinterpret_cast<LPARAM>(pair))) delete pair;
                } else {
                    std::lock_guard<std::mutex> lk(a->self->thumbMu_);
                    auto& v = a->self->thumbPending_;
                    v.erase(std::remove(v.begin(), v.end(), a->key), v.end());
                }
                return 0;
            }, arg, WT_EXECUTEDEFAULT);
        }
    }
}

void GalleryWindow::StartStoreDownload(size_t storeIdx) {
    if (busyDownloading_ || storeIdx >= storeEntries_.size()) return;
    const auto entry = storeEntries_[storeIdx];

    // Fast path: if already downloaded in My Library, apply immediately!
    std::wstring idLow = Utf8ToWide(entry.id);
    for (auto& c : idLow) c = towlower(c);
    auto instIt = installedByTitle_.find(idLow);
    if (instIt != installedByTitle_.end() && instIt->second < localItems_.size()) {
        if (onApply_) onApply_(localItems_[instIt->second]);
        ShowToast(L"Applied from Library: " + localItems_[instIt->second].title);
        statusText_ = L"Applied: " + localItems_[instIt->second].title;
        return;
    }

    busyDownloading_ = true;
    downloadingStoreIdx_ = static_cast<int>(storeIdx);
    dlBytes_ = 0;
    dlTotal_ = 0;
    statusText_ = L"Preparing download for " + entry.title + L"...";
    if (!animTimerOn_ && hwnd_) { SetTimer(hwnd_, TIMER_GALLERY_ANIM, 16, nullptr); animTimerOn_ = true; }

    struct Arg { GalleryWindow* self; HWND hwnd; StoreEntry entry; };
    auto* arg = new Arg{this, hwnd_, entry};
    QueueUserWorkItem([](LPVOID p) -> DWORD {
        std::unique_ptr<Arg> a(static_cast<Arg*>(p));
        auto* res = new StoreDownloadResult(a->self->store_.DownloadStoreWallpaper(a->entry, [&](uint64_t got, uint64_t tot) {
            if (IsWindow(a->hwnd)) {
                auto* pr = new std::pair<uint64_t, uint64_t>(got, tot);
                if (!PostMessageW(a->hwnd, WM_DOWNLOAD_PROG, 0, reinterpret_cast<LPARAM>(pr))) delete pr;
            }
        }));
        if (!IsWindow(a->hwnd) || !PostMessageW(a->hwnd, WM_DOWNLOAD_DONE, 0, reinterpret_cast<LPARAM>(res))) {
            delete res;
        }
        return 0;
    }, arg, WT_EXECUTEDEFAULT);
}

void GalleryWindow::ApplyDroppedFile(const std::wstring& path) {
    auto dot = path.find_last_of(L'.');
    std::wstring ext = (dot == std::wstring::npos) ? L"" : path.substr(dot);
    for (auto& c : ext) c = towlower(c);

    LocalWallpaper item;
    item.title = path.substr(path.find_last_of(L"\\/") + 1);
    item.path = path;
    item.author = L"Custom File";
    item.shaderIndex = -1;
    if (ext == L".gif") { item.kind = WallpaperKind::Gif; item.thumbPath = path; }
    else if (ext == L".jpg" || ext == L".jpeg" || ext == L".png" || ext == L".webp" || ext == L".bmp") { item.kind = WallpaperKind::Image; item.thumbPath = path; }
    else if (ext == L".hlsl" || ext == L".glsl" || ext == L".frag") item.kind = WallpaperKind::Shader;
    else if (ext == L".html" || ext == L".htm" || path.rfind(L"http://", 0) == 0 || path.rfind(L"https://", 0) == 0) item.kind = WallpaperKind::Web;
    else if (ext == L".mp4" || ext == L".mkv" || ext == L".webm" || ext == L".mov" || ext == L".avi") item.kind = WallpaperKind::Video;
    else {
        ShowToast(L"Unsupported file format: " + ext);
        return;
    }

    if (onApply_) onApply_(item);
    ShowToast(L"Applied: " + item.title);
    statusText_ = L"Applied: " + item.title;
}

void GalleryWindow::OpenFileImporter() {
    wchar_t fileBuf[MAX_PATH] = {};
    OPENFILENAMEW ofn{};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = hwnd_;
    ofn.lpstrFilter = L"Live Wallpapers (*.mp4;*.mkv;*.webm;*.html;*.glsl;*.hlsl;*.gif;*.png)\0*.mp4;*.mkv;*.webm;*.mov;*.avi;*.html;*.htm;*.glsl;*.frag;*.hlsl;*.gif;*.jpg;*.jpeg;*.png;*.webp\0All Files\0*.*\0";
    ofn.lpstrFile = fileBuf;
    ofn.nMaxFile = MAX_PATH;
    ofn.Flags = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST;
    if (!GetOpenFileNameW(&ofn)) return;
    ApplyDroppedFile(fileBuf);
}

void GalleryWindow::TickAnimations() {
    auto now = std::chrono::steady_clock::now();
    float dt = std::clamp(std::chrono::duration<float>(now - lastAnimTick_).count(), 0.001f, 0.05f);
    lastAnimTick_ = now;
    animTime_ += dt;

    bool needMore = false;
    float targetNavY = 84.0f + tab_ * 44.0f;
    if (std::fabs(navIndicatorY_ - targetNavY) > 0.3f) {
        navIndicatorY_ += (targetNavY - navIndicatorY_) * std::min(1.0f, dt * 16.0f);
        needMore = true;
    } else {
        navIndicatorY_ = targetNavY;
    }

    float targetDrop = catDropdownOpen_ ? 1.0f : 0.0f;
    if (std::fabs(catDropAnim_ - targetDrop) > 0.01f) {
        catDropAnim_ += (targetDrop - catDropAnim_) * std::min(1.0f, dt * 18.0f);
        needMore = true;
    } else {
        catDropAnim_ = targetDrop;
    }

    if (contentFade_ < 0.999f) {
        contentFade_ = std::min(1.0f, contentFade_ + dt * 5.2f);
        needMore = true;
    }

    auto animSwitch = [&](float& val, bool target) {
        float t = target ? 1.0f : 0.0f;
        if (std::fabs(val - t) > 0.01f) {
            val += (t - val) * std::min(1.0f, dt * 16.0f);
            needMore = true;
        } else {
            val = t;
        }
    };
    animSwitch(switchMuteAnim_, !settings_.muteAudio);
    animSwitch(switchNsfwAnim_, settings_.allowNsfw);
    animSwitch(switchAutoAnim_, settings_.launchAtLogin);

    if (toastRemaining_ > 0.0f) {
        toastRemaining_ -= dt;
        toastAlpha_ = std::min(1.0f, toastAlpha_ + dt * 8.0f);
        needMore = true;
    } else if (toastAlpha_ > 0.01f) {
        toastAlpha_ = std::max(0.0f, toastAlpha_ - dt * 5.0f);
        needMore = true;
    } else {
        toastAlpha_ = 0.0f;
    }

    for (auto& kv : cardHover_) {
        bool hov = false;
        for (const auto& hz : hits_) {
            if (hz.kind == HitKind::Card && hz.val == kv.first &&
                mouseDip_.x >= hz.r.left && mouseDip_.x <= hz.r.right &&
                mouseDip_.y >= hz.r.top && mouseDip_.y <= hz.r.bottom) {
                hov = true;
                break;
            }
        }
        float tgt = hov ? 1.0f : 0.0f;
        if (std::fabs(kv.second - tgt) > 0.01f) {
            kv.second += (tgt - kv.second) * std::min(1.0f, dt * 14.0f);
            needMore = true;
        } else {
            kv.second = tgt;
        }
    }

    if (tab_ == 3) needMore = true;

    Paint();
    if (!needMore && animTimerOn_) {
        KillTimer(hwnd_, TIMER_GALLERY_ANIM);
        animTimerOn_ = false;
    }
}

void GalleryWindow::Paint() {
    if (!rt_) return;
    hits_.clear();

    auto fillRR = [&](D2D1_RECT_F r, float rad, D2D1_COLOR_F c) {
        brush_->SetColor(c);
        rt_->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), brush_.Get());
    };
    auto strokeRR = [&](D2D1_RECT_F r, float rad, D2D1_COLOR_F c, float w = 1.0f) {
        brush_->SetColor(c);
        rt_->DrawRoundedRectangle(D2D1::RoundedRect(r, rad, rad), brush_.Get(), w);
    };
    auto fillGradRect = [&](D2D1_RECT_F r, float rad, D2D1_COLOR_F c0, D2D1_COLOR_F c1, D2D1_POINT_2F p0, D2D1_POINT_2F p1) {
        D2D1_GRADIENT_STOP stops[2] = {{0.0f, c0}, {1.0f, c1}};
        ComPtr<ID2D1GradientStopCollection> sc;
        if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 2, sc.Put()))) {
            ComPtr<ID2D1LinearGradientBrush> lg;
            if (SUCCEEDED(rt_->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties(p0, p1), sc.Get(), lg.Put()))) {
                rt_->FillRoundedRectangle(D2D1::RoundedRect(r, rad, rad), lg.Get());
            }
        }
    };
    auto drawTxt = [&](const std::wstring& t, IDWriteTextFormat* f, D2D1_RECT_F r, D2D1_COLOR_F c) {
        if (!f || t.empty()) return;
        brush_->SetColor(c);
        rt_->DrawTextW(t.c_str(), static_cast<UINT32>(t.size()), f, r, brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
    };
    auto isHov = [&](D2D1_RECT_F r) {
        return mouseDip_.x >= r.left && mouseDip_.x <= r.right && mouseDip_.y >= r.top && mouseDip_.y <= r.bottom;
    };
    auto loadThumbBmp = [&](const std::wstring& path) -> ID2D1Bitmap* {
        if (path.empty() || !wic_) return nullptr;
        auto it = thumbBitmaps_.find(path);
        if (it != thumbBitmaps_.end()) return it->second.Get();

        std::ifstream fin(WideToUtf8(path), std::ios::binary | std::ios::ate);
        if (!fin.is_open()) return nullptr;
        std::streamsize sz = fin.tellg();
        if (sz <= 0 || sz > 25LL * 1024 * 1024) return nullptr;
        fin.seekg(0, std::ios::beg);
        std::vector<BYTE> bytes(static_cast<size_t>(sz));
        if (!fin.read(reinterpret_cast<char*>(bytes.data()), sz)) return nullptr;
        fin.close();

        ComPtr<IWICStream> stream;
        if (FAILED(wic_->CreateStream(stream.Put()))) return nullptr;
        if (FAILED(stream->InitializeFromMemory(bytes.data(), static_cast<DWORD>(bytes.size())))) return nullptr;

        ComPtr<IWICBitmapDecoder> dec;
        if (FAILED(wic_->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, dec.Put())))
            return nullptr;
        ComPtr<IWICBitmapFrameDecode> fr;
        if (FAILED(dec->GetFrame(0, fr.Put()))) return nullptr;
        UINT ow = 0, oh = 0;
        fr->GetSize(&ow, &oh);
        ComPtr<IWICBitmapScaler> scaler;
        IWICBitmapSource* src = fr.Get();
        if (ow > 384 && oh > 0) {
            UINT nh = std::max(1U, static_cast<UINT>(std::lround(static_cast<double>(oh) * (384.0 / static_cast<double>(ow)))));
            if (SUCCEEDED(wic_->CreateBitmapScaler(scaler.Put())) &&
                SUCCEEDED(scaler->Initialize(fr.Get(), 384, nh, WICBitmapInterpolationModeFant))) {
                src = scaler.Get();
            }
        }
        ComPtr<IWICFormatConverter> conv;
        if (FAILED(wic_->CreateFormatConverter(conv.Put()))) return nullptr;
        if (FAILED(conv->Initialize(src, GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0, WICBitmapPaletteTypeCustom)))
            return nullptr;
        ComPtr<ID2D1Bitmap> bmp;
        if (FAILED(rt_->CreateBitmapFromWicBitmap(conv.Get(), nullptr, bmp.Put()))) return nullptr;
        if (thumbBitmaps_.size() >= MAX_THUMB_CACHE && !thumbOrder_.empty()) {
            std::wstring victim = thumbOrder_.front();
            thumbOrder_.erase(thumbOrder_.begin());
            thumbBitmaps_.erase(victim);
        }
        ID2D1Bitmap* raw = bmp.Get();
        thumbBitmaps_[path] = std::move(bmp);
        thumbOrder_.push_back(path);
        return raw;
    };
    auto drawCoverRoundedBitmap = [&](ID2D1Bitmap* bmp, D2D1_RECT_F dest, float radius, float zoom, float opacity) {
        if (!bmp) return;
        D2D1_SIZE_F bsz = bmp->GetSize();
        if (bsz.width <= 0.0f || bsz.height <= 0.0f) return;
        float rw = dest.right - dest.left;
        float rh = dest.bottom - dest.top;
        float scale = std::max(rw / bsz.width, rh / bsz.height) * zoom;
        float cx = (dest.left + dest.right) * 0.5f;
        float cy = (dest.top + dest.bottom) * 0.5f;
        float tx = cx - (bsz.width * scale) * 0.5f;
        float ty = cy - (bsz.height * scale) * 0.5f;

        ComPtr<ID2D1BitmapBrush> bb;
        D2D1_BITMAP_BRUSH_PROPERTIES bbp = D2D1::BitmapBrushProperties(
            D2D1_EXTEND_MODE_CLAMP, D2D1_EXTEND_MODE_CLAMP, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
        D2D1_BRUSH_PROPERTIES bp = D2D1::BrushProperties(opacity, D2D1::Matrix3x2F::Scale(scale, scale) * D2D1::Matrix3x2F::Translation(tx, ty));
        if (SUCCEEDED(rt_->CreateBitmapBrush(bmp, &bbp, &bp, bb.Put()))) {
            rt_->FillRoundedRectangle(D2D1::RoundedRect(dest, radius, radius), bb.Get());
        }
    };

    const D2D1_COLOR_F cyan = D2D1::ColorF(0.22f, 0.78f, 0.98f, 1.0f);
    const D2D1_COLOR_F indigo = D2D1::ColorF(0.45f, 0.42f, 0.96f, 1.0f);
    const D2D1_COLOR_F mint = D2D1::ColorF(0.20f, 0.90f, 0.62f, 1.0f);
    const D2D1_COLOR_F crimson = D2D1::ColorF(0.92f, 0.25f, 0.38f, 1.0f);

    rt_->BeginDraw();

    // --- Atmospheric Canvas Gradient + Ambient Glow ---
    fillGradRect({0, 0, static_cast<float>(width_), static_cast<float>(height_)}, 0.0f,
                 D2D1::ColorF(0.032f, 0.042f, 0.068f, 1.0f),
                 D2D1::ColorF(0.052f, 0.068f, 0.112f, 1.0f),
                 {0, 0}, {static_cast<float>(width_), static_cast<float>(height_)});

    {
        D2D1_GRADIENT_STOP stops[2] = {
            {0.0f, D2D1::ColorF(0.18f, 0.56f, 0.96f, 0.10f)},
            {1.0f, D2D1::ColorF(0.18f, 0.56f, 0.96f, 0.0f)}
        };
        ComPtr<ID2D1GradientStopCollection> sc;
        if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 2, sc.Put()))) {
            ComPtr<ID2D1RadialGradientBrush> rg;
            D2D1_POINT_2F c{static_cast<float>(width_) * 0.82f, 40.0f};
            if (SUCCEEDED(rt_->CreateRadialGradientBrush(D2D1::RadialGradientBrushProperties(c, {0, 0}, 440.0f, 280.0f), sc.Get(), rg.Put()))) {
                rt_->FillRectangle({SIDEBAR_W, 0, static_cast<float>(width_), 340.0f}, rg.Get());
            }
        }
    }

    // --- Left Glass Sidebar ---
    fillRR({0, 0, SIDEBAR_W, static_cast<float>(height_)}, 0.0f, D2D1::ColorF(0.026f, 0.033f, 0.055f, 0.96f));
    brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.06f));
    rt_->DrawLine({SIDEBAR_W, 0}, {SIDEBAR_W, static_cast<float>(height_)}, brush_.Get(), 1.0f);

    // Brand Mark
    D2D1_RECT_F logoR{16, 16, 52, 52};
    fillGradRect(logoR, 11.0f, D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.28f),
                 D2D1::ColorF(indigo.r, indigo.g, indigo.b, 0.28f), {logoR.left, logoR.top}, {logoR.right, logoR.bottom});
    strokeRR(logoR, 11.0f, D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.65f), 1.2f);
    brush_->SetColor(mint);
    rt_->FillEllipse(D2D1::Ellipse({42, 24}, 3.2f, 3.2f), brush_.Get());
    drawTxt(L"~", fmtBrand_, {18, 22, 50, 48}, cyan);
    drawTxt(L"FluidicWall", fmtBrand_, {62, 14, 212, 37}, D2D1::ColorF(1, 1, 1, 0.98f));
    drawTxt(L"DX11 Engine  ·  v2.0", fmtSmall_, {62, 36, 212, 52}, D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.72f));

    // Sliding active tab indicator in sidebar
    fillGradRect({12, navIndicatorY_, SIDEBAR_W - 12, navIndicatorY_ + 38}, 10.0f,
                 D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.22f),
                 D2D1::ColorF(indigo.r, indigo.g, indigo.b, 0.14f),
                 {12, navIndicatorY_}, {SIDEBAR_W - 12, navIndicatorY_ + 38});
    strokeRR({12, navIndicatorY_, SIDEBAR_W - 12, navIndicatorY_ + 38}, 10.0f, D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.35f), 1.0f);
    fillRR({12, navIndicatorY_ + 8, 15.5f, navIndicatorY_ + 30}, 2.0f, cyan);

    size_t shaderCnt = VideoShaderRenderer::BuiltinShaderCount();
    size_t libCnt = (localItems_.size() >= shaderCnt) ? (localItems_.size() - shaderCnt) : 0;
    size_t tbCnt = static_cast<size_t>(TaskbarStyler::StyleCount());

    static const wchar_t* kNav[] = {L"GPU Shaders", L"My Library", L"Online Store", L"Taskbar", L"Settings"};
    for (int i = 0; i < 5; i++) {
        float y = 84.0f + i * 44.0f;
        D2D1_RECT_F nr{12, y, SIDEBAR_W - 12, y + 38};
        bool act = (tab_ == i);
        if (!act && isHov(nr)) fillRR(nr, 10.0f, D2D1::ColorF(1, 1, 1, 0.055f));

        // Crisp geometric mini-icons (no emoji fallback blur!)
        D2D1_COLOR_F ic = act ? cyan : D2D1::ColorF(1, 1, 1, 0.55f);
        float ix = 28.0f, iy = y + 19.0f;
        brush_->SetColor(ic);
        if (i == 0) {
            rt_->DrawRoundedRectangle(D2D1::RoundedRect({ix - 6, iy - 6, ix + 6, iy + 6}, 3.0f, 3.0f), brush_.Get(), 1.5f);
            rt_->FillEllipse(D2D1::Ellipse({ix, iy}, 2.3f, 2.3f), brush_.Get());
        } else if (i == 1) {
            rt_->FillRoundedRectangle(D2D1::RoundedRect({ix - 6, iy - 6, ix - 1, iy - 1}, 1.2f, 1.2f), brush_.Get());
            rt_->FillRoundedRectangle(D2D1::RoundedRect({ix + 1, iy - 6, ix + 6, iy - 1}, 1.2f, 1.2f), brush_.Get());
            rt_->FillRoundedRectangle(D2D1::RoundedRect({ix - 6, iy + 1, ix - 1, iy + 6}, 1.2f, 1.2f), brush_.Get());
            rt_->FillRoundedRectangle(D2D1::RoundedRect({ix + 1, iy + 1, ix + 6, iy + 6}, 1.2f, 1.2f), brush_.Get());
        } else if (i == 2) {
            rt_->DrawEllipse(D2D1::Ellipse({ix, iy}, 6.0f, 6.0f), brush_.Get(), 1.5f);
            rt_->DrawEllipse(D2D1::Ellipse({ix, iy}, 2.6f, 6.0f), brush_.Get(), 1.1f);
            rt_->DrawLine({ix - 6, iy}, {ix + 6, iy}, brush_.Get(), 1.1f);
        } else if (i == 3) {
            rt_->DrawRoundedRectangle(D2D1::RoundedRect({ix - 7, iy - 5, ix + 7, iy + 5}, 2.0f, 2.0f), brush_.Get(), 1.3f);
            rt_->FillRoundedRectangle(D2D1::RoundedRect({ix - 5, iy + 1, ix + 5, iy + 3.8f}, 1.2f, 1.2f), brush_.Get());
        } else {
            rt_->DrawLine({ix - 6, iy - 3}, {ix + 6, iy - 3}, brush_.Get(), 1.4f);
            rt_->DrawLine({ix - 6, iy + 3}, {ix + 6, iy + 3}, brush_.Get(), 1.4f);
            rt_->FillEllipse(D2D1::Ellipse({ix - 2, iy - 3}, 2.2f, 2.2f), brush_.Get());
            rt_->FillEllipse(D2D1::Ellipse({ix + 2, iy + 3}, 2.2f, 2.2f), brush_.Get());
        }

        drawTxt(kNav[i], fmtBody_, {nr.left + 36, nr.top, nr.right - 44, nr.bottom},
                act ? D2D1::ColorF(1, 1, 1, 1.0f) : D2D1::ColorF(1, 1, 1, 0.68f));

        if (i <= 3) {
            size_t badgeVal = (i == 0) ? shaderCnt : ((i == 1) ? libCnt : ((i == 2) ? visibleStoreCount_ : tbCnt));
            if (i != 2 || storeLoaded_) {
                wchar_t cntBuf[16];
                swprintf_s(cntBuf, L"%zu", badgeVal);
                D2D1_RECT_F pill{nr.right - 42, y + 10, nr.right - 8, y + 28};
                fillRR(pill, 9.0f, D2D1::ColorF(1, 1, 1, act ? 0.14f : 0.06f));
                drawTxt(cntBuf, fmtMicro_, pill, act ? cyan : D2D1::ColorF(1, 1, 1, 0.55f));
            }
        }
        hits_.push_back({nr, HitKind::NavTab, i});
    }

    // --- Sidebar Now Playing Mini-Preview Card ---
    float npTop = static_cast<float>(height_ - 208);
    D2D1_RECT_F nowCard{12, npTop, SIDEBAR_W - 12, static_cast<float>(height_ - 14)};
    fillRR(nowCard, 14.0f, D2D1::ColorF(1, 1, 1, 0.045f));
    strokeRR(nowCard, 14.0f, D2D1::ColorF(1, 1, 1, 0.09f), 1.0f);

    D2D1_RECT_F npThumb{nowCard.left + 8, nowCard.top + 8, nowCard.right - 8, nowCard.top + 96};
    std::wstring activeThumb = ActiveThumbPath();
    if (ID2D1Bitmap* npBmp = loadThumbBmp(activeThumb)) {
        drawCoverRoundedBitmap(npBmp, npThumb, 10.0f, 1.0f, 0.95f);
        fillGradRect(npThumb, 10.0f, D2D1::ColorF(0, 0, 0, 0.05f), D2D1::ColorF(0.02f, 0.03f, 0.06f, 0.85f),
                     {npThumb.left, npThumb.top}, {npThumb.left, npThumb.bottom});
    } else {
        fillGradRect(npThumb, 10.0f, D2D1::ColorF(0.10f, 0.18f, 0.34f, 0.9f),
                     D2D1::ColorF(0.18f, 0.10f, 0.32f, 0.9f), {npThumb.left, npThumb.top}, {npThumb.right, npThumb.bottom});
    }

    // Mini equalizer pulse bars inside preview
    bool effPaused = settings_.paused || autoPaused_;
    for (int b = 0; b < 5; b++) {
        float bh = effPaused
            ? 3.0f
            : (4.0f + 9.0f * (0.5f + 0.5f * static_cast<float>(std::sin(animTime_ * 4.2 + b * 1.1))));
        D2D1_RECT_F barR{npThumb.right - 34 + b * 5.0f, npThumb.bottom - 8 - bh, npThumb.right - 31 + b * 5.0f, npThumb.bottom - 8};
        fillRR(barR, 1.5f, effPaused ? D2D1::ColorF(0.98f, 0.72f, 0.30f, 0.9f) : mint);
    }
    drawTxt(settings_.paused ? L"PAUSED" : (autoPaused_ ? L"AUTO-PAUSED" : L"LIVE 60 FPS"),
            fmtSmall_, {npThumb.left + 8, npThumb.bottom - 24, npThumb.right - 38, npThumb.bottom - 4},
            effPaused ? D2D1::ColorF(0.98f, 0.72f, 0.30f, 1.0f) : mint);

    std::wstring activeName = (settings_.activeKind == WallpaperKind::Shader && settings_.mediaPath.empty())
        ? VideoShaderRenderer::GetBuiltinShader(settings_.shaderIndex).name
        : (settings_.mediaPath.empty() ? L"Shader" : settings_.mediaPath.substr(settings_.mediaPath.find_last_of(L"\\/") + 1));
    drawTxt(activeName, fmtBody_, {nowCard.left + 12, npThumb.bottom + 8, nowCard.right - 12, npThumb.bottom + 30}, D2D1::ColorF(1, 1, 1, 0.96f));
    std::wstring subLine = (autoPaused_ && !autoPauseReason_.empty())
        ? (L"Window: " + autoPauseReason_)
        : (settings_.pauseRule == 0 ? L"Auto-Pause: >=95% / Max" : (settings_.pauseRule == 1 ? L"Auto-Pause: Fullscreen" : L"Auto-Pause: Off"));
    drawTxt(subLine, fmtSmall_, {nowCard.left + 12, npThumb.bottom + 30, nowCard.right - 12, npThumb.bottom + 48},
            autoPaused_ ? D2D1::ColorF(0.98f, 0.75f, 0.35f, 0.85f) : D2D1::ColorF(1, 1, 1, 0.52f));

    D2D1_RECT_F pauseBtn{nowCard.left + 10, nowCard.bottom - 40, nowCard.right - 48, nowCard.bottom - 10};
    fillGradRect(pauseBtn, 9.0f,
                 D2D1::ColorF(cyan.r, cyan.g, cyan.b, isHov(pauseBtn) ? 0.38f : 0.22f),
                 D2D1::ColorF(indigo.r, indigo.g, indigo.b, isHov(pauseBtn) ? 0.35f : 0.20f),
                 {pauseBtn.left, pauseBtn.top}, {pauseBtn.right, pauseBtn.bottom});
    strokeRR(pauseBtn, 9.0f, D2D1::ColorF(cyan.r, cyan.g, cyan.b, isHov(pauseBtn) ? 0.65f : 0.30f), 1.0f);
    drawTxt(settings_.paused ? L"Resume" : L"Pause", fmtCenterBold_, pauseBtn, D2D1::ColorF(1, 1, 1, 0.98f));
    hits_.push_back({pauseBtn, HitKind::TogglePauseNow, 0});

    D2D1_RECT_F nextShBtn{nowCard.right - 42, nowCard.bottom - 40, nowCard.right - 10, nowCard.bottom - 10};
    fillRR(nextShBtn, 9.0f, D2D1::ColorF(1, 1, 1, isHov(nextShBtn) ? 0.16f : 0.08f));
    strokeRR(nextShBtn, 9.0f, D2D1::ColorF(1, 1, 1, 0.12f), 1.0f);
    drawTxt(L">>", fmtCenterBold_, nextShBtn, cyan);
    hits_.push_back({nextShBtn, HitKind::NextShaderNow, 0});

    // --- Main Content Bounds ---
    float mainL = SIDEBAR_W + 20.0f;
    float mainR = static_cast<float>(width_ - 20);

    // --- Top Bar ---
    if (tab_ < 3) {
        float searchRight = mainR - 378.0f;
        D2D1_RECT_F searchPill{mainL, 14, searchRight, 50};
        fillRR(searchPill, 11.0f, D2D1::ColorF(0.063f, 0.082f, 0.125f, 1.0f));
        strokeRR(searchPill, 11.0f, D2D1::ColorF(1, 1, 1, 0.12f), 1.0f);

        // Drawn vector search icon
        brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.45f));
        rt_->DrawEllipse(D2D1::Ellipse({mainL + 18, 30}, 5.5f, 5.5f), brush_.Get(), 1.5f);
        rt_->DrawLine({mainL + 22, 34}, {mainL + 26, 38}, brush_.Get(), 1.6f);

        if (!searchQuery_.empty()) {
            D2D1_RECT_F clrR{searchRight - 28, 20, searchRight - 6, 44};
            if (isHov(clrR)) fillRR(clrR, 6.0f, D2D1::ColorF(1, 1, 1, 0.12f));
            drawTxt(L"×", fmtCenterBold_, clrR, D2D1::ColorF(1, 1, 1, 0.75f));
            hits_.push_back({clrR, HitKind::ClearSearch, 0});
        }

        if (tab_ == 2) {
            std::wstring catLbl = (catIndex_ == 0 || catIndex_ > static_cast<int>(categories_.size()))
                ? L"All Categories  ▾"
                : (Utf8ToWide(categories_[catIndex_ - 1].name) + L" (" + std::to_wstring(categories_[catIndex_ - 1].count) + L")  ▾");
            D2D1_RECT_F catR{searchRight + 12, 14, mainR - 168, 50};
            bool catActive = (catIndex_ > 0 || catDropdownOpen_);
            fillRR(catR, 11.0f, D2D1::ColorF(1, 1, 1, isHov(catR) || catDropdownOpen_ ? 0.13f : 0.07f));
            strokeRR(catR, 11.0f, catActive ? D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.7f) : D2D1::ColorF(1, 1, 1, 0.12f), 1.0f);
            drawTxt(catLbl, fmtCenter_, catR, D2D1::ColorF(1, 1, 1, 0.94f));
            hits_.push_back({catR, HitKind::CatButton, 0});
        } else {
            int mCnt = std::max(1, GetSystemMetrics(SM_CMONITORS));
            std::wstring monLbl = (settings_.activeMonitorTarget < 0)
                ? (mCnt > 1 ? L"Mon: Sync All" : L"Mon: Primary")
                : (L"Monitor " + std::to_wstring(settings_.activeMonitorTarget + 1));
            D2D1_RECT_F monR{searchRight + 12, 14, searchRight + 118, 50};
            fillRR(monR, 11.0f, D2D1::ColorF(1, 1, 1, isHov(monR) ? 0.14f : 0.07f));
            strokeRR(monR, 11.0f, settings_.activeMonitorTarget >= 0 ? cyan : D2D1::ColorF(1, 1, 1, 0.14f), 1.0f);
            drawTxt(monLbl, fmtCenter_, monR, D2D1::ColorF(1, 1, 1, 0.94f));
            hits_.push_back({monR, HitKind::CycleMonitorTarget, 0});

            D2D1_RECT_F urlR{searchRight + 124, 14, mainR - 168, 50};
            fillRR(urlR, 11.0f, D2D1::ColorF(1, 1, 1, isHov(urlR) ? 0.14f : 0.07f));
            strokeRR(urlR, 11.0f, D2D1::ColorF(1, 1, 1, 0.14f), 1.0f);
            drawTxt(L"+ Web URL", fmtCenter_, urlR, cyan);
            hits_.push_back({urlR, HitKind::PasteWebUrl, 0});
        }

        D2D1_RECT_F impR{mainR - 156, 14, mainR - 44, 50};
        fillGradRect(impR, 11.0f,
                     D2D1::ColorF(cyan.r, cyan.g, cyan.b, isHov(impR) ? 0.36f : 0.24f),
                     D2D1::ColorF(indigo.r, indigo.g, indigo.b, isHov(impR) ? 0.32f : 0.22f),
                     {impR.left, impR.top}, {impR.right, impR.bottom});
        strokeRR(impR, 11.0f, D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.55f), 1.0f);
        drawTxt(L"+ Open File", fmtCenterBold_, impR, D2D1::ColorF(1, 1, 1, 0.98f));
        hits_.push_back({impR, HitKind::ImportFile, 0});

        D2D1_RECT_F fsBtn{mainR - 36, 14, mainR, 50};
        fillRR(fsBtn, 11.0f, D2D1::ColorF(1, 1, 1, isHov(fsBtn) ? 0.16f : 0.07f));
        strokeRR(fsBtn, 11.0f, D2D1::ColorF(1, 1, 1, 0.12f), 1.0f);
        drawTxt(isBorderlessFs_ ? L"><" : L"[ ]", fmtCenterBold_, fsBtn, D2D1::ColorF(1, 1, 1, 0.9f));
        hits_.push_back({fsBtn, HitKind::ToggleMaxBtn, 0});
    } else if (tab_ == 3) {
        drawTxt(L"Taskbar & Dock Studio", fmtTitle_, {mainL, 14, mainR - 290, 40}, D2D1::ColorF(1, 1, 1, 0.98f));
        drawTxt(L"Real shapes, edge positions, split islands, icon sizes & Windows 11 native controls", fmtSmall_, {mainL, 40, mainR - 290, 58}, D2D1::ColorF(1, 1, 1, 0.52f));
        D2D1_RECT_F badgeR{mainR - 260, 18, mainR, 46};
        fillRR(badgeR, 14.0f, settings_.dockEnabled ? D2D1::ColorF(mint.r, mint.g, mint.b, 0.16f) : D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.14f));
        strokeRR(badgeR, 14.0f, settings_.dockEnabled ? D2D1::ColorF(mint.r, mint.g, mint.b, 0.55f) : D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.45f), 1.0f);
        drawTxt(settings_.dockEnabled ? L"● Interactive FluidicDock ACTIVE" : L"Mode: Windows Stock Taskbar",
                fmtMicro_, badgeR, settings_.dockEnabled ? mint : cyan);
    } else {
        drawTxt(L"Settings & Performance", fmtTitle_, {mainL, 14, mainR - 50, 48}, D2D1::ColorF(1, 1, 1, 0.98f));
        drawTxt(L"Configure smart taskbar pause, safety filters & startup", fmtSmall_, {mainL, 42, mainR - 50, 58}, D2D1::ColorF(1, 1, 1, 0.52f));
    }

    // --- Taskbar & Dock Studio Tab ---
    if (tab_ == 3) {
        float viewTop = 64.0f;
        float viewBot = static_cast<float>(height_ - 12);
        rt_->PushAxisAlignedClip({mainL - 4.0f, viewTop, mainR + 4.0f, viewBot}, D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

        float cy = viewTop + 4.0f - tbScrollY_;
        auto addCtrlHit = [&](D2D1_RECT_F r, HitKind hk, int val) {
            if (r.bottom > viewTop && r.top < viewBot) hits_.push_back({r, hk, val});
        };

        // 1. Primary Mode Selector Banner
        float modeW = (mainR - mainL - 12.0f) * 0.5f;
        auto drawModeBtn = [&](int col, const wchar_t* title, const wchar_t* sub, bool sel, int val, D2D1_COLOR_F colTone) {
            D2D1_RECT_F r{mainL + col * (modeW + 12.0f), cy, mainL + col * (modeW + 12.0f) + modeW, cy + 54.0f};
            fillGradRect(r, 12.0f,
                         sel ? D2D1::ColorF(colTone.r, colTone.g, colTone.b, 0.22f) : D2D1::ColorF(1, 1, 1, isHov(r) ? 0.08f : 0.04f),
                         sel ? D2D1::ColorF(indigo.r, indigo.g, indigo.b, 0.14f) : D2D1::ColorF(1, 1, 1, 0.025f),
                         {r.left, r.top}, {r.right, r.bottom});
            strokeRR(r, 12.0f, sel ? colTone : D2D1::ColorF(1, 1, 1, 0.10f), sel ? 1.5f : 1.0f);
            drawTxt(title, fmtBody_, {r.left + 14, r.top + 8, r.right - 14, r.top + 29}, D2D1::ColorF(1, 1, 1, 0.98f));
            drawTxt(sub, fmtSmall_, {r.left + 14, r.top + 30, r.right - 14, r.bottom - 6}, sel ? colTone : D2D1::ColorF(1, 1, 1, 0.55f));
            addCtrlHit(r, HitKind::DockEnableMode, val);
        };
        drawModeBtn(0, L"Custom Interactive Dock (FluidicDock)", L"True shapes, split islands, Top/Left/Right edges & auto-hides Windows bar", settings_.dockEnabled, 1, mint);
        drawModeBtn(1, L"Windows Stock Taskbar", L"Uses native Windows 11 taskbar with Left/Center align & Search controls below", !settings_.dockEnabled, 0, cyan);
        cy += 64.0f;

        auto drawRowLabel = [&](const wchar_t* lbl) {
            drawTxt(lbl, fmtSmall_, {mainL, cy, mainL + 108.0f, cy + 28.0f}, cyan);
        };
        auto drawChip = [&](float& cx, const wchar_t* lbl, float w, bool sel, HitKind hk, int val, D2D1_COLOR_F col) {
            D2D1_RECT_F r{cx, cy, cx + w, cy + 28.0f};
            fillRR(r, 8.0f, sel ? D2D1::ColorF(col.r, col.g, col.b, 0.22f) : D2D1::ColorF(1, 1, 1, isHov(r) ? 0.10f : 0.045f));
            strokeRR(r, 8.0f, sel ? D2D1::ColorF(col.r, col.g, col.b, 0.80f) : D2D1::ColorF(1, 1, 1, 0.10f), 1.0f);
            drawTxt(lbl, fmtCenterBold_, r, sel ? D2D1::ColorF(1, 1, 1, 0.98f) : D2D1::ColorF(1, 1, 1, 0.70f));
            addCtrlHit(r, hk, val);
            cx += w + 6.0f;
        };

        // Row 1: Position + Icon Align
        drawRowLabel(L"EDGE & ALIGN");
        float cx = mainL + 108.0f;
        drawChip(cx, L"Bottom", 64, settings_.dockPosition == 0, HitKind::DockPosition, 0, cyan);
        drawChip(cx, L"Top", 52, settings_.dockPosition == 1, HitKind::DockPosition, 1, cyan);
        drawChip(cx, L"Left", 52, settings_.dockPosition == 2, HitKind::DockPosition, 2, cyan);
        drawChip(cx, L"Right", 56, settings_.dockPosition == 3, HitKind::DockPosition, 3, cyan);
        cx += 14.0f;
        drawChip(cx, L"Center", 64, settings_.dockAlign == 0, HitKind::DockAlign, 0, indigo);
        drawChip(cx, L"Start/Left", 78, settings_.dockAlign == 1, HitKind::DockAlign, 1, indigo);
        drawChip(cx, L"Spread", 64, settings_.dockAlign == 2, HitKind::DockAlign, 2, indigo);
        cy += 34.0f;

        // Row 2: Dock Shapes
        drawRowLabel(L"DOCK SHAPE");
        cx = mainL + 108.0f;
        drawChip(cx, L"Floating Pill", 96, settings_.dockShape == 0, HitKind::DockShape, 0, mint);
        drawChip(cx, L"Split Islands (3)", 116, settings_.dockShape == 1, HitKind::DockShape, 1, mint);
        drawChip(cx, L"macOS Dock", 92, settings_.dockShape == 2, HitKind::DockShape, 2, mint);
        drawChip(cx, L"Full Bar", 72, settings_.dockShape == 3, HitKind::DockShape, 3, mint);
        drawChip(cx, L"Icons Only", 84, settings_.dockShape == 4, HitKind::DockShape, 4, mint);
        drawChip(cx, L"Cyber Chamfer", 106, settings_.dockShape == 5, HitKind::DockShape, 5, mint);
        cy += 34.0f;

        // Row 3: Size, Corners, Hover Physics
        drawRowLabel(L"ICONS & HOVER");
        cx = mainL + 108.0f;
        drawChip(cx, L"S", 32, settings_.dockIconSize == 0, HitKind::DockIconSize, 0, cyan);
        drawChip(cx, L"M", 34, settings_.dockIconSize == 1, HitKind::DockIconSize, 1, cyan);
        drawChip(cx, L"L", 32, settings_.dockIconSize == 2, HitKind::DockIconSize, 2, cyan);
        cx += 10.0f;
        drawChip(cx, L"Sharp", 54, settings_.dockCorners == 0, HitKind::DockCorners, 0, indigo);
        drawChip(cx, L"Soft", 50, settings_.dockCorners == 1, HitKind::DockCorners, 1, indigo);
        drawChip(cx, L"Pill", 48, settings_.dockCorners == 2, HitKind::DockCorners, 2, indigo);
        cx += 10.0f;
        drawChip(cx, L"Zoom Wave", 84, settings_.dockHoverFx == 0, HitKind::DockHover, 0, mint);
        drawChip(cx, L"Bounce", 64, settings_.dockHoverFx == 1, HitKind::DockHover, 1, mint);
        drawChip(cx, L"Neon Halo", 78, settings_.dockHoverFx == 2, HitKind::DockHover, 2, mint);
        drawChip(cx, L"Subtle", 58, settings_.dockHoverFx == 3, HitKind::DockHover, 3, mint);
        cy += 34.0f;

        // Row 4: Opacity, Glow & Modules + Native Windows Controls
        drawRowLabel(L"SURFACE & BAR");
        cx = mainL + 108.0f;
        drawChip(cx, L"Light", 48, settings_.taskbarOpacity == 0, HitKind::TbOpacityMode, 0, indigo);
        drawChip(cx, L"Balanced", 66, settings_.taskbarOpacity == 1, HitKind::TbOpacityMode, 1, indigo);
        drawChip(cx, L"Rich", 44, settings_.taskbarOpacity == 2, HitKind::TbOpacityMode, 2, indigo);
        cx += 8.0f;
        drawChip(cx, settings_.taskbarGlow ? L"Rim Glow: ON" : L"Rim Glow: OFF", 96, settings_.taskbarGlow, HitKind::TbToggleGlow, 0, mint);
        drawChip(cx, settings_.dockShowSearch ? L"Search: ON" : L"Search: OFF", 82, settings_.dockShowSearch, HitKind::DockToggleSearch, 0, cyan);
        drawChip(cx, settings_.dockShowClock ? L"Clock: ON" : L"Clock: OFF", 76, settings_.dockShowClock, HitKind::DockToggleClock, 0, cyan);
        drawChip(cx, settings_.dockFollowVideo ? L"Video Color: ON" : L"Video Color: OFF", 104, settings_.dockFollowVideo, HitKind::DockToggleFollowVideo, 0, indigo);
        cy += 34.0f;

        // Row 5: Direct Native Windows 11 Stock Taskbar Controls
        drawRowLabel(L"WIN11 NATIVE");
        cx = mainL + 108.0f;
        drawChip(cx, L"Icons Left", 80, nativeAlign_ == 0, HitKind::NativeAlign, 0, D2D1::ColorF(0.98f, 0.72f, 0.25f, 1.0f));
        drawChip(cx, L"Icons Center", 92, nativeAlign_ == 1, HitKind::NativeAlign, 1, D2D1::ColorF(0.98f, 0.72f, 0.25f, 1.0f));
        cx += 10.0f;
        drawChip(cx, L"Search: Hide", 88, nativeSearch_ == 0, HitKind::NativeSearch, 0, cyan);
        drawChip(cx, L"Search: Icon", 88, nativeSearch_ == 1, HitKind::NativeSearch, 1, cyan);
        drawChip(cx, L"Search: Box", 84, nativeSearch_ == 2, HitKind::NativeSearch, 2, cyan);
        cx += 10.0f;
        drawChip(cx, nativeTaskView_ ? L"TaskView: ON" : L"TaskView: OFF", 98, nativeTaskView_, HitKind::NativeTaskView, 0, mint);
        cy += 34.0f;

        drawRowLabel(L"PARITY & JSON");
        cx = mainL + 108.0f;
        drawChip(cx, settings_.dockReserveSpace ? L"Reserve Workarea: ON" : L"Reserve Workarea: OFF", 148, settings_.dockReserveSpace, HitKind::DockToggleReserve, 0, mint);
        drawChip(cx, L"Edit theme.json", 114, false, HitKind::OpenThemeJson, 0, cyan);
        cy += 42.0f;

        drawTxt(L"THEMES (LIVE PREVIEW MATCHES YOUR SELECTED SHAPE & POSITION — SCROLL FOR ALL)", fmtSmall_, {mainL, cy, mainR, cy + 18}, cyan);
        cy += 24.0f;

        // Taskbar Themes Grid (dynamically sized from TaskbarStyler::StyleCount())
        int totalTb = TaskbarStyler::StyleCount();
        int cols = (width_ >= 1220) ? 4 : 3;
        int rows = (totalTb + cols - 1) / cols;
        float availW = mainR - mainL;
        float gap = 14.0f;
        float cw = (availW - gap * (cols - 1)) / static_cast<float>(cols);
        float ch = 152.0f;
        static std::wstring s_cachedThumb;
        static D2D1_COLOR_F s_cachedAdapt = cyan;
        std::wstring curThumbPath = ActiveThumbPath();
        if (curThumbPath != s_cachedThumb) {
            s_cachedThumb = curThumbPath;
            s_cachedAdapt = (settings_.shaderIndex % 3 == 0) ? cyan : ((settings_.shaderIndex % 3 == 1) ? D2D1::ColorF(0.68f, 0.38f, 0.98f, 1.0f) : mint);
            D2D1_COLOR_F p1{}, p2{};
            if (!curThumbPath.empty() && TaskbarStyler::SampleFilePalette(wic_.Get(), curThumbPath, p1, p2)) {
                s_cachedAdapt = p1;
            }
        }
        D2D1_COLOR_F adaptCol = s_cachedAdapt;

        for (int i = 0; i < totalTb; i++) {
            int col = i % cols;
            int row = i / cols;
            int cardKey = 900000 + i;
            float hv = cardHover_[cardKey];
            float x = mainL + col * (cw + gap);
            float y = cy + row * (ch + gap) - hv * 4.0f;
            if (y + ch < viewTop || y > viewBot) continue;

            D2D1_RECT_F cr{x, y, x + cw, y + ch};
            bool isAct = (settings_.taskbarStyle == i);
            TaskbarStyleInfo info = TaskbarStyler::GetStyleInfo(i);

            fillGradRect(cr, 13.0f,
                         D2D1::ColorF(0.088f + hv * 0.03f, 0.108f + hv * 0.03f, 0.158f + hv * 0.04f, 1.0f),
                         D2D1::ColorF(0.056f + hv * 0.02f, 0.070f + hv * 0.02f, 0.105f + hv * 0.03f, 1.0f),
                         {cr.left, cr.top}, {cr.left, cr.bottom});

            D2D1_RECT_F stage{cr.left + 8, cr.top + 8, cr.right - 8, cr.bottom - 48};
            fillGradRect(stage, 9.0f, D2D1::ColorF(0.09f, 0.14f, 0.25f, 1.0f),
                         D2D1::ColorF(0.18f, 0.09f, 0.24f, 1.0f), {stage.left, stage.top}, {stage.right, stage.bottom});

            TaskbarStyler::DrawStylePreview(rt_.Get(), d2d_.Get(), brush_.Get(), stage, i, settings_,
                                            static_cast<float>(animTime_), adaptCol);

            if (isAct) {
                D2D1_RECT_F actR{stage.left + 6, stage.top + 6, stage.left + 66, stage.top + 24};
                fillRR(actR, 6.0f, D2D1::ColorF(0.06f, 0.22f, 0.16f, 0.92f));
                strokeRR(actR, 6.0f, D2D1::ColorF(mint.r, mint.g, mint.b, 0.7f), 1.0f);
                drawTxt(L"ACTIVE", fmtMicro_, actR, mint);
            } else if (info.liquidGlass) {
                D2D1_RECT_F lgR{stage.right - 88, stage.top + 6, stage.right - 6, stage.top + 24};
                fillRR(lgR, 6.0f, D2D1::ColorF(0.82f, 0.32f, 0.72f, 0.28f));
                strokeRR(lgR, 6.0f, D2D1::ColorF(0.85f, 0.92f, 1.0f, 0.45f), 0.9f);
                drawTxt(L"SONG + WALL", fmtMicro_, lgR, D2D1::ColorF(0.95f, 0.98f, 1.0f, 0.96f));
            } else if (info.animated) {
                D2D1_RECT_F animR{stage.right - 68, stage.top + 6, stage.right - 6, stage.top + 24};
                fillRR(animR, 6.0f, D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.18f));
                drawTxt(L"ANIMATED", fmtMicro_, animR, cyan);
            }

            drawTxt(info.name, fmtBody_, {cr.left + 12, cr.bottom - 44, cr.right - 12, cr.bottom - 22}, D2D1::ColorF(1, 1, 1, 0.96f));
            drawTxt(info.subtitle, fmtSmall_, {cr.left + 12, cr.bottom - 23, cr.right - 12, cr.bottom - 6}, D2D1::ColorF(1, 1, 1, 0.55f));
            strokeRR(cr, 13.0f, isAct ? mint : (hv > 0.05f ? D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.35f + 0.5f * hv) : D2D1::ColorF(1, 1, 1, 0.08f)), isAct ? 1.5f : 1.0f);
            addCtrlHit(cr, HitKind::TbStyleSelect, i);
        }

        float maxContentH = (cy + tbScrollY_ - viewTop) + rows * (ch + gap) + 20.0f;
        float maxScroll = std::max(0.0f, maxContentH - (viewBot - viewTop));
        tbScrollY_ = std::clamp(tbScrollY_, 0.0f, maxScroll);

        rt_->PopAxisAlignedClip();

        if (toastAlpha_ > 0.02f && !toastText_.empty()) {
            float tw = std::min(520.0f, mainR - mainL - 40.0f);
            float tx = (mainL + mainR - tw) * 0.5f;
            float ty = static_cast<float>(height_ - 54) + (1.0f - toastAlpha_) * 10.0f;
            D2D1_RECT_F toastR{tx, ty, tx + tw, ty + 36};
            fillRR(toastR, 10.0f, D2D1::ColorF(0.06f, 0.08f, 0.13f, 0.96f * toastAlpha_));
            strokeRR(toastR, 10.0f, D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.65f * toastAlpha_), 1.2f);
            fillRR({toastR.left + 8, toastR.top + 8, toastR.left + 12, toastR.bottom - 8}, 2.0f, D2D1::ColorF(mint.r, mint.g, mint.b, toastAlpha_));
            drawTxt(toastText_, fmtCenterBold_, {toastR.left + 18, toastR.top, toastR.right - 12, toastR.bottom},
                    D2D1::ColorF(1, 1, 1, 0.96f * toastAlpha_));
        }

        rt_->EndDraw();
        return;
    }

    // --- Settings Tab ---
    if (tab_ == 4) {
        float y = 74.0f;
        drawTxt(L"SMART AUTO-PAUSE  (TRANSLUCENT TASKBAR & GPU SAVER)", fmtSmall_, {mainL, y, mainR, y + 20}, cyan);
        y += 26.0f;
        struct RuleOpt { const wchar_t* title; const wchar_t* desc; const wchar_t* tag; int val; } rules[] = {
            {L"Maximized, >= 95% Screen, or Fullscreen", L"Pauses rendering automatically when any app is maximized or covers >=95% of your monitor—ideal with TranslucentTB. Resumes instantly when minimized.", L"RECOMMENDED", 0},
            {L"Fullscreen Apps & Games Only", L"Pauses only when an exclusive or borderless app fills 100% of the display.", nullptr, 1},
            {L"Always Play (Never Pause)", L"Keeps live wallpaper rendering at full speed regardless of open windows.", nullptr, 2}
        };
        for (const auto& ro : rules) {
            D2D1_RECT_F rr{mainL, y, mainR, y + 68};
            bool sel = (settings_.pauseRule == ro.val);
            fillGradRect(rr, 13.0f,
                         sel ? D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.16f) : D2D1::ColorF(1, 1, 1, isHov(rr) ? 0.07f : 0.04f),
                         sel ? D2D1::ColorF(indigo.r, indigo.g, indigo.b, 0.10f) : D2D1::ColorF(1, 1, 1, isHov(rr) ? 0.05f : 0.03f),
                         {rr.left, rr.top}, {rr.right, rr.bottom});
            strokeRR(rr, 13.0f, sel ? D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.85f) : D2D1::ColorF(1, 1, 1, 0.10f), sel ? 1.4f : 1.0f);

            // Animated radio circle
            float rx = rr.left + 26.0f, ry = (rr.top + rr.bottom) * 0.5f;
            brush_->SetColor(sel ? cyan : D2D1::ColorF(1, 1, 1, 0.25f));
            rt_->DrawEllipse(D2D1::Ellipse({rx, ry}, 9.0f, 9.0f), brush_.Get(), 1.8f);
            if (sel) rt_->FillEllipse(D2D1::Ellipse({rx, ry}, 4.8f, 4.8f), brush_.Get());

            drawTxt(ro.title, fmtTitle_, {rr.left + 48, rr.top + 8, rr.right - 130, rr.top + 32}, D2D1::ColorF(1, 1, 1, 0.97f));
            if (ro.tag) {
                D2D1_RECT_F tr{rr.right - 116, rr.top + 10, rr.right - 14, rr.top + 28};
                fillRR(tr, 9.0f, D2D1::ColorF(mint.r, mint.g, mint.b, 0.18f));
                drawTxt(ro.tag, fmtMicro_, tr, mint);
            }
            drawTxt(ro.desc, fmtSmall_, {rr.left + 48, rr.top + 33, rr.right - 16, rr.bottom - 8}, D2D1::ColorF(1, 1, 1, 0.65f));
            hits_.push_back({rr, HitKind::SetPauseRule, ro.val});
            y += 78.0f;
        }

        y += 14.0f;
        drawTxt(L"SAFETY, AUDIO & SYSTEM", fmtSmall_, {mainL, y, mainR, y + 20}, cyan);
        y += 26.0f;
        float bw = (mainR - mainL - 14.0f) / 2.0f;
        auto drawSwitchTile = [&](int idx, const wchar_t* title, const wchar_t* state, float animVal,
                                  D2D1_COLOR_F activeCol, HitKind hk, bool isSwitch = true) {
            int col = idx % 2;
            int row = idx / 2;
            float tx = mainL + col * (bw + 14.0f);
            float ty = y + row * 78.0f;
            D2D1_RECT_F r{tx, ty, tx + bw, ty + 68.0f};
            bool on = (animVal > 0.5f);
            fillRR(r, 13.0f, D2D1::ColorF(1, 1, 1, isHov(r) ? 0.08f : 0.042f));
            strokeRR(r, 13.0f, on ? D2D1::ColorF(activeCol.r, activeCol.g, activeCol.b, 0.50f) : D2D1::ColorF(1, 1, 1, 0.10f), 1.0f);
            drawTxt(title, fmtBody_, {r.left + 16, r.top + 10, r.right - 76, r.top + 34}, D2D1::ColorF(1, 1, 1, 0.95f));
            drawTxt(state, fmtSmall_, {r.left + 16, r.top + 35, r.right - 76, r.bottom - 10}, on ? activeCol : D2D1::ColorF(1, 1, 1, 0.55f));
            if (isSwitch) {
                D2D1_RECT_F trk{r.right - 60, r.top + 22, r.right - 16, r.top + 46};
                fillRR(trk, 12.0f, D2D1::ColorF(
                    0.18f + (activeCol.r - 0.18f) * animVal,
                    0.22f + (activeCol.g - 0.22f) * animVal,
                    0.30f + (activeCol.b - 0.30f) * animVal, 0.95f));
                float kx = trk.left + 12.0f + animVal * 20.0f;
                float ky = (trk.top + trk.bottom) * 0.5f;
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.98f));
                rt_->FillEllipse(D2D1::Ellipse({kx, ky}, 8.5f, 8.5f), brush_.Get());
            } else {
                D2D1_RECT_F openPill{r.right - 70, r.top + 20, r.right - 16, r.top + 48};
                fillRR(openPill, 8.0f, D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.18f));
                drawTxt(L"Open ->", fmtCenterBold_, openPill, cyan);
            }
            hits_.push_back({r, hk, 0});
        };
        drawSwitchTile(0, L"Video Wallpaper Sound", settings_.muteAudio ? L"Muted (Recommended)" : L"Audio Enabled", switchMuteAnim_, mint, HitKind::ToggleMute);
        drawSwitchTile(1, L"Allow NSFW Wallpapers", settings_.allowNsfw ? L"Enabled (NSFW category visible)" : L"Hidden (Adult allowed, NSFW hidden)", switchNsfwAnim_, crimson, HitKind::ToggleNsfw);
        drawSwitchTile(2, L"Run at Windows Startup", settings_.launchAtLogin ? L"Enabled (Starts minimized behind icons)" : L"Disabled", switchAutoAnim_, cyan, HitKind::ToggleAutostart);
        drawSwitchTile(3, L"Wallpaper Library Folder", L"%LOCALAPPDATA%\\FluidicWall\\Library", 1.0f, cyan, HitKind::OpenLibFolder, false);

        y += 164.0f;
        D2D1_RECT_F diag{mainL, y, mainR, y + 40};
        fillRR(diag, 10.0f, D2D1::ColorF(1, 1, 1, 0.03f));
        strokeRR(diag, 10.0f, D2D1::ColorF(1, 1, 1, 0.07f), 1.0f);
        drawTxt(L"Engine: Pure Native D3D11 + Media Foundation DXGI  ·  Drag & drop any .mp4, .mkv, .gif, .png, .hlsl directly onto this window",
                fmtSmall_, {diag.left + 14, diag.top, diag.right - 14, diag.bottom}, D2D1::ColorF(1, 1, 1, 0.55f));

        rt_->EndDraw();
        return;
    }

    // --- Quick-Filter Category Ribbon (Store tab only) ---
    float gridTop = TOPBAR_H + 4.0f;
    if (tab_ == 2) {
        gridTop += QUICKBAR_H;
        struct QChip { const char* cat; const wchar_t* label; bool warn; };
        std::vector<QChip> chips = {
            {"", L"All", false},
            {"Anime", L"Anime", false},
            {"Fantasy", L"Fantasy", false},
            {"Game", L"Gaming", false},
            {"Abstract", L"Abstract", false},
            {"Space", L"Space", false},
            {"Landscape", L"Landscape", false},
            {"Adult", L"Adult", false}
        };
        if (settings_.allowNsfw) chips.push_back({"NSFW", L"NSFW", true});

        float qx = mainL;
        float qy = TOPBAR_H - 2.0f;
        std::string activeCatName = (catIndex_ > 0 && catIndex_ <= static_cast<int>(categories_.size()))
                                  ? categories_[catIndex_ - 1].name : "";
        for (const auto& chp : chips) {
            float pw = 24.0f + static_cast<float>(wcslen(chp.label)) * 7.5f;
            if (qx + pw > mainR) break;
            bool act = (chp.cat[0] == '\0') ? (catIndex_ == 0) : (_stricmp(activeCatName.c_str(), chp.cat) == 0);
            D2D1_RECT_F pr{qx, qy, qx + pw, qy + 28.0f};
            D2D1_COLOR_F col = chp.warn ? crimson : cyan;
            fillRR(pr, 14.0f, act ? D2D1::ColorF(col.r, col.g, col.b, 0.24f) : D2D1::ColorF(1, 1, 1, isHov(pr) ? 0.11f : 0.05f));
            strokeRR(pr, 14.0f, act ? D2D1::ColorF(col.r, col.g, col.b, 0.78f) : D2D1::ColorF(1, 1, 1, 0.09f), 1.0f);
            drawTxt(chp.label, fmtCenterBold_, pr, act ? D2D1::ColorF(1, 1, 1, 0.98f) : D2D1::ColorF(1, 1, 1, 0.72f));
            hits_.push_back({pr, HitKind::QuickCat, 0, chp.cat});
            qx += pw + 8.0f;
        }
    }

    // --- Responsive Card Grid ---
    int cols = (width_ >= 1480) ? 5 : ((width_ >= 1180) ? 4 : 3);
    int rows = (height_ >= 820) ? 4 : 3;
    int perPage = cols * rows;

    size_t totalItems = (tab_ == 2) ? filteredStore_.size() : filteredLocal_.size();
    int totalPages = std::max(1, static_cast<int>((totalItems + perPage - 1) / perPage));
    if (page_ >= totalPages) page_ = totalPages - 1;
    size_t start = static_cast<size_t>(page_) * perPage;
    size_t end = std::min(start + perPage, totalItems);

    float availW = mainR - mainL;
    float availH = static_cast<float>(height_) - gridTop - FOOTER_H - 12.0f;
    float gap = 14.0f;
    float cw = (availW - gap * (cols - 1)) / static_cast<float>(cols);
    float ch = (availH - gap * (rows - 1)) / static_cast<float>(rows);

    for (size_t idx = start; idx < end; idx++) {
        size_t posInPage = idx - start;
        int col = static_cast<int>(posInPage % cols);
        int row = static_cast<int>(posInPage / cols);
        int cardKey = (tab_ * 100000) + static_cast<int>(idx);
        float hv = cardHover_[cardKey];

        float stagger = std::clamp((contentFade_ - static_cast<float>(posInPage) * 0.025f) * 1.45f, 0.0f, 1.0f);
        float slideY = (1.0f - stagger) * 16.0f;

        float x = mainL + col * (cw + gap);
        float y = gridTop + row * (ch + gap) - hv * 5.0f + slideY;
        D2D1_RECT_F cr{x, y, x + cw, y + ch};

        // Soft drop shadow beneath elevated card
        fillRR({cr.left + 2, cr.top + 5, cr.right + 2, cr.bottom + 7 + hv * 3.0f}, 15.0f,
               D2D1::ColorF(0, 0, 0, (0.28f + hv * 0.28f) * stagger));

        // Card container with subtle top specular gradient
        fillGradRect(cr, 14.0f,
                     D2D1::ColorF(0.088f + hv * 0.032f, 0.108f + hv * 0.035f, 0.158f + hv * 0.045f, stagger),
                     D2D1::ColorF(0.058f + hv * 0.020f, 0.072f + hv * 0.022f, 0.108f + hv * 0.028f, stagger),
                     {cr.left, cr.top}, {cr.left, cr.bottom});

        D2D1_RECT_F thumbR{cr.left + 8, cr.top + 8, cr.right - 8, cr.bottom - 50};
        bool isAct = false;

        auto drawShimmer = [&]() {
            fillRR(thumbR, 10.0f, D2D1::ColorF(1, 1, 1, 0.05f * stagger));
            float phase = static_cast<float>(std::fmod(animTime_ * 0.85 + col * 0.12, 1.4)) - 0.2f;
            float w = thumbR.right - thumbR.left;
            D2D1_GRADIENT_STOP stops[3] = {
                {0.0f, D2D1::ColorF(1, 1, 1, 0.0f)},
                {0.5f, D2D1::ColorF(1, 1, 1, 0.09f * stagger)},
                {1.0f, D2D1::ColorF(1, 1, 1, 0.0f)}
            };
            ComPtr<ID2D1GradientStopCollection> sc;
            if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 3, sc.Put()))) {
                ComPtr<ID2D1LinearGradientBrush> lg;
                float x0 = thumbR.left + (phase - 0.3f) * w;
                float x1 = thumbR.left + (phase + 0.3f) * w;
                if (SUCCEEDED(rt_->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({x0, thumbR.top}, {x1, thumbR.bottom}), sc.Get(), lg.Put()))) {
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(thumbR, 10.0f, 10.0f), lg.Get());
                }
            }
        };

        if (tab_ == 2) {
            int sIdx = static_cast<int>(filteredStore_[idx]);
            const auto& e = storeEntries_[sIdx];
            std::wstring key = L"store:" + Utf8ToWide(e.id);
            std::wstring tp;
            {
                std::lock_guard<std::mutex> lk(thumbMu_);
                auto it = thumbPaths_.find(key);
                if (it != thumbPaths_.end()) tp = it->second;
            }
            if (ID2D1Bitmap* bmp = loadThumbBmp(tp)) {
                drawCoverRoundedBitmap(bmp, thumbR, 10.0f, 1.0f + hv * 0.055f, stagger);
                // Bottom vignette scrim inside rounded thumb
                D2D1_RECT_F scrim{thumbR.left, thumbR.bottom - (thumbR.bottom - thumbR.top) * 0.42f, thumbR.right, thumbR.bottom};
                fillGradRect(scrim, 10.0f, D2D1::ColorF(0, 0, 0, 0.0f), D2D1::ColorF(0.03f, 0.04f, 0.08f, 0.72f * stagger),
                             {scrim.left, scrim.top}, {scrim.left, scrim.bottom});
            } else {
                drawShimmer();
                drawTxt(L"Loading preview...", fmtCenter_, thumbR, D2D1::ColorF(1, 1, 1, 0.36f * stagger));
            }

            std::wstring idLow = Utf8ToWide(e.id);
            for (auto& c : idLow) c = towlower(c);
            bool alreadyInstalled = (installedByTitle_.count(idLow) > 0);

            if (busyDownloading_ && downloadingStoreIdx_ == sIdx) {
                fillRR(thumbR, 10.0f, D2D1::ColorF(0.02f, 0.03f, 0.07f, 0.84f));
                float pct = (dlTotal_ > 0) ? std::clamp(static_cast<float>(dlBytes_) / static_cast<float>(dlTotal_), 0.02f, 1.0f)
                                           : static_cast<float>(std::fmod(animTime_ * 0.65, 1.0));
                D2D1_RECT_F barBg{thumbR.left + 16, (thumbR.top + thumbR.bottom) * 0.5f + 6, thumbR.right - 16, (thumbR.top + thumbR.bottom) * 0.5f + 14};
                fillRR(barBg, 4.0f, D2D1::ColorF(1, 1, 1, 0.16f));
                fillGradRect({barBg.left, barBg.top, barBg.left + (barBg.right - barBg.left) * pct, barBg.bottom}, 4.0f,
                             cyan, indigo, {barBg.left, barBg.top}, {barBg.right, barBg.bottom});
                wchar_t progTxt[64];
                if (dlTotal_ > 0) {
                    swprintf_s(progTxt, L"%.1f / %.1f MB (%.0f%%)", dlBytes_ / (1024.0 * 1024.0), dlTotal_ / (1024.0 * 1024.0), pct * 100.0f);
                } else {
                    swprintf_s(progTxt, L"Downloading %.1f MB...", dlBytes_ / (1024.0 * 1024.0));
                }
                drawTxt(progTxt, fmtCenterBold_, {thumbR.left + 8, thumbR.top + 8, thumbR.right - 8, barBg.top - 4}, D2D1::ColorF(1, 1, 1, 0.96f));
            } else {
                if (e.isNsfw && settings_.allowNsfw) {
                    D2D1_RECT_F nsfwBadge{thumbR.left + 8, thumbR.top + 8, thumbR.left + 54, thumbR.top + 27};
                    fillRR(nsfwBadge, 6.0f, D2D1::ColorF(0.76f, 0.14f, 0.28f, 0.92f * stagger));
                    drawTxt(L"NSFW", fmtMicro_, nsfwBadge, D2D1::ColorF(1, 1, 1, 0.98f * stagger));
                }
                if (alreadyInstalled) {
                    D2D1_RECT_F instR{thumbR.right - 82, thumbR.top + 8, thumbR.right - 8, thumbR.top + 27};
                    fillRR(instR, 6.0f, D2D1::ColorF(0.10f, 0.45f, 0.28f, 0.90f * stagger));
                    drawTxt(L"INSTALLED", fmtMicro_, instR, mint);
                } else if (hv > 0.2f) {
                    D2D1_RECT_F cta{thumbR.right - 86, thumbR.bottom - 30, thumbR.right - 8, thumbR.bottom - 8};
                    fillRR(cta, 7.0f, D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.92f * hv));
                    drawTxt(L"Download", fmtMicro_, cta, D2D1::ColorF(0.03f, 0.05f, 0.09f, 1.0f));
                }
            }

            drawTxt(e.title, fmtBody_, {cr.left + 12, cr.bottom - 46, cr.right - 12, cr.bottom - 24}, D2D1::ColorF(1, 1, 1, 0.96f * stagger));
            drawTxt(alreadyInstalled ? (Utf8ToWide(e.category) + L" · Click to Apply") : (Utf8ToWide(e.category) + L" · Free Download"),
                    fmtSmall_, {cr.left + 12, cr.bottom - 24, cr.right - 12, cr.bottom - 6},
                    alreadyInstalled ? D2D1::ColorF(mint.r, mint.g, mint.b, 0.88f * stagger)
                                     : D2D1::ColorF(cyan.r, cyan.g, cyan.b, (0.70f + hv * 0.28f) * stagger));
            hits_.push_back({cr, HitKind::Card, sIdx});
        } else {
            int lIdx = static_cast<int>(filteredLocal_[idx]);
            const auto& w = localItems_[lIdx];
            isAct = IsCardActive(w);

            std::wstring tp = w.thumbPath;
            if (tp.empty() && w.kind == WallpaperKind::Video) {
                std::lock_guard<std::mutex> lk(thumbMu_);
                auto it = thumbPaths_.find(L"loc:" + w.path);
                if (it != thumbPaths_.end()) tp = it->second;
            }

            if (ID2D1Bitmap* bmp = loadThumbBmp(tp)) {
                drawCoverRoundedBitmap(bmp, thumbR, 10.0f, 1.0f + hv * 0.055f, stagger);
                D2D1_RECT_F scrim{thumbR.left, thumbR.bottom - (thumbR.bottom - thumbR.top) * 0.42f, thumbR.right, thumbR.bottom};
                fillGradRect(scrim, 10.0f, D2D1::ColorF(0, 0, 0, 0.0f), D2D1::ColorF(0.03f, 0.04f, 0.08f, 0.72f * stagger),
                             {scrim.left, scrim.top}, {scrim.left, scrim.bottom});
            } else {
                drawShimmer();
                const wchar_t* kFallback = (w.kind == WallpaperKind::Web) ? L"HTML5 / Web"
                                       : ((w.kind == WallpaperKind::Video) ? L"HD Video" : L"GPU Shader");
                drawTxt(kFallback, fmtCenterBold_, thumbR, D2D1::ColorF(1, 1, 1, 0.65f * stagger));
            }

            if (isAct) {
                D2D1_RECT_F actR{thumbR.left + 8, thumbR.top + 8, thumbR.left + 68, thumbR.top + 27};
                fillRR(actR, 6.0f, D2D1::ColorF(0.06f, 0.22f, 0.16f, 0.92f));
                strokeRR(actR, 6.0f, D2D1::ColorF(mint.r, mint.g, mint.b, 0.7f), 1.0f);
                drawTxt(L"ACTIVE", fmtMicro_, actR, mint);
            } else if (hv > 0.2f) {
                D2D1_RECT_F cta{thumbR.right - 68, thumbR.bottom - 30, thumbR.right - 8, thumbR.bottom - 8};
                fillRR(cta, 7.0f, D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.92f * hv));
                drawTxt(L"Apply", fmtMicro_, cta, D2D1::ColorF(0.03f, 0.05f, 0.09f, 1.0f));
            }
            bool canDelete = (tab_ == 1 && w.id.rfind(L"builtin:", 0) != 0);
            if (canDelete) {
                D2D1_RECT_F delR{thumbR.right - 64, thumbR.top + 8, thumbR.right - 8, thumbR.top + 27};
                bool delHov = isHov(delR);
                fillRR(delR, 6.0f, D2D1::ColorF(0.76f, 0.16f, 0.24f, delHov ? 0.96f : (0.52f + hv * 0.30f)));
                strokeRR(delR, 6.0f, D2D1::ColorF(1.0f, 0.45f, 0.50f, delHov ? 0.85f : 0.35f), 1.0f);
                drawTxt(L"Delete", fmtMicro_, delR, D2D1::ColorF(1, 1, 1, 0.96f * stagger));
            }

            drawTxt(w.title, fmtBody_, {cr.left + 12, cr.bottom - 46, cr.right - 12, cr.bottom - 24}, D2D1::ColorF(1, 1, 1, 0.96f * stagger));
            drawTxt(w.author, fmtSmall_, {cr.left + 12, cr.bottom - 24, cr.right - 12, cr.bottom - 6}, D2D1::ColorF(1, 1, 1, 0.58f * stagger));
            hits_.push_back({cr, HitKind::Card, lIdx});
            if (canDelete) {
                D2D1_RECT_F delR{thumbR.right - 64, thumbR.top + 8, thumbR.right - 8, thumbR.top + 27};
                hits_.push_back({delR, HitKind::CardDelete, lIdx});
            }
        }

        // Crisp glowing card border
        D2D1_COLOR_F borderC = isAct ? mint : (hv > 0.05f ? D2D1::ColorF(cyan.r, cyan.g, cyan.b, (0.20f + 0.65f * hv) * stagger)
                                                        : D2D1::ColorF(1, 1, 1, 0.08f * stagger));
        strokeRR(cr, 14.0f, borderC, (isAct || hv > 0.35f) ? 1.5f : 1.0f);
    }

    if (totalItems == 0) {
        drawTxt(storeLoading_ ? L"Loading wallpapers from Store..." : L"No wallpapers match your current search or category.",
                fmtCenter_, {mainL, 180, mainR, 340}, D2D1::ColorF(1, 1, 1, 0.52f));
    }

    // --- Toast Notification Banner ---
    if (toastAlpha_ > 0.02f && !toastText_.empty()) {
        float tw = std::min(520.0f, mainR - mainL - 40.0f);
        float tx = (mainL + mainR - tw) * 0.5f;
        float ty = static_cast<float>(height_ - FOOTER_H - 46) + (1.0f - toastAlpha_) * 10.0f;
        D2D1_RECT_F toastR{tx, ty, tx + tw, ty + 36};
        fillRR(toastR, 10.0f, D2D1::ColorF(0.06f, 0.08f, 0.13f, 0.96f * toastAlpha_));
        strokeRR(toastR, 10.0f, D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.65f * toastAlpha_), 1.2f);
        fillRR({toastR.left + 8, toastR.top + 8, toastR.left + 12, toastR.bottom - 8}, 2.0f, D2D1::ColorF(mint.r, mint.g, mint.b, toastAlpha_));
        drawTxt(toastText_, fmtCenterBold_, {toastR.left + 18, toastR.top, toastR.right - 12, toastR.bottom},
                D2D1::ColorF(1, 1, 1, 0.96f * toastAlpha_));
    }

    // --- Footer Bar ---
    float fy = static_cast<float>(height_ - FOOTER_H + 10);
    brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.06f));
    rt_->DrawLine({mainL, fy - 10}, {mainR, fy - 10}, brush_.Get(), 1.0f);

    D2D1_RECT_F prevR{mainL, fy, mainL + 80, fy + 32};
    D2D1_RECT_F nextR{mainL + 162, fy, mainL + 242, fy + 32};
    fillRR(prevR, 9.0f, D2D1::ColorF(1, 1, 1, isHov(prevR) ? 0.14f : 0.065f));
    fillRR(nextR, 9.0f, D2D1::ColorF(1, 1, 1, isHov(nextR) ? 0.14f : 0.065f));
    strokeRR(prevR, 9.0f, D2D1::ColorF(1, 1, 1, 0.09f), 1.0f);
    strokeRR(nextR, 9.0f, D2D1::ColorF(1, 1, 1, 0.09f), 1.0f);
    drawTxt(L"< Prev", fmtCenter_, prevR, D2D1::ColorF(1, 1, 1, page_ > 0 ? 0.92f : 0.35f));
    drawTxt(L"Next >", fmtCenter_, nextR, D2D1::ColorF(1, 1, 1, (page_ + 1 < totalPages) ? 0.92f : 0.35f));
    hits_.push_back({prevR, HitKind::PrevPage, 0});
    hits_.push_back({nextR, HitKind::NextPage, 0});

    wchar_t pBuf[32];
    swprintf_s(pBuf, L"%d / %d", page_ + 1, totalPages);
    drawTxt(pBuf, fmtCenterBold_, {mainL + 84, fy, mainL + 158, fy + 32}, D2D1::ColorF(1, 1, 1, 0.85f));

    if (tab_ == 2) {
        D2D1_RECT_F refR{mainR - 134, fy, mainR, fy + 32};
        fillRR(refR, 9.0f, D2D1::ColorF(1, 1, 1, isHov(refR) ? 0.14f : 0.065f));
        strokeRR(refR, 9.0f, D2D1::ColorF(1, 1, 1, 0.09f), 1.0f);
        drawTxt(L"Refresh Store", fmtCenter_, refR, D2D1::ColorF(1, 1, 1, 0.92f));
        hits_.push_back({refR, HitKind::RefreshStore, 0});
    }

    float stRight = (tab_ == 2) ? (mainR - 148) : mainR;
    brush_->SetColor(busyDownloading_ ? cyan : mint);
    rt_->FillEllipse(D2D1::Ellipse({mainL + 260, fy + 16}, 3.5f, 3.5f), brush_.Get());
    drawTxt(statusText_, fmtSmall_, {mainL + 272, fy, stRight, fy + 32}, D2D1::ColorF(1, 1, 1, 0.72f));

    // --- Animated Category Dropdown Overlay (with Scrollbar) ---
    if (catDropAnim_ > 0.02f && tab_ == 2) {
        float dropW = 264.0f;
        float dropR = mainR - 168;
        float dropL = dropR - dropW;
        float dropT = 56.0f;
        int maxVisible = 11;
        int totalCats = static_cast<int>(categories_.size()) + 1;
        float dropH = std::min(totalCats, maxVisible) * 30.0f * catDropAnim_ + 14.0f;

        D2D1_RECT_F box{dropL, dropT, dropR, dropT + dropH};
        fillRR({box.left - 2, box.top + 2, box.right + 2, box.bottom + 10}, 13.0f, D2D1::ColorF(0, 0, 0, 0.55f * catDropAnim_));
        fillRR(box, 13.0f, D2D1::ColorF(0.065f, 0.082f, 0.125f, 0.98f * catDropAnim_));
        strokeRR(box, 13.0f, D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.55f * catDropAnim_), 1.2f);

        if (catDropAnim_ > 0.45f) {
            bool hasScroll = (totalCats > maxVisible);
            float rightPad = hasScroll ? 16.0f : 6.0f;
            for (int row = 0; row < maxVisible && (catScrollOffset_ + row) < totalCats; row++) {
                int idx = catScrollOffset_ + row;
                D2D1_RECT_F ir{box.left + 6, box.top + 7 + row * 30.0f, box.right - rightPad, box.top + 35 + row * 30.0f};
                bool sel = (idx == catIndex_);
                if (sel) fillRR(ir, 8.0f, D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.24f));
                else if (isHov(ir)) fillRR(ir, 8.0f, D2D1::ColorF(1, 1, 1, 0.08f));

                std::wstring name = (idx == 0) ? L"All Categories" : Utf8ToWide(categories_[idx - 1].name);
                size_t cnt = (idx == 0) ? visibleStoreCount_ : static_cast<size_t>(categories_[idx - 1].count);
                wchar_t cntTxt[16];
                swprintf_s(cntTxt, L"%zu", cnt);

                bool isNsfwRow = (idx > 0 && categories_[idx - 1].name == "NSFW");
                D2D1_COLOR_F rowCol = isNsfwRow ? crimson : (sel ? cyan : D2D1::ColorF(1, 1, 1, 0.88f));
                drawTxt(name, fmtSmall_, {ir.left + 10, ir.top, ir.right - 46, ir.bottom}, rowCol);
                drawTxt(cntTxt, fmtSmall_, {ir.right - 44, ir.top, ir.right - 6, ir.bottom}, D2D1::ColorF(1, 1, 1, 0.48f));
                hits_.push_back({ir, HitKind::CatOption, idx});
            }
            if (hasScroll) {
                float trackTop = box.top + 10.0f;
                float trackH = dropH - 20.0f;
                fillRR({box.right - 9, trackTop, box.right - 5, trackTop + trackH}, 2.0f, D2D1::ColorF(1, 1, 1, 0.08f));
                float thumbFrac = static_cast<float>(maxVisible) / static_cast<float>(totalCats);
                float posFrac = static_cast<float>(catScrollOffset_) / static_cast<float>(totalCats - maxVisible);
                float th = std::max(24.0f, trackH * thumbFrac);
                float ty = trackTop + (trackH - th) * posFrac;
                fillRR({box.right - 9, ty, box.right - 5, ty + th}, 2.0f, D2D1::ColorF(cyan.r, cyan.g, cyan.b, 0.65f));
            }
        }
    }

    rt_->EndDraw();
}

LRESULT CALLBACK GalleryWindow::WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    GalleryWindow* g = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        g = static_cast<GalleryWindow*>(cs->lpCreateParams);
        g->hwnd_ = hwnd;
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(g));
    } else {
        g = reinterpret_cast<GalleryWindow*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return g ? g->WndProc(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT GalleryWindow::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    switch (msg) {
        case WM_GETMINMAXINFO: {
            auto* mmi = reinterpret_cast<MINMAXINFO*>(lp);
            mmi->ptMinTrackSize.x = 840;
            mmi->ptMinTrackSize.y = 560;
            return 0;
        }
        case WM_TIMER:
            if (wp == TIMER_GALLERY_ANIM) TickAnimations();
            return 0;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            Paint();
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_SIZE:
            LayoutControls();
            InvalidateRect(hwnd, nullptr, FALSE);
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_F11) { ToggleFullscreen(); return 0; }
            if (wp == VK_ESCAPE) {
                if (catDropdownOpen_) {
                    catDropdownOpen_ = false;
                    if (!animTimerOn_) { SetTimer(hwnd, TIMER_GALLERY_ANIM, 16, nullptr); animTimerOn_ = true; }
                    return 0;
                }
                if (isBorderlessFs_) { ToggleFullscreen(); return 0; }
            }
            if ((wp == 'F' || wp == 'f') && (GetKeyState(VK_CONTROL) & 0x8000) && searchEdit_ && tab_ < 3) {
                SetFocus(searchEdit_);
                return 0;
            }
            if (wp == VK_LEFT || wp == VK_RIGHT) {
                int cols = (width_ >= 1480) ? 5 : ((width_ >= 1180) ? 4 : 3);
                int rows = (height_ >= 820) ? 4 : 3;
                int perPage = cols * rows;
                size_t totalItems = (tab_ == 2) ? filteredStore_.size() : filteredLocal_.size();
                int totalPages = std::max(1, static_cast<int>((totalItems + perPage - 1) / perPage));
                if (wp == VK_LEFT && page_ > 0) { page_--; contentFade_ = 0.0f; EnsureVisibleThumbnails(); }
                else if (wp == VK_RIGHT && page_ + 1 < totalPages) { page_++; contentFade_ = 0.0f; EnsureVisibleThumbnails(); }
                if (!animTimerOn_) { SetTimer(hwnd, TIMER_GALLERY_ANIM, 16, nullptr); animTimerOn_ = true; }
                return 0;
            }
            break;
        case WM_DROPFILES: {
            HDROP hd = reinterpret_cast<HDROP>(wp);
            wchar_t filePath[MAX_PATH] = {};
            if (DragQueryFileW(hd, 0, filePath, MAX_PATH)) {
                ApplyDroppedFile(filePath);
            }
            DragFinish(hd);
            return 0;
        }
        case WM_MOUSEMOVE: {
            mouseDip_ = {static_cast<float>(GET_X_LPARAM(lp)) / dpi_, static_cast<float>(GET_Y_LPARAM(lp)) / dpi_};
            if (!animTimerOn_) { SetTimer(hwnd, TIMER_GALLERY_ANIM, 16, nullptr); animTimerOn_ = true; }
            return 0;
        }
        case WM_CTLCOLOREDIT: {
            HDC hdc = reinterpret_cast<HDC>(wp);
            SetTextColor(hdc, RGB(240, 244, 252));
            SetBkColor(hdc, RGB(16, 21, 32));
            return reinterpret_cast<LRESULT>(darkEditBg_);
        }
        case WM_COMMAND:
            if (LOWORD(wp) == ID_SEARCH_EDIT && HIWORD(wp) == EN_CHANGE) {
                wchar_t buf[128] = {};
                GetWindowTextW(searchEdit_, buf, 128);
                searchQuery_ = buf;
                RebuildFiltered();
                if (!animTimerOn_) { SetTimer(hwnd, TIMER_GALLERY_ANIM, 16, nullptr); animTimerOn_ = true; }
            }
            return 0;
        case WM_MOUSEWHEEL: {
            short d = GET_WHEEL_DELTA_WPARAM(wp);
            if (tab_ == 3) {
                tbScrollY_ = std::max(0.0f, tbScrollY_ - (d > 0 ? 48.0f : -48.0f));
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            if (catDropdownOpen_ && tab_ == 2) {
                int totalCats = static_cast<int>(categories_.size()) + 1;
                int maxOff = std::max(0, totalCats - 11);
                catScrollOffset_ = std::clamp(catScrollOffset_ + (d < 0 ? 2 : -2), 0, maxOff);
                InvalidateRect(hwnd, nullptr, FALSE);
                return 0;
            }
            int cols = (width_ >= 1480) ? 5 : ((width_ >= 1180) ? 4 : 3);
            int rows = (height_ >= 820) ? 4 : 3;
            int perPage = cols * rows;
            size_t totalItems = (tab_ == 2) ? filteredStore_.size() : filteredLocal_.size();
            int totalPages = std::max(1, static_cast<int>((totalItems + perPage - 1) / perPage));
            if (d < 0 && page_ + 1 < totalPages) { page_++; contentFade_ = 0.0f; EnsureVisibleThumbnails(); }
            else if (d > 0 && page_ > 0) { page_--; contentFade_ = 0.0f; EnsureVisibleThumbnails(); }
            if (!animTimerOn_) { SetTimer(hwnd, TIMER_GALLERY_ANIM, 16, nullptr); animTimerOn_ = true; }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float x = static_cast<float>(GET_X_LPARAM(lp)) / dpi_;
            float y = static_cast<float>(GET_Y_LPARAM(lp)) / dpi_;
            bool hitAny = false;
            for (auto it = hits_.rbegin(); it != hits_.rend(); ++it) {
                if (x >= it->r.left && x <= it->r.right && y >= it->r.top && y <= it->r.bottom) {
                    hitAny = true;
                    switch (it->kind) {
                        case HitKind::NavTab:
                            catDropdownOpen_ = false;
                            tab_ = it->val;
                            if (tab_ == 1 || tab_ == 2) {
                                localItems_ = store_.ScanLocalAndBuiltin();
                                RefreshInstalledIndex();
                            }
                            if (tab_ == 3) {
                                tbRunning_ = TaskbarStyler::IsTranslucentTbRunning();
                                nativeAlign_ = TaskbarStyler::GetNativeTaskbarAlign();
                                nativeSearch_ = TaskbarStyler::GetNativeSearchMode();
                                nativeTaskView_ = TaskbarStyler::GetNativeTaskView();
                            }
                            LayoutControls();
                            RebuildFiltered();
                            break;
                        case HitKind::Card:
                            if (catDropdownOpen_) { catDropdownOpen_ = false; break; }
                            if (tab_ == 2) StartStoreDownload(static_cast<size_t>(it->val));
                            else if (static_cast<size_t>(it->val) < localItems_.size()) {
                                if (onApply_) onApply_(localItems_[it->val]);
                                ShowToast(L"Applied: " + localItems_[it->val].title);
                                statusText_ = L"Applied: " + localItems_[it->val].title;
                            }
                            break;
                        case HitKind::CardDelete:
                            if (static_cast<size_t>(it->val) < localItems_.size()) {
                                const LocalWallpaper target = localItems_[it->val];
                                if (!target.thumbPath.empty()) {
                                    thumbBitmaps_.erase(target.thumbPath);
                                    thumbOrder_.erase(std::remove(thumbOrder_.begin(), thumbOrder_.end(), target.thumbPath), thumbOrder_.end());
                                }
                                bool ok = onDelete_ ? onDelete_(target) : store_.DeleteLocalWallpaper(target);
                                if (ok) {
                                    localItems_ = store_.ScanLocalAndBuiltin();
                                    RefreshInstalledIndex();
                                    RebuildFiltered();
                                    ShowToast(L"Deleted: " + target.title);
                                    statusText_ = L"Deleted: " + target.title;
                                } else {
                                    ShowToast(L"Could not delete file (in use or protected)");
                                }
                            }
                            break;
                        case HitKind::PrevPage:
                            if (page_ > 0) { page_--; contentFade_ = 0.0f; EnsureVisibleThumbnails(); }
                            break;
                        case HitKind::NextPage: {
                            int cols = (width_ >= 1480) ? 5 : ((width_ >= 1180) ? 4 : 3);
                            int rows = (height_ >= 820) ? 4 : 3;
                            int perPage = cols * rows;
                            size_t totalItems = (tab_ == 2) ? filteredStore_.size() : filteredLocal_.size();
                            int totalPages = std::max(1, static_cast<int>((totalItems + perPage - 1) / perPage));
                            if (page_ + 1 < totalPages) { page_++; contentFade_ = 0.0f; EnsureVisibleThumbnails(); }
                            break;
                        }
                        case HitKind::ImportFile:
                            OpenFileImporter();
                            break;
                        case HitKind::ClearSearch:
                            if (searchEdit_) SetWindowTextW(searchEdit_, L"");
                            break;
                        case HitKind::QuickCat:
                            catDropdownOpen_ = false;
                            catIndex_ = QuickSelectCategory(it->tag);
                            RebuildFiltered();
                            break;
                        case HitKind::CatButton:
                            catDropdownOpen_ = !catDropdownOpen_;
                            break;
                        case HitKind::CatOption:
                            catIndex_ = it->val;
                            catDropdownOpen_ = false;
                            RebuildFiltered();
                            break;
                        case HitKind::ToggleMaxBtn:
                            if (IsZoomed(hwnd)) ShowWindow(hwnd, SW_RESTORE);
                            else ShowWindow(hwnd, SW_MAXIMIZE);
                            break;
                        case HitKind::TbStyleSelect:
                            settings_.taskbarStyle = it->val;
                            settings_.dockEnabled = true;
                            ShowToast(std::wstring(L"Dock Theme: ") + TaskbarStyler::GetStyleInfo(it->val).name);
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::DockEnableMode:
                            settings_.dockEnabled = (it->val != 0);
                            ShowToast(settings_.dockEnabled ? L"Interactive FluidicDock Enabled (Stock bar auto-hidden)" : L"Switched back to Windows Stock Taskbar");
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::DockPosition:
                            settings_.dockPosition = it->val;
                            settings_.dockEnabled = true;
                            ShowToast(it->val == 0 ? L"Dock Edge: Bottom" : (it->val == 1 ? L"Dock Edge: Top" : (it->val == 2 ? L"Dock Edge: Left" : L"Dock Edge: Right")));
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::DockShape:
                            settings_.dockShape = it->val;
                            settings_.dockEnabled = true;
                            ShowToast(it->val == 0 ? L"Shape: Floating Pill" : (it->val == 1 ? L"Shape: Split Islands (3)" : (it->val == 2 ? L"Shape: macOS Curve Dock" : (it->val == 3 ? L"Shape: Full Bar" : (it->val == 4 ? L"Shape: Minimal Icons Only" : L"Shape: Cyber Chamfer")))));
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::DockAlign:
                            settings_.dockAlign = it->val;
                            settings_.dockEnabled = true;
                            ShowToast(it->val == 0 ? L"Icons: Centered" : (it->val == 1 ? L"Icons: Start / Left Aligned" : L"Icons: Spread Across Bar"));
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::DockHover:
                            settings_.dockHoverFx = it->val;
                            settings_.dockEnabled = true;
                            ShowToast(it->val == 0 ? L"Hover: macOS Zoom Wave" : (it->val == 1 ? L"Hover: Bounce Lift" : (it->val == 2 ? L"Hover: Neon Halo" : L"Hover: Subtle")));
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::DockIconSize:
                            settings_.dockIconSize = it->val;
                            settings_.dockEnabled = true;
                            ShowToast(it->val == 0 ? L"Icon Size: Small" : (it->val == 1 ? L"Icon Size: Medium" : L"Icon Size: Large"));
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::DockCorners:
                            settings_.dockCorners = it->val;
                            settings_.dockEnabled = true;
                            ShowToast(it->val == 0 ? L"Corners: Sharp" : (it->val == 1 ? L"Corners: Soft Rounded" : L"Corners: Full Pill"));
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::DockToggleSearch:
                            settings_.dockShowSearch = !settings_.dockShowSearch;
                            settings_.dockEnabled = true;
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::DockToggleClock:
                            settings_.dockShowClock = !settings_.dockShowClock;
                            settings_.dockEnabled = true;
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::DockToggleFollowVideo:
                            settings_.dockFollowVideo = !settings_.dockFollowVideo;
                            settings_.dockEnabled = true;
                            ShowToast(settings_.dockFollowVideo ? L"Dock Video Color-Following: ON" : L"Dock Video Color-Following: OFF");
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::DockToggleReserve:
                            settings_.dockReserveSpace = !settings_.dockReserveSpace;
                            settings_.dockEnabled = true;
                            ShowToast(settings_.dockReserveSpace ? L"Dock Workarea Reservation: ON" : L"Dock Workarea Reservation: OFF");
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::OpenThemeJson: {
                            std::wstring tp = GetWallDataDir() + L"\\theme.json";
                            ShellExecuteW(nullptr, L"open", L"notepad.exe", tp.c_str(), nullptr, SW_SHOWNORMAL);
                            break;
                        }
                        case HitKind::CycleMonitorTarget: {
                            int mCnt = std::max(1, GetSystemMetrics(SM_CMONITORS));
                            if (settings_.activeMonitorTarget < 0) settings_.activeMonitorTarget = 0;
                            else if (settings_.activeMonitorTarget + 1 < mCnt) settings_.activeMonitorTarget++;
                            else settings_.activeMonitorTarget = -1;
                            ShowToast(settings_.activeMonitorTarget < 0 ? L"Target: All Monitors Synced"
                                                                        : (L"Target: Monitor " + std::to_wstring(settings_.activeMonitorTarget + 1)));
                            if (onSettings_) onSettings_(settings_);
                            break;
                        }
                        case HitKind::PasteWebUrl: {
                            std::wstring clipUrl;
                            if (OpenClipboard(hwnd)) {
                                HANDLE h = GetClipboardData(CF_UNICODETEXT);
                                if (h) {
                                    const wchar_t* p = static_cast<const wchar_t*>(GlobalLock(h));
                                    if (p) { clipUrl = p; GlobalUnlock(h); }
                                }
                                CloseClipboard();
                            }
                            while (!clipUrl.empty() && (clipUrl.front() == L' ' || clipUrl.front() == L'\r' || clipUrl.front() == L'\n')) clipUrl.erase(clipUrl.begin());
                            while (!clipUrl.empty() && (clipUrl.back() == L' ' || clipUrl.back() == L'\r' || clipUrl.back() == L'\n')) clipUrl.pop_back();
                            if (clipUrl.rfind(L"http://", 0) == 0 || clipUrl.rfind(L"https://", 0) == 0 || clipUrl.rfind(L"file://", 0) == 0) {
                                LocalWallpaper item;
                                item.kind = WallpaperKind::Web;
                                item.title = clipUrl;
                                item.path = clipUrl;
                                item.author = L"Web Wallpaper";
                                item.shaderIndex = -1;
                                if (onApply_) onApply_(item);
                                ShowToast(L"Applied Web URL: " + clipUrl.substr(0, 40));
                            } else {
                                ShowToast(L"Copy an https:// or http:// wallpaper URL first");
                            }
                            break;
                        }
                        case HitKind::NativeAlign:
                            nativeAlign_ = it->val;
                            TaskbarStyler::SetNativeTaskbarAlign(it->val != 0);
                            ShowToast(it->val != 0 ? L"Win11 Stock Taskbar Icons: Centered" : L"Win11 Stock Taskbar Icons: Left");
                            break;
                        case HitKind::NativeSearch:
                            nativeSearch_ = it->val;
                            TaskbarStyler::SetNativeSearchMode(it->val);
                            ShowToast(it->val == 0 ? L"Win11 Stock Search: Hidden" : (it->val == 1 ? L"Win11 Stock Search: Icon Only" : L"Win11 Stock Search: Search Box"));
                            break;
                        case HitKind::NativeTaskView:
                            nativeTaskView_ = !nativeTaskView_;
                            TaskbarStyler::SetNativeTaskView(nativeTaskView_);
                            ShowToast(nativeTaskView_ ? L"Win11 Task View: Shown" : L"Win11 Task View: Hidden");
                            break;
                        case HitKind::TbWidthMode:
                            settings_.taskbarWidthMode = it->val;
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::TbOpacityMode:
                            settings_.taskbarOpacity = it->val;
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::TbToggleGlow:
                            settings_.taskbarGlow = !settings_.taskbarGlow;
                            ShowToast(settings_.taskbarGlow ? L"Neon Rim: ON" : L"Neon Rim: OFF");
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::TogglePauseNow:
                            if (onTogglePause_) onTogglePause_();
                            break;
                        case HitKind::NextShaderNow:
                            if (onNextShader_) onNextShader_();
                            ShowToast(L"Switched Built-in Shader");
                            break;
                        case HitKind::SetPauseRule:
                            settings_.pauseRule = it->val;
                            ShowToast(it->val == 0 ? L"Smart Auto-Pause: Max / >=95% / FS"
                                                   : (it->val == 1 ? L"Auto-Pause: Fullscreen Only" : L"Auto-Pause: Always Play"));
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::ToggleMute:
                            settings_.muteAudio = !settings_.muteAudio;
                            ShowToast(settings_.muteAudio ? L"Video audio muted" : L"Video audio enabled");
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::ToggleNsfw:
                            settings_.allowNsfw = !settings_.allowNsfw;
                            if (!settings_.allowNsfw) {
                                catIndex_ = 0;
                                catScrollOffset_ = 0;
                            }
                            RebuildCategories();
                            RebuildFiltered();
                            ShowToast(settings_.allowNsfw ? L"NSFW category unlocked" : L"NSFW category hidden");
                            statusText_ = settings_.allowNsfw
                                ? L"NSFW wallpapers and NSFW category are now visible."
                                : L"NSFW wallpapers and NSFW category hidden (Adult stays available).";
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::ToggleAutostart:
                            settings_.launchAtLogin = !settings_.launchAtLogin;
                            ShowToast(settings_.launchAtLogin ? L"Autostart enabled at sign-in" : L"Autostart disabled");
                            if (onSettings_) onSettings_(settings_);
                            break;
                        case HitKind::OpenLibFolder: {
                            std::wstring lib = GetWallDataDir() + L"\\Library";
                            ShellExecuteW(nullptr, L"open", lib.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
                            break;
                        }
                        case HitKind::RefreshStore:
                            if (!storeLoading_) {
                                storeLoading_ = true;
                                statusText_ = L"Refreshing Online Store...";
                                QueueUserWorkItem([](LPVOID p) -> DWORD {
                                    auto* pr = static_cast<std::pair<GalleryWindow*, HWND>*>(p);
                                    std::vector<StoreEntry> entries;
                                    std::vector<CategoryCount> cats;
                                    bool ok = pr->first->store_.LoadOrFetchCatalog(entries, cats, true);
                                    if (IsWindow(pr->second)) {
                                        auto* payload = new std::pair<std::vector<StoreEntry>, std::vector<CategoryCount>>(std::move(entries), std::move(cats));
                                        if (!PostMessageW(pr->second, WM_CATALOG_READY, ok ? 1 : 0, reinterpret_cast<LPARAM>(payload))) delete payload;
                                    }
                                    delete pr;
                                    return 0;
                                }, new std::pair<GalleryWindow*, HWND>(this, hwnd), WT_EXECUTEDEFAULT);
                            }
                            break;
                        default: break;
                    }
                    break;
                }
            }
            if (!hitAny && catDropdownOpen_) catDropdownOpen_ = false;
            if (!animTimerOn_) { SetTimer(hwnd, TIMER_GALLERY_ANIM, 16, nullptr); animTimerOn_ = true; }
            return 0;
        }
        case WM_CATALOG_READY: {
            storeLoading_ = false;
            auto* payload = reinterpret_cast<std::pair<std::vector<StoreEntry>, std::vector<CategoryCount>>*>(lp);
            if (payload) {
                if (wp == 1) {
                    storeEntries_ = std::move(payload->first);
                    storeLoaded_ = true;
                    RebuildCategories();
                    wchar_t sb[96];
                    swprintf_s(sb, L"Store ready: %zu wallpapers across %zu categories.", visibleStoreCount_, categories_.size());
                    statusText_ = sb;
                } else {
                    statusText_ = L"Could not refresh online catalog.";
                }
                delete payload;
                RebuildFiltered();
                if (!animTimerOn_) { SetTimer(hwnd_, TIMER_GALLERY_ANIM, 16, nullptr); animTimerOn_ = true; }
            }
            return 0;
        }
        case WM_THUMB_READY: {
            auto* pair = reinterpret_cast<std::pair<std::wstring, std::wstring>*>(lp);
            if (pair) {
                {
                    std::lock_guard<std::mutex> lk(thumbMu_);
                    thumbPaths_[pair->first] = pair->second;
                    thumbPending_.erase(std::remove(thumbPending_.begin(), thumbPending_.end(), pair->first), thumbPending_.end());
                }
                delete pair;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_DOWNLOAD_PROG: {
            auto* pr = reinterpret_cast<std::pair<uint64_t, uint64_t>*>(lp);
            if (pr) {
                dlBytes_ = pr->first;
                dlTotal_ = pr->second;
                wchar_t sb[96];
                if (dlTotal_ > 0) {
                    double pct = 100.0 * static_cast<double>(dlBytes_) / static_cast<double>(dlTotal_);
                    swprintf_s(sb, L"Downloading: %.1f / %.1f MB (%.0f%%)", dlBytes_ / (1024.0 * 1024.0), dlTotal_ / (1024.0 * 1024.0), pct);
                } else {
                    swprintf_s(sb, L"Downloading: %.1f MB...", dlBytes_ / (1024.0 * 1024.0));
                }
                statusText_ = sb;
                delete pr;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_DOWNLOAD_DONE: {
            busyDownloading_ = false;
            downloadingStoreIdx_ = -1;
            auto* res = reinterpret_cast<StoreDownloadResult*>(lp);
            if (res) {
                if (res->ok) {
                    localItems_ = store_.ScanLocalAndBuiltin();
                    RefreshInstalledIndex();
                    if (onApply_) onApply_(res->item);
                    ShowToast(L"Downloaded & Applied: " + res->item.title);
                    statusText_ = L"Downloaded & Applied: " + res->item.title;
                } else {
                    ShowToast(res->errorMsg);
                    statusText_ = res->errorMsg;
                }
                delete res;
                InvalidateRect(hwnd, nullptr, FALSE);
            }
            return 0;
        }
        case WM_CLOSE:
            Close();
            return 0;
        case WM_DESTROY:
            hwnd_ = nullptr;
            searchEdit_ = nullptr;
            thumbBitmaps_.clear();
            thumbOrder_.clear();
            cardHover_.clear();
            rt_.Reset();
            return 0;
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
