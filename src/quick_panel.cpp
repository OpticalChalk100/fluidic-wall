#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include "quick_panel.hpp"
#include <dwmapi.h>
#include <wlanapi.h>
#include <bluetoothapis.h>
#include <powrprof.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <propsys.h>
#include <wbemidl.h>
#include <highlevelmonitorconfigurationapi.h>
#include <physicalmonitorenumerationapi.h>
#include <roapi.h>
#include <winstring.h>
#include <windowsx.h>
#include <oleauto.h>
#include <algorithm>
#include <cmath>
#include <cstring>

namespace {

constexpr DWORD kDwmUseImmersiveDarkMode = 20;
constexpr DWORD kDwmWindowCornerPref = 33;
constexpr DWORD kDwmBorderColor = 34;
constexpr DWORD kDwmCornerRound = 2;

const CLSID kClsidWbemLocator = {0x4590f811, 0x1d3a, 0x11d0, {0x89, 0x1f, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24}};
const IID kIidIWbemLocator = {0xdc12a687, 0x737f, 0x11cf, {0x88, 0x4d, 0x00, 0xaa, 0x00, 0x4b, 0x2e, 0x24}};
const CLSID kClsidPolicyConfigClient = {0x870af99c, 0x171d, 0x4f9e, {0xaf, 0x0d, 0xe6, 0x3d, 0xf4, 0x0c, 0x2b, 0xc9}};
const IID kIidIPolicyConfig = {0xf8679f50, 0x850a, 0x41cf, {0x9c, 0x72, 0x43, 0x0f, 0x29, 0x02, 0x90, 0xc8}};

const PROPERTYKEY kPkeyFriendlyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

const GUID kGuidPowerSaver = {0x961cc777, 0x2547, 0x4f9d, {0x81, 0x74, 0x7d, 0x86, 0x18, 0x1b, 0xa7, 0xaa}};
const GUID kGuidBestPerf   = {0xded574b5, 0x45a0, 0x4f42, {0x87, 0x37, 0x46, 0x34, 0x5c, 0x09, 0xc2, 0x38}};

const IID kIidIAsyncInfo = {0x00000036, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
const IID kIidIRadioStatics = {0x5fb6a12e, 0x67cb, 0x46ae, {0xaa, 0xe9, 0x65, 0x91, 0x9f, 0x86, 0xef, 0xf4}};

template <typename Fn>
inline Fn VtblFn(void* obj, size_t idx) {
    return (*reinterpret_cast<void***>(obj))[idx];
}

template <typename Fn>
inline Fn VtblCall(void* obj, size_t idx) {
    return reinterpret_cast<Fn>((*reinterpret_cast<void***>(obj))[idx]);
}

bool PtInRectF(const D2D1_RECT_F& r, float x, float y) {
    return x >= r.left && x <= r.right && y >= r.top && y <= r.bottom;
}

D2D1_COLOR_F LerpColor(D2D1_COLOR_F a, D2D1_COLOR_F b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    return {
        a.r + (b.r - a.r) * t,
        a.g + (b.g - a.g) * t,
        a.b + (b.b - a.b) * t,
        a.a + (b.a - a.a) * t
    };
}

std::wstring TruncateText(const std::wstring& s, size_t maxChars) {
    if (s.size() <= maxChars) return s;
    std::wstring out = s.substr(0, std::max<size_t>(1, maxChars - 1));
    out.push_back(L'\u2026');
    return out;
}

std::wstring ShortAudioDeviceLabel(const std::wstring& full) {
    if (full.empty()) return L"Audio";
    auto paren = full.find(L'(');
    if (paren != std::wstring::npos && paren > 1) {
        std::wstring prefix = full.substr(0, paren);
        while (!prefix.empty() && prefix.back() == L' ') prefix.pop_back();
        if (!prefix.empty()) return TruncateText(prefix, 14);
    }
    return TruncateText(full, 14);
}

void SendKeyChord(WORD vk1, WORD vk2 = 0, WORD vk3 = 0) {
    std::vector<INPUT> seq;
    auto pushKey = [&](WORD vk, DWORD flags) {
        INPUT in{};
        in.type = INPUT_KEYBOARD;
        in.ki.wVk = vk;
        in.ki.dwFlags = flags;
        seq.push_back(in);
    };
    pushKey(vk1, 0);
    if (vk2) pushKey(vk2, 0);
    if (vk3) pushKey(vk3, 0);
    if (vk3) pushKey(vk3, KEYEVENTF_KEYUP);
    if (vk2) pushKey(vk2, KEYEVENTF_KEYUP);
    pushKey(vk1, KEYEVENTF_KEYUP);
    SendInput(static_cast<UINT>(seq.size()), seq.data(), sizeof(INPUT));
}

bool AwaitWinRtOp(IInspectable* op, DWORD timeoutMs = 1500) {
    if (!op) return false;
    ComPtr<IInspectable> info;
    if (FAILED(op->QueryInterface(kIidIAsyncInfo, info.PutVoid())) || !info) return false;
    using GetStatusFn = HRESULT(STDMETHODCALLTYPE*)(void*, int*);
    ULONGLONG t0 = GetTickCount64();
    int st = 0;
    while (GetTickCount64() - t0 < timeoutMs) {
        if (FAILED(VtblCall<GetStatusFn>(info.Get(), 7)(info.Get(), &st))) return false;
        if (st == 1) return true; // Completed
        if (st >= 2) return false; // Canceled / Error
        Sleep(12);
    }
    return false;
}

std::wstring ReadPropFriendlyName(IMMDevice* dev) {
    if (!dev) return {};
    ComPtr<IPropertyStore> props;
    if (FAILED(dev->OpenPropertyStore(STGM_READ, props.Put())) || !props) return {};
    PROPVARIANT pv{};
    PropVariantInit(&pv);
    std::wstring res;
    if (SUCCEEDED(props->GetValue(kPkeyFriendlyName, &pv))) {
        if (pv.vt == VT_LPWSTR && pv.pwszVal) res = pv.pwszVal;
        PropVariantClear(&pv);
    }
    return res;
}

// Raw minimal COM definition matching Microsoft's IPolicyConfig (Win7..Win11)
struct IPolicyConfigRaw : IUnknown {
    virtual HRESULT STDMETHODCALLTYPE GetMixFormat(PCWSTR, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetDeviceFormat(PCWSTR, INT, void**) = 0;
    virtual HRESULT STDMETHODCALLTYPE ResetDeviceFormat(PCWSTR) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDeviceFormat(PCWSTR, void*, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetProcessingPeriod(PCWSTR, INT, PINT64, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetProcessingPeriod(PCWSTR, PINT64) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetShareMode(PCWSTR, void*) = 0;
    virtual HRESULT STDMETHODCALLTYPE GetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetPropertyValue(PCWSTR, const PROPERTYKEY&, PROPVARIANT*) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetDefaultEndpoint(PCWSTR wszDeviceId, ERole eRole) = 0;
    virtual HRESULT STDMETHODCALLTYPE SetEndpointVisibility(PCWSTR, INT) = 0;
};

struct WlanApi {
    HMODULE mod = nullptr;
    using OpenFn = DWORD(WINAPI*)(DWORD, PVOID, PDWORD, PHANDLE);
    using CloseFn = DWORD(WINAPI*)(HANDLE, PVOID);
    using EnumFn = DWORD(WINAPI*)(HANDLE, PVOID, PWLAN_INTERFACE_INFO_LIST*);
    using QueryFn = DWORD(WINAPI*)(HANDLE, const GUID*, WLAN_INTF_OPCODE, PVOID, PDWORD, PVOID*, PWLAN_OPCODE_VALUE_TYPE);
    using SetFn = DWORD(WINAPI*)(HANDLE, const GUID*, WLAN_INTF_OPCODE, DWORD, PVOID, PVOID);
    using ScanFn = DWORD(WINAPI*)(HANDLE, const GUID*, const PDOT11_SSID, const PWLAN_RAW_DATA, PVOID);
    using NetListFn = DWORD(WINAPI*)(HANDLE, const GUID*, DWORD, PVOID, PWLAN_AVAILABLE_NETWORK_LIST*);
    using ConnFn = DWORD(WINAPI*)(HANDLE, const GUID*, const PWLAN_CONNECTION_PARAMETERS, PVOID);
    using DiscFn = DWORD(WINAPI*)(HANDLE, const GUID*, PVOID);
    using FreeFn = VOID(WINAPI*)(PVOID);

    OpenFn open = nullptr;
    CloseFn close = nullptr;
    EnumFn enumIf = nullptr;
    QueryFn query = nullptr;
    SetFn set = nullptr;
    ScanFn scan = nullptr;
    NetListFn netList = nullptr;
    ConnFn connect = nullptr;
    DiscFn disconnect = nullptr;
    FreeFn freeMem = nullptr;

    WlanApi() {
        mod = LoadLibraryW(L"wlanapi.dll");
        if (!mod) return;
        open = reinterpret_cast<OpenFn>(GetProcAddress(mod, "WlanOpenHandle"));
        close = reinterpret_cast<CloseFn>(GetProcAddress(mod, "WlanCloseHandle"));
        enumIf = reinterpret_cast<EnumFn>(GetProcAddress(mod, "WlanEnumInterfaces"));
        query = reinterpret_cast<QueryFn>(GetProcAddress(mod, "WlanQueryInterface"));
        set = reinterpret_cast<SetFn>(GetProcAddress(mod, "WlanSetInterface"));
        scan = reinterpret_cast<ScanFn>(GetProcAddress(mod, "WlanScan"));
        netList = reinterpret_cast<NetListFn>(GetProcAddress(mod, "WlanGetAvailableNetworkList"));
        connect = reinterpret_cast<ConnFn>(GetProcAddress(mod, "WlanConnect"));
        disconnect = reinterpret_cast<DiscFn>(GetProcAddress(mod, "WlanDisconnect"));
        freeMem = reinterpret_cast<FreeFn>(GetProcAddress(mod, "WlanFreeMemory"));
    }
    ~WlanApi() { if (mod) FreeLibrary(mod); }
    bool Ready() const { return open && close && enumIf && freeMem; }
};

std::wstring DecodeSsid(const DOT11_SSID& ds, const wchar_t* profileFallback) {
    std::wstring ssid;
    if (ds.uSSIDLength > 0 && ds.uSSIDLength <= DOT11_SSID_MAX_LENGTH) {
        int wlen = MultiByteToWideChar(CP_UTF8, 0, reinterpret_cast<const char*>(ds.ucSSID),
                                       static_cast<int>(ds.uSSIDLength), nullptr, 0);
        if (wlen > 0) {
            ssid.assign(wlen, L'\0');
            MultiByteToWideChar(CP_UTF8, 0, reinterpret_cast<const char*>(ds.ucSSID),
                                static_cast<int>(ds.uSSIDLength), ssid.data(), wlen);
        }
    }
    if (ssid.empty() && profileFallback && profileFallback[0] != L'\0') {
        ssid = profileFallback;
    }
    return ssid;
}

} // namespace

QuickPanel::~QuickPanel() { Shutdown(); }

bool QuickPanel::Init(HINSTANCE hInst,
                      std::function<void()> onOpenDockSettings,
                      std::function<void()> onStatusChanged) {
    hInst_ = hInst;
    onOpenDockSettings_ = std::move(onOpenDockSettings);
    onStatusChanged_ = std::move(onStatusChanged);

    D2D1CreateFactory(D2D1_FACTORY_TYPE_SINGLE_THREADED, d2d_.Put());
    if (d2d_) {
        d2d_->CreateStrokeStyle(
            D2D1::StrokeStyleProperties(D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_CAP_STYLE_ROUND, D2D1_LINE_JOIN_ROUND),
            nullptr, 0, roundStroke_.Put());
    }
    CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic_.Put()));
    DWriteCreateFactory(DWRITE_FACTORY_TYPE_SHARED, __uuidof(IDWriteFactory), reinterpret_cast<IUnknown**>(dwrite_.Put()));
    if (dwrite_) {
        dwrite_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.5f, L"en-us", fmtTitle_.Put());
        if (!fmtTitle_) dwrite_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 13.5f, L"en-us", fmtTitle_.Put());
        if (fmtTitle_) {
            fmtTitle_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            fmtTitle_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
        dwrite_->CreateTextFormat(L"Segoe UI Variable Text", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-us", fmtBody_.Put());
        if (!fmtBody_) dwrite_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_SEMI_BOLD, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 12.0f, L"en-us", fmtBody_.Put());
        if (fmtBody_) {
            fmtBody_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            fmtBody_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
        dwrite_->CreateTextFormat(L"Segoe UI", nullptr, DWRITE_FONT_WEIGHT_NORMAL, DWRITE_FONT_STYLE_NORMAL, DWRITE_FONT_STRETCH_NORMAL, 10.5f, L"en-us", fmtSmall_.Put());
        if (fmtSmall_) {
            fmtSmall_->SetParagraphAlignment(DWRITE_PARAGRAPH_ALIGNMENT_CENTER);
            fmtSmall_->SetWordWrapping(DWRITE_WORD_WRAPPING_NO_WRAP);
        }
    }

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.lpfnWndProc = WndProcStatic;
    wc.hInstance = hInst_;
    wc.lpszClassName = L"FluidicWallQuickWnd";
    wc.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    RegisterClassExW(&wc);

    hwnd_ = CreateWindowExW(
        WS_EX_TOOLWINDOW | WS_EX_TOPMOST,
        wc.lpszClassName, L"",
        WS_POPUP,
        0, 0, 1, 1,
        nullptr, nullptr, hInst_, this);
    if (hwnd_) {
        BOOL dark = TRUE;
        DWORD corner = kDwmCornerRound;
        COLORREF borderCol = 0x004A3828;
        DwmSetWindowAttribute(hwnd_, kDwmUseImmersiveDarkMode, &dark, sizeof(dark));
        DwmSetWindowAttribute(hwnd_, kDwmWindowCornerPref, &corner, sizeof(corner));
        DwmSetWindowAttribute(hwnd_, kDwmBorderColor, &borderCol, sizeof(borderCol));
    }
    return hwnd_ != nullptr;
}

void QuickPanel::Shutdown() {
    Close();
    if (hwnd_) {
        DestroyWindow(hwnd_);
        hwnd_ = nullptr;
    }
    artBmp_.Reset();
    brush_.Reset();
    rt_.Reset();
    roundStroke_.Reset();
    fmtTitle_.Reset();
    fmtBody_.Reset();
    fmtSmall_.Reset();
    dwrite_.Reset();
    wic_.Reset();
    d2d_.Reset();
}

void QuickPanel::Close() {
    if (open_) {
        open_ = false;
        lastClosedTick_ = GetTickCount64();
        draggingSlider_ = 0;
        if (!media_.playing) {
            media_.title.clear();
            media_.artist.clear();
            media_.artBytes.clear();
            artBmp_.Reset();
        }
        if (GetCapture() == hwnd_) ReleaseCapture();
        if (hwnd_ && IsWindowVisible(hwnd_)) {
            ShowWindow(hwnd_, SW_HIDE);
        }
    }
}

void QuickPanel::UpdateMedia(const QuickMediaState& media) {
    QuickMediaState next = media;
    if (open_ && !media.playing && !media_.title.empty()) {
        next.title = media_.title;
        next.artist = media_.artist;
        next.artBytes = media_.artBytes;
    }
    bool changed = (next.playing != media_.playing || next.title != media_.title ||
                    next.artist != media_.artist || next.artBytes.size() != media_.artBytes.size());
    media_ = std::move(next);
    if (changed) artDirty_ = true;
    if (open_ && changed && page_ == QuickPage::Main) {
        RepositionAndResize();
        Paint();
    }
}

void QuickPanel::OpenOrToggle(const QuickLaunchAnchor& anchor, QuickPage initialPage, const QuickMediaState* media) {
    if (!hwnd_) return;
    if (open_) {
        if (page_ == initialPage || initialPage == QuickPage::Main) {
            Close();
            return;
        }
    } else if (GetTickCount64() - lastClosedTick_ < 220) {
        return;
    }

    anchor_ = anchor;
    page_ = initialPage;
    scrollOffset_ = 0;
    hoverKind_ = 0;
    hoverIdx_ = -1;
    if (media) {
        media_ = *media;
        artDirty_ = true;
    }

    COLORREF borderCol = RGB(
        std::clamp(static_cast<int>(anchor_.accentA.r * 130.0f + 42.0f), 30, 220),
        std::clamp(static_cast<int>(anchor_.accentA.g * 130.0f + 46.0f), 30, 220),
        std::clamp(static_cast<int>(anchor_.accentA.b * 130.0f + 58.0f), 35, 240));
    DwmSetWindowAttribute(hwnd_, kDwmBorderColor, &borderCol, sizeof(borderCol));

    RefreshAllStates(initialPage == QuickPage::Wifi);
    open_ = true;
    RepositionAndResize();
    SetForegroundWindow(hwnd_);
    Paint();
    InvalidateRect(hwnd_, nullptr, FALSE);
}

void QuickPanel::RefreshAllStates(bool scanWifi) {
    RefreshWifi(scanWifi);
    RefreshBluetooth();
    RefreshAudioDevices();
    RefreshBrightness();
    RefreshPowerMode();
    RefreshBattery();
}

void QuickPanel::RefreshWifi(bool doScan) {
    wifiNets_.clear();
    connectedSsid_.clear();
    wifiOn_ = false;
    hasWifiIface_ = false;

    WlanApi w;
    if (!w.Ready()) return;
    DWORD neg = 0;
    HANDLE client = nullptr;
    if (w.open(2, nullptr, &neg, &client) != ERROR_SUCCESS || !client) return;

    PWLAN_INTERFACE_INFO_LIST list = nullptr;
    if (w.enumIf(client, nullptr, &list) == ERROR_SUCCESS && list && list->dwNumberOfItems > 0) {
        hasWifiIface_ = true;
        const auto& iface = list->InterfaceInfo[0];

        if (w.query) {
            DWORD sz = 0;
            PVOID data = nullptr;
            WLAN_OPCODE_VALUE_TYPE opType = wlan_opcode_value_type_query_only;
            if (w.query(client, &iface.InterfaceGuid, wlan_intf_opcode_radio_state, nullptr, &sz, &data, &opType) == ERROR_SUCCESS && data) {
                auto* rs = reinterpret_cast<const WLAN_RADIO_STATE*>(data);
                if (rs->dwNumberOfPhys > 0) {
                    wifiOn_ = (rs->PhyRadioState[0].dot11SoftwareRadioState == dot11_radio_state_on);
                }
                w.freeMem(data);
            }
            if (iface.isState == wlan_interface_state_connected) {
                sz = 0;
                data = nullptr;
                if (w.query(client, &iface.InterfaceGuid, wlan_intf_opcode_current_connection, nullptr, &sz, &data, &opType) == ERROR_SUCCESS && data) {
                    auto* attr = reinterpret_cast<const WLAN_CONNECTION_ATTRIBUTES*>(data);
                    connectedSsid_ = DecodeSsid(attr->wlanAssociationAttributes.dot11Ssid, attr->strProfileName);
                    w.freeMem(data);
                }
            }
        }

        if (doScan && wifiOn_ && w.scan) {
            w.scan(client, &iface.InterfaceGuid, nullptr, nullptr, nullptr);
        }

        if (wifiOn_ && w.netList) {
            PWLAN_AVAILABLE_NETWORK_LIST nl = nullptr;
            if (w.netList(client, &iface.InterfaceGuid, 0, nullptr, &nl) == ERROR_SUCCESS && nl) {
                for (DWORD i = 0; i < nl->dwNumberOfItems; i++) {
                    const auto& n = nl->Network[i];
                    std::wstring ssid = DecodeSsid(n.dot11Ssid, n.strProfileName);
                    if (ssid.empty()) continue;

                    WifiNet wn;
                    wn.ssid = ssid;
                    wn.profile = n.strProfileName;
                    wn.signal = std::clamp(static_cast<int>(n.wlanSignalQuality), 0, 100);
                    wn.secured = (n.bSecurityEnabled != FALSE);
                    wn.connected = ((n.dwFlags & WLAN_AVAILABLE_NETWORK_CONNECTED) != 0);
                    wn.hasProfile = ((n.dwFlags & WLAN_AVAILABLE_NETWORK_HAS_PROFILE) != 0);

                    auto it = std::find_if(wifiNets_.begin(), wifiNets_.end(), [&](const WifiNet& ex) {
                        return ex.ssid == wn.ssid;
                    });
                    if (it != wifiNets_.end()) {
                        if (wn.connected || (!it->connected && (wn.signal > it->signal || (!it->hasProfile && wn.hasProfile)))) {
                            *it = std::move(wn);
                        }
                    } else {
                        wifiNets_.push_back(std::move(wn));
                    }
                }
                w.freeMem(nl);
                std::sort(wifiNets_.begin(), wifiNets_.end(), [](const WifiNet& a, const WifiNet& b) {
                    if (a.connected != b.connected) return a.connected > b.connected;
                    if (a.hasProfile != b.hasProfile) return a.hasProfile > b.hasProfile;
                    return a.signal > b.signal;
                });
            }
        }
        w.freeMem(list);
    }
    w.close(client, nullptr);
}

void QuickPanel::ToggleWifiRadio() {
    WlanApi w;
    if (!w.Ready() || !w.set) {
        ShellExecuteW(hwnd_, L"open", L"ms-settings:network-wifi", nullptr, nullptr, SW_SHOWNORMAL);
        Close();
        return;
    }
    DWORD neg = 0;
    HANDLE client = nullptr;
    if (w.open(2, nullptr, &neg, &client) != ERROR_SUCCESS || !client) return;
    PWLAN_INTERFACE_INFO_LIST list = nullptr;
    if (w.enumIf(client, nullptr, &list) == ERROR_SUCCESS && list) {
        bool targetOn = !wifiOn_;
        for (DWORD i = 0; i < list->dwNumberOfItems; i++) {
            WLAN_PHY_RADIO_STATE ps{};
            ps.dwPhyIndex = 0;
            ps.dot11SoftwareRadioState = targetOn ? dot11_radio_state_on : dot11_radio_state_off;
            w.set(client, &list->InterfaceInfo[i].InterfaceGuid, wlan_intf_opcode_radio_state, sizeof(ps), &ps, nullptr);
        }
        w.freeMem(list);
        wifiOn_ = targetOn;
        if (!targetOn) connectedSsid_.clear();
    }
    w.close(client, nullptr);
    Sleep(120);
    RefreshWifi(wifiOn_);
    if (onStatusChanged_) onStatusChanged_();
    Paint();
}

void QuickPanel::ConnectOrDisconnectWifi(size_t idx) {
    if (idx >= wifiNets_.size()) return;
    const WifiNet& target = wifiNets_[idx];

    if (!target.connected && !target.hasProfile && target.secured) {
        ShellExecuteW(hwnd_, L"open", L"ms-settings:network-wifi", nullptr, nullptr, SW_SHOWNORMAL);
        Close();
        return;
    }

    WlanApi w;
    if (!w.Ready()) return;
    DWORD neg = 0;
    HANDLE client = nullptr;
    if (w.open(2, nullptr, &neg, &client) != ERROR_SUCCESS || !client) return;

    PWLAN_INTERFACE_INFO_LIST list = nullptr;
    if (w.enumIf(client, nullptr, &list) == ERROR_SUCCESS && list && list->dwNumberOfItems > 0) {
        const GUID& ig = list->InterfaceInfo[0].InterfaceGuid;
        if (target.connected && w.disconnect) {
            w.disconnect(client, &ig, nullptr);
        } else if (w.connect && !target.profile.empty()) {
            WLAN_CONNECTION_PARAMETERS cp{};
            cp.wlanConnectionMode = wlan_connection_mode_profile;
            cp.strProfile = target.profile.c_str();
            cp.dot11BssType = dot11_BSS_type_any;
            w.connect(client, &ig, &cp, nullptr);
        } else {
            w.freeMem(list);
            w.close(client, nullptr);
            ShellExecuteW(hwnd_, L"open", L"ms-settings:network-wifi", nullptr, nullptr, SW_SHOWNORMAL);
            Close();
            return;
        }
        w.freeMem(list);
    }
    w.close(client, nullptr);
    Sleep(180);
    RefreshWifi(false);
    if (onStatusChanged_) onStatusChanged_();
    Paint();
}

void QuickPanel::RefreshBluetooth() {
    btDevices_.clear();
    btAvailable_ = false;
    btOn_ = false;

    HMODULE btMod = LoadLibraryW(L"BluetoothApis.dll");
    if (!btMod) return;

    using FindFirstRadioFn = HBLUETOOTH_RADIO_FIND(WINAPI*)(const BLUETOOTH_FIND_RADIO_PARAMS*, HANDLE*);
    using FindRadioCloseFn = BOOL(WINAPI*)(HBLUETOOTH_RADIO_FIND);
    using IsConnectableFn = BOOL(WINAPI*)(HANDLE);
    using FindFirstDevFn = HBLUETOOTH_DEVICE_FIND(WINAPI*)(const BLUETOOTH_DEVICE_SEARCH_PARAMS*, BLUETOOTH_DEVICE_INFO*);
    using FindNextDevFn = BOOL(WINAPI*)(HBLUETOOTH_DEVICE_FIND, BLUETOOTH_DEVICE_INFO*);
    using FindDevCloseFn = BOOL(WINAPI*)(HBLUETOOTH_DEVICE_FIND);

    auto pFindRadio = reinterpret_cast<FindFirstRadioFn>(GetProcAddress(btMod, "BluetoothFindFirstRadio"));
    auto pCloseRadio = reinterpret_cast<FindRadioCloseFn>(GetProcAddress(btMod, "BluetoothFindRadioClose"));
    auto pIsConn = reinterpret_cast<IsConnectableFn>(GetProcAddress(btMod, "BluetoothIsConnectable"));
    auto pFindDev = reinterpret_cast<FindFirstDevFn>(GetProcAddress(btMod, "BluetoothFindFirstDevice"));
    auto pNextDev = reinterpret_cast<FindNextDevFn>(GetProcAddress(btMod, "BluetoothFindNextDevice"));
    auto pCloseDev = reinterpret_cast<FindDevCloseFn>(GetProcAddress(btMod, "BluetoothFindDeviceClose"));

    if (pFindRadio && pCloseRadio) {
        BLUETOOTH_FIND_RADIO_PARAMS rp{sizeof(rp)};
        HANDLE hRadio = nullptr;
        if (HBLUETOOTH_RADIO_FIND hr = pFindRadio(&rp, &hRadio)) {
            btAvailable_ = true;
            btOn_ = pIsConn ? (pIsConn(hRadio) != FALSE) : true;
            if (hRadio) CloseHandle(hRadio);
            pCloseRadio(hr);
        }
    }

    // Fallback check via WinRT Radio in case radio is turned off (BluetoothFindFirstRadio may omit powered-off radios)
    if (!btAvailable_) {
        HSTRING clsHs = nullptr;
        if (SUCCEEDED(WindowsCreateString(L"Windows.Devices.Radios.Radio", 28, &clsHs)) && clsHs) {
            ComPtr<IInspectable> statics;
            if (SUCCEEDED(RoGetActivationFactory(clsHs, kIidIRadioStatics, statics.PutVoid())) && statics) {
                ComPtr<IInspectable> op;
                using GetRadiosFn = HRESULT(STDMETHODCALLTYPE*)(void*, IInspectable**);
                if (SUCCEEDED(VtblCall<GetRadiosFn>(statics.Get(), 6)(statics.Get(), op.Put())) && op && AwaitWinRtOp(op.Get(), 600)) {
                    ComPtr<IInspectable> list;
                    using GetResFn = HRESULT(STDMETHODCALLTYPE*)(void*, IInspectable**);
                    if (SUCCEEDED(VtblCall<GetResFn>(op.Get(), 8)(op.Get(), list.Put())) && list) {
                        UINT32 cnt = 0;
                        using GetSzFn = HRESULT(STDMETHODCALLTYPE*)(void*, UINT32*);
                        using GetAtFn = HRESULT(STDMETHODCALLTYPE*)(void*, UINT32, IInspectable**);
                        if (SUCCEEDED(VtblCall<GetSzFn>(list.Get(), 7)(list.Get(), &cnt))) {
                            for (UINT32 i = 0; i < cnt; i++) {
                                ComPtr<IInspectable> rad;
                                if (SUCCEEDED(VtblCall<GetAtFn>(list.Get(), 6)(list.Get(), i, rad.Put())) && rad) {
                                    int kind = 0, state = 0;
                                    using GetIntFn = HRESULT(STDMETHODCALLTYPE*)(void*, int*);
                                    if (SUCCEEDED(VtblCall<GetIntFn>(rad.Get(), 9)(rad.Get(), &kind)) && kind == 2) { // Bluetooth
                                        btAvailable_ = true;
                                        if (SUCCEEDED(VtblCall<GetIntFn>(rad.Get(), 10)(rad.Get(), &state))) {
                                            btOn_ = (state == 1);
                                        }
                                        break;
                                    }
                                }
                            }
                        }
                    }
                }
            }
            WindowsDeleteString(clsHs);
        }
    }

    if (pFindDev && pNextDev && pCloseDev) {
        BLUETOOTH_DEVICE_SEARCH_PARAMS sp{};
        sp.dwSize = sizeof(sp);
        sp.fReturnAuthenticated = TRUE;
        sp.fReturnRemembered = TRUE;
        sp.fReturnConnected = TRUE;
        sp.fReturnUnknown = FALSE;
        sp.fIssueInquiry = FALSE;
        sp.cTimeoutMultiplier = 0;

        BLUETOOTH_DEVICE_INFO bdi{};
        bdi.dwSize = sizeof(bdi);
        if (HBLUETOOTH_DEVICE_FIND hd = pFindDev(&sp, &bdi)) {
            do {
                if (bdi.szName[0] != L'\0') {
                    BtDevice d;
                    d.name = bdi.szName;
                    d.connected = (bdi.fConnected != FALSE);
                    d.remembered = (bdi.fRemembered != FALSE || bdi.fAuthenticated != FALSE);
                    d.addr = bdi.Address.ullLong;
                    btDevices_.push_back(std::move(d));
                }
                bdi.dwSize = sizeof(bdi);
            } while (pNextDev(hd, &bdi));
            pCloseDev(hd);

            std::sort(btDevices_.begin(), btDevices_.end(), [](const BtDevice& a, const BtDevice& b) {
                if (a.connected != b.connected) return a.connected > b.connected;
                return _wcsicmp(a.name.c_str(), b.name.c_str()) < 0;
            });
        }
    }
    FreeLibrary(btMod);
}

void QuickPanel::ToggleBluetoothRadio() {
    bool toggled = false;
    HSTRING clsHs = nullptr;
    if (SUCCEEDED(WindowsCreateString(L"Windows.Devices.Radios.Radio", 28, &clsHs)) && clsHs) {
        ComPtr<IInspectable> statics;
        if (SUCCEEDED(RoGetActivationFactory(clsHs, kIidIRadioStatics, statics.PutVoid())) && statics) {
            ComPtr<IInspectable> op;
            using GetRadiosFn = HRESULT(STDMETHODCALLTYPE*)(void*, IInspectable**);
            if (SUCCEEDED(VtblCall<GetRadiosFn>(statics.Get(), 6)(statics.Get(), op.Put())) && op && AwaitWinRtOp(op.Get(), 800)) {
                ComPtr<IInspectable> list;
                using GetResFn = HRESULT(STDMETHODCALLTYPE*)(void*, IInspectable**);
                if (SUCCEEDED(VtblCall<GetResFn>(op.Get(), 8)(op.Get(), list.Put())) && list) {
                    UINT32 cnt = 0;
                    using GetSzFn = HRESULT(STDMETHODCALLTYPE*)(void*, UINT32*);
                    using GetAtFn = HRESULT(STDMETHODCALLTYPE*)(void*, UINT32, IInspectable**);
                    if (SUCCEEDED(VtblCall<GetSzFn>(list.Get(), 7)(list.Get(), &cnt))) {
                        for (UINT32 i = 0; i < cnt; i++) {
                            ComPtr<IInspectable> rad;
                            if (SUCCEEDED(VtblCall<GetAtFn>(list.Get(), 6)(list.Get(), i, rad.Put())) && rad) {
                                int kind = 0, state = 0;
                                using GetIntFn = HRESULT(STDMETHODCALLTYPE*)(void*, int*);
                                if (SUCCEEDED(VtblCall<GetIntFn>(rad.Get(), 9)(rad.Get(), &kind)) && kind == 2) {
                                    VtblCall<GetIntFn>(rad.Get(), 10)(rad.Get(), &state);
                                    int nextState = (state == 1) ? 2 : 1; // 1=On, 2=Off
                                    ComPtr<IInspectable> setOp;
                                    using SetStateFn = HRESULT(STDMETHODCALLTYPE*)(void*, int, IInspectable**);
                                    if (SUCCEEDED(VtblCall<SetStateFn>(rad.Get(), 6)(rad.Get(), nextState, setOp.Put())) && setOp) {
                                        AwaitWinRtOp(setOp.Get(), 1000);
                                        toggled = true;
                                        btOn_ = (nextState == 1);
                                    }
                                    break;
                                }
                            }
                        }
                    }
                }
            }
        }
        WindowsDeleteString(clsHs);
    }

    if (!toggled) {
        ShellExecuteW(hwnd_, L"open", L"ms-settings:bluetooth", nullptr, nullptr, SW_SHOWNORMAL);
        Close();
        return;
    }
    RefreshBluetooth();
    Paint();
}

void QuickPanel::ToggleBluetoothDevice(size_t idx) {
    if (idx >= btDevices_.size()) return;
    const BtDevice dev = btDevices_[idx];
    bool ok = false;

    if (HMODULE btMod = LoadLibraryW(L"BluetoothApis.dll")) {
        using FindFirstDevFn = HBLUETOOTH_DEVICE_FIND(WINAPI*)(const BLUETOOTH_DEVICE_SEARCH_PARAMS*, BLUETOOTH_DEVICE_INFO*);
        using FindNextDevFn = BOOL(WINAPI*)(HBLUETOOTH_DEVICE_FIND, BLUETOOTH_DEVICE_INFO*);
        using FindDevCloseFn = BOOL(WINAPI*)(HBLUETOOTH_DEVICE_FIND);
        using SetSvcStateFn = DWORD(WINAPI*)(HANDLE, const BLUETOOTH_DEVICE_INFO*, const GUID*, DWORD);

        auto pFindDev = reinterpret_cast<FindFirstDevFn>(GetProcAddress(btMod, "BluetoothFindFirstDevice"));
        auto pNextDev = reinterpret_cast<FindNextDevFn>(GetProcAddress(btMod, "BluetoothFindNextDevice"));
        auto pCloseDev = reinterpret_cast<FindDevCloseFn>(GetProcAddress(btMod, "BluetoothFindDeviceClose"));
        auto pSetSvc = reinterpret_cast<SetSvcStateFn>(GetProcAddress(btMod, "BluetoothSetServiceState"));

        if (pFindDev && pNextDev && pCloseDev && pSetSvc) {
            BLUETOOTH_DEVICE_SEARCH_PARAMS sp{};
            sp.dwSize = sizeof(sp);
            sp.fReturnAuthenticated = TRUE;
            sp.fReturnRemembered = TRUE;
            sp.fReturnConnected = TRUE;
            sp.fReturnUnknown = FALSE;
            BLUETOOTH_DEVICE_INFO bdi{};
            bdi.dwSize = sizeof(bdi);
            bool found = false;
            if (HBLUETOOTH_DEVICE_FIND hd = pFindDev(&sp, &bdi)) {
                do {
                    if (bdi.Address.ullLong == dev.addr) {
                        found = true;
                        break;
                    }
                    bdi.dwSize = sizeof(bdi);
                } while (pNextDev(hd, &bdi));
                pCloseDev(hd);
            }
            if (found) {
                static const GUID kAudioSinkUuid = {0x0000110B, 0x0000, 0x1000, {0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB}};
                static const GUID kHandsfreeUuid = {0x0000111E, 0x0000, 0x1000, {0x80, 0x00, 0x00, 0x80, 0x5F, 0x9B, 0x34, 0xFB}};
                DWORD flag = dev.connected ? 0x00u : 0x01u;
                DWORD rc1 = pSetSvc(nullptr, &bdi, &kAudioSinkUuid, flag);
                DWORD rc2 = pSetSvc(nullptr, &bdi, &kHandsfreeUuid, flag);
                ok = (rc1 == ERROR_SUCCESS || rc2 == ERROR_SUCCESS);
            }
        }
        FreeLibrary(btMod);
    }

    if (ok) {
        RefreshBluetooth();
        Paint();
        if (onStatusChanged_) onStatusChanged_();
    } else {
        ShellExecuteW(hwnd_, L"open", L"ms-settings:bluetooth", nullptr, nullptr, SW_SHOWNORMAL);
        Close();
    }
}

void QuickPanel::RefreshAudioDevices() {
    audioDevs_.clear();
    activeAudioName_.clear();

    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.Put()))) || !enumerator)
        return;

    std::wstring defId;
    ComPtr<IMMDevice> defDev;
    if (SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, defDev.Put())) ||
        SUCCEEDED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, defDev.Put()))) {
        if (defDev) {
            LPWSTR rawId = nullptr;
            if (SUCCEEDED(defDev->GetId(&rawId)) && rawId) {
                defId = rawId;
                CoTaskMemFree(rawId);
            }
            activeAudioName_ = ReadPropFriendlyName(defDev.Get());

            ComPtr<IAudioEndpointVolume> vol;
            if (SUCCEEDED(defDev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, vol.PutVoid())) && vol) {
                float lv = 1.0f;
                BOOL muted = FALSE;
                if (SUCCEEDED(vol->GetMasterVolumeLevelScalar(&lv))) volLevel_ = std::clamp(lv, 0.0f, 1.0f);
                if (SUCCEEDED(vol->GetMute(&muted))) volMuted_ = (muted != FALSE);
            }
        }
    }

    ComPtr<IMMDeviceCollection> col;
    if (SUCCEEDED(enumerator->EnumAudioEndpoints(eRender, DEVICE_STATE_ACTIVE, col.Put())) && col) {
        UINT cnt = 0;
        col->GetCount(&cnt);
        for (UINT i = 0; i < cnt; i++) {
            ComPtr<IMMDevice> d;
            if (SUCCEEDED(col->Item(i, d.Put())) && d) {
                LPWSTR idRaw = nullptr;
                std::wstring id;
                if (SUCCEEDED(d->GetId(&idRaw)) && idRaw) {
                    id = idRaw;
                    CoTaskMemFree(idRaw);
                }
                std::wstring name = ReadPropFriendlyName(d.Get());
                if (!id.empty() && !name.empty()) {
                    AudioDev ad;
                    ad.id = id;
                    ad.name = name;
                    ad.active = (id == defId);
                    audioDevs_.push_back(std::move(ad));
                }
            }
        }
    }
}

void QuickPanel::SetVolume01(float v) {
    v = std::clamp(v, 0.0f, 1.0f);
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.Put()))) || !enumerator)
        return;
    ComPtr<IMMDevice> dev;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, dev.Put()))) {
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, dev.Put()))) return;
    }
    if (!dev) return;
    ComPtr<IAudioEndpointVolume> vol;
    if (SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, vol.PutVoid())) && vol) {
        vol->SetMasterVolumeLevelScalar(v, nullptr);
        if (v > 0.01f && volMuted_) {
            vol->SetMute(FALSE, nullptr);
            volMuted_ = false;
        }
        volLevel_ = v;
        if (onStatusChanged_) onStatusChanged_();
    }
}

void QuickPanel::ToggleMute() {
    ComPtr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(enumerator.Put()))) || !enumerator)
        return;
    ComPtr<IMMDevice> dev;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eMultimedia, dev.Put()))) {
        if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, dev.Put()))) return;
    }
    if (!dev) return;
    ComPtr<IAudioEndpointVolume> vol;
    if (SUCCEEDED(dev->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr, vol.PutVoid())) && vol) {
        BOOL muted = FALSE;
        if (SUCCEEDED(vol->GetMute(&muted))) {
            vol->SetMute(!muted, nullptr);
            volMuted_ = (muted == FALSE);
            if (onStatusChanged_) onStatusChanged_();
            Paint();
        }
    }
}

void QuickPanel::SwitchAudioDevice(const std::wstring& devId) {
    if (devId.empty()) return;
    ComPtr<IPolicyConfigRaw> pc;
    if (SUCCEEDED(CoCreateInstance(kClsidPolicyConfigClient, nullptr, CLSCTX_ALL, kIidIPolicyConfig, pc.PutVoid())) && pc) {
        pc->SetDefaultEndpoint(devId.c_str(), eConsole);
        pc->SetDefaultEndpoint(devId.c_str(), eMultimedia);
        pc->SetDefaultEndpoint(devId.c_str(), eCommunications);
        RefreshAudioDevices();
        if (onStatusChanged_) onStatusChanged_();
        Paint();
    } else {
        ShellExecuteW(hwnd_, L"open", L"ms-settings:sound", nullptr, nullptr, SW_SHOWNORMAL);
        Close();
    }
}

void QuickPanel::RefreshBrightness() {
    hasBrightness_ = false;

    // 1. Try WMI root\WMI WmiMonitorBrightness (syncs with Windows 11 laptop brightness slider)
    ComPtr<IWbemLocator> loc;
    if (SUCCEEDED(CoCreateInstance(kClsidWbemLocator, nullptr, CLSCTX_INPROC_SERVER, kIidIWbemLocator, loc.PutVoid())) && loc) {
        BSTR ns = SysAllocString(L"root\\WMI");
        ComPtr<IWbemServices> svc;
        if (ns && SUCCEEDED(loc->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, svc.Put())) && svc) {
            CoSetProxyBlanket(svc.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                              RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
            BSTR wql = SysAllocString(L"WQL");
            BSTR q = SysAllocString(L"SELECT CurrentBrightness FROM WmiMonitorBrightness WHERE Active=TRUE");
            ComPtr<IEnumWbemClassObject> en;
            if (wql && q && SUCCEEDED(svc->ExecQuery(wql, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, en.Put())) && en) {
                ComPtr<IWbemClassObject> obj;
                ULONG ret = 0;
                if (SUCCEEDED(en->Next(500, 1, obj.Put(), &ret)) && ret == 1 && obj) {
                    VARIANT v{};
                    VariantInit(&v);
                    if (SUCCEEDED(obj->Get(L"CurrentBrightness", 0, &v, nullptr, nullptr))) {
                        int val = (v.vt == VT_UI1) ? v.bVal : ((v.vt == VT_I4) ? v.lVal : -1);
                        if (val >= 0 && val <= 100) {
                            brightnessPct_ = val;
                            hasBrightness_ = true;
                        }
                        VariantClear(&v);
                    }
                }
            }
            if (wql) SysFreeString(wql);
            if (q) SysFreeString(q);
        }
        if (ns) SysFreeString(ns);
    }
    if (hasBrightness_) return;

    // 2. Fallback: External monitor DXVA2 DDC/CI
    HMODULE dx = LoadLibraryW(L"dxva2.dll");
    if (dx) {
        using GetCntFn = BOOL(WINAPI*)(HMONITOR, LPDWORD);
        using GetPhysFn = BOOL(WINAPI*)(HMONITOR, DWORD, LPPHYSICAL_MONITOR);
        using GetBriFn = BOOL(WINAPI*)(HANDLE, LPDWORD, LPDWORD, LPDWORD);
        using DestFn = BOOL(WINAPI*)(DWORD, LPPHYSICAL_MONITOR);
        auto pCnt = reinterpret_cast<GetCntFn>(GetProcAddress(dx, "GetNumberOfPhysicalMonitorsFromHMONITOR"));
        auto pPhys = reinterpret_cast<GetPhysFn>(GetProcAddress(dx, "GetPhysicalMonitorsFromHMONITOR"));
        auto pGetB = reinterpret_cast<GetBriFn>(GetProcAddress(dx, "GetMonitorBrightness"));
        auto pDest = reinterpret_cast<DestFn>(GetProcAddress(dx, "DestroyPhysicalMonitors"));
        if (pCnt && pPhys && pGetB && pDest) {
            HMONITOR mon = MonitorFromPoint({anchor_.monitorPx.left + 10, anchor_.monitorPx.top + 10}, MONITOR_DEFAULTTOPRIMARY);
            DWORD n = 0;
            if (pCnt(mon, &n) && n > 0 && n <= 8) {
                std::vector<PHYSICAL_MONITOR> pm(n);
                if (pPhys(mon, n, pm.data())) {
                    DWORD mn = 0, cur = 0, mx = 0;
                    if (pGetB(pm[0].hPhysicalMonitor, &mn, &cur, &mx) && mx > mn) {
                        brightnessPct_ = std::clamp(static_cast<int>(std::lround(100.0 * (cur - mn) / (mx - mn))), 0, 100);
                        hasBrightness_ = true;
                    }
                    pDest(n, pm.data());
                }
            }
        }
        FreeLibrary(dx);
    }
}

void QuickPanel::SetBrightnessPct(int pct) {
    pct = std::clamp(pct, 0, 100);
    brightnessPct_ = pct;

    ULONGLONG now = GetTickCount64();
    if (now - lastBriWriteTick_ < 16 && draggingSlider_ == 1) return;
    lastBriWriteTick_ = now;

    bool applied = false;
    ComPtr<IWbemLocator> loc;
    if (SUCCEEDED(CoCreateInstance(kClsidWbemLocator, nullptr, CLSCTX_INPROC_SERVER, kIidIWbemLocator, loc.PutVoid())) && loc) {
        BSTR ns = SysAllocString(L"root\\WMI");
        ComPtr<IWbemServices> svc;
        if (ns && SUCCEEDED(loc->ConnectServer(ns, nullptr, nullptr, nullptr, 0, nullptr, nullptr, svc.Put())) && svc) {
            CoSetProxyBlanket(svc.Get(), RPC_C_AUTHN_WINNT, RPC_C_AUTHZ_NONE, nullptr,
                              RPC_C_AUTHN_LEVEL_CALL, RPC_C_IMP_LEVEL_IMPERSONATE, nullptr, EOAC_NONE);
            BSTR wql = SysAllocString(L"WQL");
            BSTR q = SysAllocString(L"SELECT __RELPATH FROM WmiMonitorBrightnessMethods WHERE Active=TRUE");
            ComPtr<IEnumWbemClassObject> en;
            if (wql && q && SUCCEEDED(svc->ExecQuery(wql, q, WBEM_FLAG_FORWARD_ONLY | WBEM_FLAG_RETURN_IMMEDIATELY, nullptr, en.Put())) && en) {
                ComPtr<IWbemClassObject> instObj;
                ULONG ret = 0;
                if (SUCCEEDED(en->Next(500, 1, instObj.Put(), &ret)) && ret == 1 && instObj) {
                    VARIANT vPath{};
                    VariantInit(&vPath);
                    if (SUCCEEDED(instObj->Get(L"__RELPATH", 0, &vPath, nullptr, nullptr)) && vPath.vt == VT_BSTR && vPath.bstrVal) {
                        BSTR clsName = SysAllocString(L"WmiMonitorBrightnessMethods");
                        ComPtr<IWbemClassObject> clsObj;
                        if (clsName && SUCCEEDED(svc->GetObject(clsName, 0, nullptr, clsObj.Put(), nullptr)) && clsObj) {
                            BSTR mName = SysAllocString(L"WmiSetBrightness");
                            ComPtr<IWbemClassObject> inDef;
                            if (mName && SUCCEEDED(clsObj->GetMethod(mName, 0, inDef.Put(), nullptr)) && inDef) {
                                ComPtr<IWbemClassObject> inInst;
                                if (SUCCEEDED(inDef->SpawnInstance(0, inInst.Put())) && inInst) {
                                    VARIANT vt{}, vb{};
                                    VariantInit(&vt); vt.vt = VT_I4; vt.lVal = 1;
                                    VariantInit(&vb); vb.vt = VT_UI1; vb.bVal = static_cast<BYTE>(pct);
                                    inInst->Put(L"Timeout", 0, &vt, 0);
                                    inInst->Put(L"Brightness", 0, &vb, 0);
                                    if (SUCCEEDED(svc->ExecMethod(vPath.bstrVal, mName, 0, nullptr, inInst.Get(), nullptr, nullptr))) {
                                        applied = true;
                                        hasBrightness_ = true;
                                    }
                                }
                            }
                            if (mName) SysFreeString(mName);
                        }
                        if (clsName) SysFreeString(clsName);
                    }
                    VariantClear(&vPath);
                }
            }
            if (wql) SysFreeString(wql);
            if (q) SysFreeString(q);
        }
        if (ns) SysFreeString(ns);
    }
    if (applied) return;

    if (HMODULE dx = LoadLibraryW(L"dxva2.dll")) {
        using GetCntFn = BOOL(WINAPI*)(HMONITOR, LPDWORD);
        using GetPhysFn = BOOL(WINAPI*)(HMONITOR, DWORD, LPPHYSICAL_MONITOR);
        using GetBriFn = BOOL(WINAPI*)(HANDLE, LPDWORD, LPDWORD, LPDWORD);
        using SetBriFn = BOOL(WINAPI*)(HANDLE, DWORD);
        using DestFn = BOOL(WINAPI*)(DWORD, LPPHYSICAL_MONITOR);
        auto pCnt = reinterpret_cast<GetCntFn>(GetProcAddress(dx, "GetNumberOfPhysicalMonitorsFromHMONITOR"));
        auto pPhys = reinterpret_cast<GetPhysFn>(GetProcAddress(dx, "GetPhysicalMonitorsFromHMONITOR"));
        auto pGetB = reinterpret_cast<GetBriFn>(GetProcAddress(dx, "GetMonitorBrightness"));
        auto pSetB = reinterpret_cast<SetBriFn>(GetProcAddress(dx, "SetMonitorBrightness"));
        auto pDest = reinterpret_cast<DestFn>(GetProcAddress(dx, "DestroyPhysicalMonitors"));
        if (pCnt && pPhys && pGetB && pSetB && pDest) {
            HMONITOR mon = MonitorFromPoint({anchor_.monitorPx.left + 10, anchor_.monitorPx.top + 10}, MONITOR_DEFAULTTOPRIMARY);
            DWORD n = 0;
            if (pCnt(mon, &n) && n > 0 && n <= 8) {
                std::vector<PHYSICAL_MONITOR> pm(n);
                if (pPhys(mon, n, pm.data())) {
                    DWORD mn = 0, cur = 0, mx = 0;
                    if (pGetB(pm[0].hPhysicalMonitor, &mn, &cur, &mx) && mx > mn) {
                        DWORD target = mn + static_cast<DWORD>(std::lround((mx - mn) * (pct / 100.0)));
                        pSetB(pm[0].hPhysicalMonitor, target);
                    }
                    pDest(n, pm.data());
                }
            }
        }
        FreeLibrary(dx);
    }
}

void QuickPanel::RefreshPowerMode() {
    hasPowerMode_ = false;
    powerMode_ = 1;
    if (HMODULE pp = LoadLibraryW(L"powrprof.dll")) {
        using GetOverlayFn = DWORD(WINAPI*)(GUID*);
        if (auto pGet = reinterpret_cast<GetOverlayFn>(GetProcAddress(pp, "PowerGetEffectiveOverlayScheme"))) {
            GUID g{};
            if (pGet(&g) == ERROR_SUCCESS) {
                hasPowerMode_ = true;
                if (IsEqualGUID(g, kGuidPowerSaver)) powerMode_ = 0;
                else if (IsEqualGUID(g, kGuidBestPerf)) powerMode_ = 2;
                else powerMode_ = 1;
            }
        }
        FreeLibrary(pp);
    }
}

void QuickPanel::CyclePowerMode() {
    int next = (powerMode_ + 1) % 3;
    GUID target = GUID_NULL;
    if (next == 0) target = kGuidPowerSaver;
    else if (next == 2) target = kGuidBestPerf;

    if (HMODULE pp = LoadLibraryW(L"powrprof.dll")) {
        using SetOverlayFn = DWORD(WINAPI*)(const GUID*);
        if (auto pSet = reinterpret_cast<SetOverlayFn>(GetProcAddress(pp, "PowerSetActiveOverlayScheme"))) {
            if (pSet(&target) == ERROR_SUCCESS) {
                powerMode_ = next;
                hasPowerMode_ = true;
                FreeLibrary(pp);
                Paint();
                return;
            }
        }
        FreeLibrary(pp);
    }
    ShellExecuteW(hwnd_, L"open", L"ms-settings:powersleep", nullptr, nullptr, SW_SHOWNORMAL);
    Close();
}

void QuickPanel::RefreshBattery() {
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
    }
}

void QuickPanel::SendMediaKey(WORD vk) {
    SendKeyChord(vk);
}

void QuickPanel::ComputeLayout() {
    panelDipW_ = 356;
    const float pad = 14.0f;
    const float innerW = static_cast<float>(panelDipW_) - pad * 2.0f;

    if (page_ == QuickPage::Main) {
        float y = 14.0f;
        rSettingsBtn_ = {static_cast<float>(panelDipW_) - pad - 28.0f, y, static_cast<float>(panelDipW_) - pad, y + 26.0f};
        rDockCfgBtn_ = {rSettingsBtn_.left - 32.0f, y, rSettingsBtn_.left - 4.0f, y + 26.0f};
        y += 34.0f;

        const float gap = 8.0f;
        const float tileW = (innerW - gap * 2.0f) / 3.0f;
        const float tileH = 58.0f;
        for (int idx = 0; idx < 6; idx++) {
            int row = idx / 3;
            int col = idx % 3;
            float tx = pad + static_cast<float>(col) * (tileW + gap);
            float ty = y + static_cast<float>(row) * (tileH + gap);
            tiles_[idx].full = {tx, ty, tx + tileW, ty + tileH};
            tiles_[idx].hasSub = (idx == 0 || idx == 1); // Wi-Fi & Bluetooth have > network/device list
            if (tiles_[idx].hasSub) {
                tiles_[idx].mainAction = {tx, ty, tx + tileW - 26.0f, ty + tileH};
                tiles_[idx].subAction = {tx + tileW - 26.0f, ty, tx + tileW, ty + tileH};
            } else {
                tiles_[idx].mainAction = tiles_[idx].full;
                tiles_[idx].subAction = {};
            }
        }
        y += tileH * 2.0f + gap + 12.0f;

        if (media_.playing || !media_.title.empty()) {
            float mH = 58.0f;
            float btnSz = 26.0f;
            float bxRight = pad + innerW - 8.0f;
            float midY = y + mH * 0.5f;
            rMediaNext_ = {bxRight - btnSz, midY - btnSz * 0.5f, bxRight, midY + btnSz * 0.5f};
            rMediaPlay_ = {rMediaNext_.left - 4.0f - btnSz, midY - btnSz * 0.5f, rMediaNext_.left - 4.0f, midY + btnSz * 0.5f};
            rMediaPrev_ = {rMediaPlay_.left - 4.0f - btnSz, midY - btnSz * 0.5f, rMediaPlay_.left - 4.0f, midY + btnSz * 0.5f};
            y += mH + 10.0f;
        } else {
            rMediaPrev_ = rMediaPlay_ = rMediaNext_ = {};
        }

        // Brightness slider row (40 DIP)
        rBriTrack_ = {pad + 34.0f, y + 17.0f, pad + innerW - 40.0f, y + 23.0f};
        rBriHit_ = {rBriTrack_.left - 6.0f, y + 4.0f, rBriTrack_.right + 6.0f, y + 36.0f};
        y += 42.0f;

        // Volume slider row (40 DIP)
        rVolMute_ = {pad, y + 5.0f, pad + 28.0f, y + 35.0f};
        rVolSub_ = {pad + innerW - 28.0f, y + 5.0f, pad + innerW, y + 35.0f};
        rVolTrack_ = {pad + 34.0f, y + 17.0f, pad + innerW - 68.0f, y + 23.0f};
        rVolHit_ = {rVolTrack_.left - 6.0f, y + 4.0f, rVolTrack_.right + 6.0f, y + 36.0f};
        y += 46.0f;

        // Footer bar
        rBatBtn_ = {pad, y, pad + 190.0f, y + 28.0f};
        rAllSetBtn_ = {pad + innerW - 104.0f, y, pad + innerW, y + 28.0f};
        y += 38.0f;

        panelDipH_ = static_cast<int>(std::lround(y));
    } else {
        float y = 14.0f;
        rSubBack_ = {pad, y, pad + 180.0f, y + 28.0f};
        rSubToggle_ = {static_cast<float>(panelDipW_) - pad - 48.0f, y + 2.0f, static_cast<float>(panelDipW_) - pad, y + 26.0f};
        y += 38.0f;

        size_t count = 0;
        if (page_ == QuickPage::Wifi) count = wifiNets_.size();
        else if (page_ == QuickPage::Bluetooth) count = btDevices_.size();
        else if (page_ == QuickPage::Audio) count = audioDevs_.size();

        int visibleRows = std::clamp(static_cast<int>(count), 1, 6);
        const float rowH = 42.0f;
        const float rowGap = 5.0f;

        rListRows_.clear();
        int startIdx = std::max(0, scrollOffset_);
        int maxStart = std::max(0, static_cast<int>(count) - visibleRows);
        if (startIdx > maxStart) {
            scrollOffset_ = maxStart;
            startIdx = maxStart;
        }
        for (int v = 0; v < visibleRows && (startIdx + v) < static_cast<int>(count); v++) {
            float ry = y + static_cast<float>(v) * (rowH + rowGap);
            rListRows_.push_back({pad, ry, pad + innerW, ry + rowH});
        }
        float listBlock = static_cast<float>(visibleRows) * rowH + static_cast<float>(std::max(0, visibleRows - 1)) * rowGap;
        y += listBlock + 12.0f;

        rSubFooter_ = {pad, y, pad + innerW, y + 28.0f};
        y += 38.0f;
        panelDipH_ = static_cast<int>(std::lround(y));
    }
}

void QuickPanel::RepositionAndResize() {
    if (!hwnd_) return;
    ComputeLayout();

    float dpi = std::max(1.0f, anchor_.dpi);
    int pxW = std::max(1, static_cast<int>(std::lround(panelDipW_ * dpi)));
    int pxH = std::max(1, static_cast<int>(std::lround(panelDipH_ * dpi)));

    const RECT& mon = anchor_.monitorPx;
    const RECT& anc = anchor_.anchorScreenPx;
    int acx = (anc.left + anc.right) / 2;
    int acy = (anc.top + anc.bottom) / 2;
    int gap = static_cast<int>(std::lround(10.0f * dpi));

    int px = 0, py = 0;
    if (anchor_.dockPosition == 2) { // Left
        px = anc.right + gap;
        py = std::clamp(acy - pxH / 2, static_cast<int>(mon.top) + 10, static_cast<int>(mon.bottom) - pxH - 10);
    } else if (anchor_.dockPosition == 3) { // Right
        px = anc.left - pxW - gap;
        py = std::clamp(acy - pxH / 2, static_cast<int>(mon.top) + 10, static_cast<int>(mon.bottom) - pxH - 10);
    } else if (anchor_.dockPosition == 1) { // Top
        px = std::clamp(acx - pxW / 2, static_cast<int>(mon.left) + 10, static_cast<int>(mon.right) - pxW - 10);
        py = anc.bottom + gap;
    } else { // Bottom
        px = std::clamp(acx - pxW / 2, static_cast<int>(mon.left) + 10, static_cast<int>(mon.right) - pxW - 10);
        py = anc.top - pxH - gap;
    }

    D2D1_SIZE_U tSz = D2D1::SizeU(static_cast<UINT32>(pxW), static_cast<UINT32>(pxH));
    if (!rt_ && d2d_) {
        D2D1_RENDER_TARGET_PROPERTIES rp = D2D1::RenderTargetProperties(
            D2D1_RENDER_TARGET_TYPE_DEFAULT,
            D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE),
            96.0f * dpi, 96.0f * dpi);
        D2D1_HWND_RENDER_TARGET_PROPERTIES hp = D2D1::HwndRenderTargetProperties(
            hwnd_, tSz, D2D1_PRESENT_OPTIONS_IMMEDIATELY);
        if (SUCCEEDED(d2d_->CreateHwndRenderTarget(rp, hp, rt_.Put())) && rt_) {
            rt_->CreateSolidColorBrush(D2D1::ColorF(1, 1, 1, 1), brush_.Put());
            artDirty_ = true;
        }
    } else if (rt_) {
        rt_->SetDpi(96.0f * dpi, 96.0f * dpi);
        rt_->Resize(tSz);
    }

    SetWindowPos(hwnd_, HWND_TOPMOST, px, py, pxW, pxH, SWP_SHOWWINDOW);
}

void QuickPanel::DecodeMediaArt() {
    artDirty_ = false;
    artBmp_.Reset();
    if (!rt_ || !wic_ || media_.artBytes.empty()) return;

    ComPtr<IWICStream> stream;
    if (FAILED(wic_->CreateStream(stream.Put())) || !stream) return;
    if (FAILED(stream->InitializeFromMemory(media_.artBytes.data(), static_cast<DWORD>(media_.artBytes.size())))) return;
    ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(wic_->CreateDecoderFromStream(stream.Get(), nullptr, WICDecodeMetadataCacheOnLoad, dec.Put())) || !dec) return;
    ComPtr<IWICBitmapFrameDecode> frame;
    if (FAILED(dec->GetFrame(0, frame.Put())) || !frame) return;
    ComPtr<IWICFormatConverter> conv;
    if (FAILED(wic_->CreateFormatConverter(conv.Put())) || !conv) return;
    if (FAILED(conv->Initialize(frame.Get(), GUID_WICPixelFormat32bppPBGRA, WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom)))
        return;
    rt_->CreateBitmapFromWicBitmap(conv.Get(), nullptr, artBmp_.Put());
}

void QuickPanel::Paint() {
    if (!rt_ || !brush_ || !open_) return;
    if (artDirty_) DecodeMediaArt();

    const D2D1_SIZE_F sz = rt_->GetSize();
    const D2D1_COLOR_F acc = anchor_.accentA;
    const D2D1_COLOR_F acc2 = anchor_.accentB;
    const D2D1_COLOR_F hiAcc = LerpColor(acc, {1.0f, 1.0f, 1.0f, 1.0f}, 0.25f);
    const D2D1_COLOR_F mint = D2D1::ColorF(0.20f, 0.92f, 0.64f, 1.0f);
    ID2D1StrokeStyle* rStk = roundStroke_.Get();

    rt_->BeginDraw();
    rt_->Clear(D2D1::ColorF(0.045f, 0.062f, 0.105f, 1.0f));

    // Ambient dark-frosted wallpaper/song glow aura
    ComPtr<ID2D1LinearGradientBrush> bgGrad;
    D2D1_GRADIENT_STOP stops[3] = {
        {0.0f, D2D1::ColorF(acc.r * 0.28f + 0.045f, acc.g * 0.28f + 0.060f, acc.b * 0.30f + 0.105f, 1.0f)},
        {0.48f, D2D1::ColorF(acc2.r * 0.14f + 0.042f, acc2.g * 0.14f + 0.055f, acc2.b * 0.16f + 0.095f, 1.0f)},
        {1.0f, D2D1::ColorF(0.038f, 0.050f, 0.088f, 1.0f)}
    };
    ComPtr<ID2D1GradientStopCollection> sc;
    if (SUCCEEDED(rt_->CreateGradientStopCollection(stops, 3, sc.Put())) &&
        SUCCEEDED(rt_->CreateLinearGradientBrush(D2D1::LinearGradientBrushProperties({0, 0}, {sz.width, sz.height}), sc.Get(), bgGrad.Put()))) {
        rt_->FillRectangle({0, 0, sz.width, sz.height}, bgGrad.Get());
    }

    auto drawIconBtn = [&](const D2D1_RECT_F& r, bool hovered, bool activeTint = false) {
        if (hovered) {
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.14f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(r, 7.0f, 7.0f), brush_.Get());
        } else if (activeTint) {
            brush_->SetColor(D2D1::ColorF(acc.r, acc.g, acc.b, 0.18f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(r, 7.0f, 7.0f), brush_.Get());
        }
    };

    auto drawWifiMini = [&](float cx, float cy, bool on, int bars) {
        brush_->SetColor(on ? D2D1::ColorF(1, 1, 1, 0.96f) : D2D1::ColorF(1, 1, 1, 0.42f));
        rt_->FillEllipse(D2D1::Ellipse({cx, cy + 4.5f}, 1.5f, 1.5f), brush_.Get());
        for (int a = 1; a <= 3; a++) {
            float rad = 1.6f + a * 2.6f;
            brush_->SetColor((on && a <= bars) ? D2D1::ColorF(1, 1, 1, 0.94f) : D2D1::ColorF(1, 1, 1, 0.25f));
            ComPtr<ID2D1PathGeometry> pg;
            ComPtr<ID2D1GeometrySink> sink;
            if (d2d_ && SUCCEEDED(d2d_->CreatePathGeometry(pg.Put())) && SUCCEEDED(pg->Open(sink.Put()))) {
                float dotY = cy + 4.5f;
                sink->BeginFigure({cx + std::cos(-2.35f) * rad, dotY + std::sin(-2.35f) * rad}, D2D1_FIGURE_BEGIN_HOLLOW);
                sink->AddArc(D2D1::ArcSegment({cx + std::cos(-0.79f) * rad, dotY + std::sin(-0.79f) * rad},
                                              D2D1::SizeF(rad, rad), 0.0f, D2D1_SWEEP_DIRECTION_CLOCKWISE, D2D1_ARC_SIZE_SMALL));
                sink->EndFigure(D2D1_FIGURE_END_OPEN);
                sink->Close();
                rt_->DrawGeometry(pg.Get(), brush_.Get(), 1.6f, rStk);
            }
        }
    };

    auto drawSlider = [&](const D2D1_RECT_F& track, float normVal, bool enabled, bool hovered) {
        normVal = std::clamp(normVal, 0.0f, 1.0f);
        float cy = (track.top + track.bottom) * 0.5f;
        float fillX = track.left + (track.right - track.left) * normVal;

        brush_->SetColor(D2D1::ColorF(1, 1, 1, enabled ? 0.14f : 0.07f));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(track, 3.0f, 3.0f), brush_.Get());

        if (enabled && fillX > track.left + 2.0f) {
            D2D1_RECT_F fillR{track.left, track.top, fillX, track.bottom};
            brush_->SetColor(hiAcc);
            rt_->FillRoundedRectangle(D2D1::RoundedRect(fillR, 3.0f, 3.0f), brush_.Get());
        }
        float thumbR = hovered ? 8.2f : 7.0f;
        brush_->SetColor(D2D1::ColorF(0.05f, 0.07f, 0.12f, 0.90f));
        rt_->FillEllipse(D2D1::Ellipse({fillX, cy}, thumbR + 1.5f, thumbR + 1.5f), brush_.Get());
        brush_->SetColor(enabled ? D2D1::ColorF(1, 1, 1, 0.98f) : D2D1::ColorF(1, 1, 1, 0.35f));
        rt_->FillEllipse(D2D1::Ellipse({fillX, cy}, thumbR, thumbR), brush_.Get());
        if (enabled) {
            brush_->SetColor(hiAcc);
            rt_->FillEllipse(D2D1::Ellipse({fillX, cy}, 3.2f, 3.2f), brush_.Get());
        }
    };

    if (page_ == QuickPage::Main) {
        // Header
        brush_->SetColor(wifiOn_ && !connectedSsid_.empty() ? mint : hiAcc);
        rt_->FillEllipse(D2D1::Ellipse({19.0f, 27.0f}, 3.6f, 3.6f), brush_.Get());
        if (fmtTitle_) {
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.96f));
            rt_->DrawTextW(L"Control Center", 14, fmtTitle_.Get(), {28.0f, 14.0f, 240.0f, 40.0f}, brush_.Get());
        }

        // Top-right mini action icons (Dock Settings & Windows Settings)
        drawIconBtn(rDockCfgBtn_, hoverKind_ == 8);
        {
            float cx = (rDockCfgBtn_.left + rDockCfgBtn_.right) * 0.5f;
            float cy = (rDockCfgBtn_.top + rDockCfgBtn_.bottom) * 0.5f;
            brush_->SetColor(D2D1::ColorF(hiAcc.r, hiAcc.g, hiAcc.b, 0.92f));
            rt_->DrawRoundedRectangle(D2D1::RoundedRect({cx - 6.0f, cy - 4.0f, cx + 6.0f, cy + 4.0f}, 2.5f, 2.5f), brush_.Get(), 1.3f);
            rt_->FillEllipse(D2D1::Ellipse({cx, cy}, 1.8f, 1.8f), brush_.Get());
        }
        drawIconBtn(rSettingsBtn_, hoverKind_ == 7);
        {
            float cx = (rSettingsBtn_.left + rSettingsBtn_.right) * 0.5f;
            float cy = (rSettingsBtn_.top + rSettingsBtn_.bottom) * 0.5f;
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.85f));
            rt_->DrawEllipse(D2D1::Ellipse({cx, cy}, 4.8f, 4.8f), brush_.Get(), 1.6f);
            rt_->FillEllipse(D2D1::Ellipse({cx, cy}, 1.5f, 1.5f), brush_.Get());
        }

        // 2x3 Tile Metadata
        std::wstring btSub = btAvailable_ ? (btOn_ ? L"On" : L"Off") : L"Unavailable";
        if (btOn_) {
            for (const auto& bd : btDevices_) {
                if (bd.connected) {
                    btSub = TruncateText(bd.name, 11);
                    break;
                }
            }
        }
        std::wstring wifiSub = hasWifiIface_
            ? (wifiOn_ ? (connectedSsid_.empty() ? L"Not connected" : TruncateText(connectedSsid_, 11)) : L"Off")
            : L"Ethernet";
        std::wstring pwrSub = (powerMode_ == 0) ? L"Efficiency" : ((powerMode_ == 2) ? L"Performance" : L"Balanced");
        std::wstring audSub = ShortAudioDeviceLabel(activeAudioName_);

        struct TileDef {
            const wchar_t* title;
            std::wstring sub;
            bool active;
        } defs[6] = {
            {L"Wi-Fi", wifiSub, wifiOn_},
            {L"Bluetooth", btSub, btOn_},
            {L"Audio", audSub, !volMuted_},
            {L"Power", pwrSub, powerMode_ != 1},
            {L"Project", L"Displays", false},
            {L"Snip", L"Screen", false}
        };

        for (int i = 0; i < 6; i++) {
            const TileRects& tr = tiles_[i];
            const TileDef& td = defs[i];
            bool hovMain = (hoverKind_ == 1 && hoverIdx_ == i);
            bool hovSub = (hoverKind_ == 2 && hoverIdx_ == i);

            if (td.active) {
                brush_->SetColor(D2D1::ColorF(acc.r * 0.45f + 0.10f, acc.g * 0.45f + 0.14f, acc.b * 0.48f + 0.20f, hovMain ? 0.92f : 0.78f));
            } else {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, hovMain ? 0.13f : 0.075f));
            }
            rt_->FillRoundedRectangle(D2D1::RoundedRect(tr.full, 10.0f, 10.0f), brush_.Get());

            if (td.active) {
                brush_->SetColor(D2D1::ColorF(hiAcc.r, hiAcc.g, hiAcc.b, 0.65f));
                rt_->DrawRoundedRectangle(D2D1::RoundedRect(tr.full, 10.0f, 10.0f), brush_.Get(), 1.0f);
            } else {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.11f));
                rt_->DrawRoundedRectangle(D2D1::RoundedRect(tr.full, 10.0f, 10.0f), brush_.Get(), 1.0f);
            }

            if (tr.hasSub) {
                if (hovSub) {
                    brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.18f));
                    rt_->FillRoundedRectangle(D2D1::RoundedRect(tr.subAction, 9.0f, 9.0f), brush_.Get());
                }
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.16f));
                rt_->DrawLine({tr.subAction.left, tr.full.top + 10.0f}, {tr.subAction.left, tr.full.bottom - 10.0f}, brush_.Get(), 1.0f);
                float sx = (tr.subAction.left + tr.subAction.right) * 0.5f;
                float sy = (tr.subAction.top + tr.subAction.bottom) * 0.5f;
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.88f));
                rt_->DrawLine({sx - 2.0f, sy - 4.0f}, {sx + 2.5f, sy}, brush_.Get(), 1.5f, rStk);
                rt_->DrawLine({sx + 2.5f, sy}, {sx - 2.0f, sy + 4.0f}, brush_.Get(), 1.5f, rStk);
            }

            // Tile Icon
            float ix = tr.full.left + 16.0f;
            float iy = tr.full.top + 17.0f;
            if (i == 0) {
                drawWifiMini(ix, iy, wifiOn_, wifiOn_ ? 3 : 0);
            } else if (i == 1) {
                brush_->SetColor(td.active ? D2D1::ColorF(1, 1, 1, 0.98f) : D2D1::ColorF(1, 1, 1, 0.72f));
                rt_->DrawLine({ix, iy - 6.0f}, {ix, iy + 6.0f}, brush_.Get(), 1.5f, rStk);
                rt_->DrawLine({ix, iy - 6.0f}, {ix + 4.0f, iy - 2.5f}, brush_.Get(), 1.4f, rStk);
                rt_->DrawLine({ix + 4.0f, iy - 2.5f}, {ix - 3.0f, iy + 3.0f}, brush_.Get(), 1.4f, rStk);
                rt_->DrawLine({ix, iy + 6.0f}, {ix + 4.0f, iy + 2.5f}, brush_.Get(), 1.4f, rStk);
                rt_->DrawLine({ix + 4.0f, iy + 2.5f}, {ix - 3.0f, iy - 3.0f}, brush_.Get(), 1.4f, rStk);
            } else if (i == 2) {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.92f));
                rt_->DrawRoundedRectangle(D2D1::RoundedRect({ix - 5.0f, iy - 5.0f, ix + 5.0f, iy + 5.0f}, 2.5f, 2.5f), brush_.Get(), 1.4f);
                rt_->FillEllipse(D2D1::Ellipse({ix, iy}, 2.2f, 2.2f), brush_.Get());
            } else if (i == 3) {
                D2D1_COLOR_F pc = (powerMode_ == 0) ? mint : ((powerMode_ == 2) ? D2D1::ColorF(0.98f, 0.78f, 0.24f, 0.96f) : D2D1::ColorF(1, 1, 1, 0.88f));
                brush_->SetColor(pc);
                rt_->DrawLine({ix + 1.0f, iy - 6.0f}, {ix - 3.0f, iy + 0.5f}, brush_.Get(), 1.6f, rStk);
                rt_->DrawLine({ix - 3.0f, iy + 0.5f}, {ix + 1.0f, iy + 0.5f}, brush_.Get(), 1.6f, rStk);
                rt_->DrawLine({ix + 1.0f, iy + 0.5f}, {ix - 1.0f, iy + 6.0f}, brush_.Get(), 1.6f, rStk);
            } else if (i == 4) {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.86f));
                rt_->DrawRoundedRectangle(D2D1::RoundedRect({ix - 6.0f, iy - 5.0f, ix + 3.0f, iy + 3.0f}, 1.5f, 1.5f), brush_.Get(), 1.3f);
                rt_->DrawRoundedRectangle(D2D1::RoundedRect({ix - 2.0f, iy - 2.0f, ix + 6.0f, iy + 5.0f}, 1.5f, 1.5f), brush_.Get(), 1.3f);
            } else {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.86f));
                rt_->DrawRoundedRectangle(D2D1::RoundedRect({ix - 5.5f, iy - 5.0f, ix + 5.5f, iy + 5.0f}, 2.0f, 2.0f), brush_.Get(), 1.3f);
                rt_->FillEllipse(D2D1::Ellipse({ix, iy}, 1.8f, 1.8f), brush_.Get());
            }

            float txtRight = tr.hasSub ? (tr.subAction.left - 4.0f) : (tr.full.right - 6.0f);
            if (fmtBody_) {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, td.active ? 0.98f : 0.90f));
                rt_->DrawTextW(td.title, static_cast<UINT32>(wcslen(td.title)), fmtBody_.Get(),
                               {tr.full.left + 8.0f, tr.full.top + 26.0f, txtRight, tr.full.top + 42.0f},
                               brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            if (fmtSmall_) {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, td.active ? 0.84f : 0.54f));
                rt_->DrawTextW(td.sub.c_str(), static_cast<UINT32>(td.sub.size()), fmtSmall_.Get(),
                               {tr.full.left + 8.0f, tr.full.top + 40.0f, txtRight, tr.full.bottom - 2.0f},
                               brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }

        // Now Playing Mini-Card
        if ((media_.playing || !media_.title.empty()) && rMediaPlay_.right > rMediaPlay_.left) {
            float mTop = rMediaPlay_.top - 16.0f;
            D2D1_RECT_F mBox{14.0f, mTop, static_cast<float>(panelDipW_) - 14.0f, mTop + 58.0f};
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.08f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect(mBox, 10.0f, 10.0f), brush_.Get());
            brush_->SetColor(D2D1::ColorF(hiAcc.r, hiAcc.g, hiAcc.b, 0.28f));
            rt_->DrawRoundedRectangle(D2D1::RoundedRect(mBox, 10.0f, 10.0f), brush_.Get(), 1.0f);

            float textLeft = mBox.left + 10.0f;
            if (artBmp_) {
                D2D1_RECT_F aR{mBox.left + 8.0f, mBox.top + 8.0f, mBox.left + 50.0f, mBox.top + 50.0f};
                rt_->DrawBitmap(artBmp_.Get(), aR, 1.0f, D2D1_BITMAP_INTERPOLATION_MODE_LINEAR);
                textLeft = aR.right + 10.0f;
            }
            std::wstring mT = media_.title.empty() ? L"Now Playing" : TruncateText(media_.title, 20);
            std::wstring mA = media_.artist.empty() ? L"Media" : TruncateText(media_.artist, 22);
            if (fmtBody_) {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.96f));
                rt_->DrawTextW(mT.c_str(), static_cast<UINT32>(mT.size()), fmtBody_.Get(),
                               {textLeft, mBox.top + 9.0f, rMediaPrev_.left - 6.0f, mBox.top + 28.0f}, brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            if (fmtSmall_) {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.62f));
                rt_->DrawTextW(mA.c_str(), static_cast<UINT32>(mA.size()), fmtSmall_.Get(),
                               {textLeft, mBox.top + 28.0f, rMediaPrev_.left - 6.0f, mBox.top + 46.0f}, brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }

            drawIconBtn(rMediaPrev_, hoverKind_ == 11);
            drawIconBtn(rMediaPlay_, hoverKind_ == 12, true);
            drawIconBtn(rMediaNext_, hoverKind_ == 13);
            // Draw transport glyphs cleanly
            auto drawTri = [&](float cx, float cy, bool right) {
                float d = right ? 4.5f : -4.5f;
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.94f));
                rt_->DrawLine({cx - d * 0.7f, cy - 4.0f}, {cx + d * 0.7f, cy}, brush_.Get(), 1.8f, rStk);
                rt_->DrawLine({cx + d * 0.7f, cy}, {cx - d * 0.7f, cy + 4.0f}, brush_.Get(), 1.8f, rStk);
            };
            drawTri((rMediaPrev_.left + rMediaPrev_.right) * 0.5f, (rMediaPrev_.top + rMediaPrev_.bottom) * 0.5f, false);
            drawTri((rMediaNext_.left + rMediaNext_.right) * 0.5f, (rMediaNext_.top + rMediaNext_.bottom) * 0.5f, true);
            {
                float px = (rMediaPlay_.left + rMediaPlay_.right) * 0.5f;
                float py = (rMediaPlay_.top + rMediaPlay_.bottom) * 0.5f;
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.98f));
                if (media_.playing) {
                    rt_->DrawLine({px - 2.5f, py - 4.5f}, {px - 2.5f, py + 4.5f}, brush_.Get(), 2.0f, rStk);
                    rt_->DrawLine({px + 2.5f, py - 4.5f}, {px + 2.5f, py + 4.5f}, brush_.Get(), 2.0f, rStk);
                } else {
                    rt_->DrawLine({px - 3.0f, py - 4.5f}, {px + 4.0f, py}, brush_.Get(), 1.9f, rStk);
                    rt_->DrawLine({px + 4.0f, py}, {px - 3.0f, py + 4.5f}, brush_.Get(), 1.9f, rStk);
                    rt_->DrawLine({px - 3.0f, py + 4.5f}, {px - 3.0f, py - 4.5f}, brush_.Get(), 1.9f, rStk);
                }
            }
        }

        // Brightness slider
        {
            float cy = (rBriTrack_.top + rBriTrack_.bottom) * 0.5f;
            float sx = 27.0f;
            brush_->SetColor(D2D1::ColorF(1, 1, 1, hasBrightness_ ? 0.92f : 0.42f));
            rt_->DrawEllipse(D2D1::Ellipse({sx, cy}, 4.2f, 4.2f), brush_.Get(), 1.5f);
            for (int r = 0; r < 8; r++) {
                float ang = static_cast<float>(r) * 0.785398f;
                rt_->DrawLine({sx + std::cos(ang) * 6.5f, cy + std::sin(ang) * 6.5f},
                              {sx + std::cos(ang) * 8.2f, cy + std::sin(ang) * 8.2f}, brush_.Get(), 1.3f, rStk);
            }
            drawSlider(rBriTrack_, static_cast<float>(brightnessPct_) / 100.0f, hasBrightness_, hoverKind_ == 3 || draggingSlider_ == 1);
            wchar_t bBuf[16];
            if (hasBrightness_) swprintf_s(bBuf, L"%d%%", brightnessPct_);
            else wcscpy_s(bBuf, L"--");
            if (fmtSmall_) {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, hasBrightness_ ? 0.85f : 0.45f));
                rt_->DrawTextW(bBuf, static_cast<UINT32>(wcslen(bBuf)), fmtSmall_.Get(),
                               {rBriTrack_.right + 8.0f, cy - 10.0f, static_cast<float>(panelDipW_) - 12.0f, cy + 10.0f}, brush_.Get());
            }
        }

        // Volume slider
        {
            float cy = (rVolTrack_.top + rVolTrack_.bottom) * 0.5f;
            drawIconBtn(rVolMute_, hoverKind_ == 5);
            float vx = (rVolMute_.left + rVolMute_.right) * 0.5f;
            brush_->SetColor(volMuted_ ? D2D1::ColorF(0.96f, 0.36f, 0.38f, 0.95f) : D2D1::ColorF(1, 1, 1, 0.94f));
            rt_->FillRoundedRectangle(D2D1::RoundedRect({vx - 6.0f, cy - 3.0f, vx - 1.5f, cy + 3.0f}, 1.0f, 1.0f), brush_.Get());
            rt_->DrawLine({vx - 1.5f, cy - 3.0f}, {vx + 2.0f, cy - 6.0f}, brush_.Get(), 1.8f, rStk);
            rt_->DrawLine({vx + 2.0f, cy - 6.0f}, {vx + 2.0f, cy + 6.0f}, brush_.Get(), 1.8f, rStk);
            rt_->DrawLine({vx + 2.0f, cy + 6.0f}, {vx - 1.5f, cy + 3.0f}, brush_.Get(), 1.8f, rStk);

            drawSlider(rVolTrack_, volMuted_ ? 0.0f : volLevel_, true, hoverKind_ == 4 || draggingSlider_ == 2);
            wchar_t vBuf[16];
            int vPct = volMuted_ ? 0 : static_cast<int>(std::lround(volLevel_ * 100.0f));
            swprintf_s(vBuf, L"%d%%", vPct);
            if (fmtSmall_) {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.85f));
                rt_->DrawTextW(vBuf, static_cast<UINT32>(wcslen(vBuf)), fmtSmall_.Get(),
                               {rVolTrack_.right + 8.0f, cy - 10.0f, rVolSub_.left - 2.0f, cy + 10.0f}, brush_.Get());
            }

            drawIconBtn(rVolSub_, hoverKind_ == 6);
            float sx = (rVolSub_.left + rVolSub_.right) * 0.5f;
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.88f));
            rt_->DrawLine({sx - 2.0f, cy - 4.0f}, {sx + 2.5f, cy}, brush_.Get(), 1.5f, rStk);
            rt_->DrawLine({sx + 2.5f, cy}, {sx - 2.0f, cy + 4.0f}, brush_.Get(), 1.5f, rStk);
        }

        // Footer bar (Battery + All Windows Settings)
        {
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.10f));
            rt_->DrawLine({14.0f, rBatBtn_.top - 5.0f}, {static_cast<float>(panelDipW_) - 14.0f, rBatBtn_.top - 5.0f}, brush_.Get(), 1.0f);

            if (hasBat_) {
                drawIconBtn(rBatBtn_, hoverKind_ == 9);
                float cy = (rBatBtn_.top + rBatBtn_.bottom) * 0.5f;
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.85f));
                rt_->DrawRoundedRectangle(D2D1::RoundedRect({rBatBtn_.left + 4.0f, cy - 5.0f, rBatBtn_.left + 22.0f, cy + 5.0f}, 2.0f, 2.0f), brush_.Get(), 1.2f);
                brush_->SetColor(batCharging_ ? mint : D2D1::ColorF(0.92f, 0.96f, 1.0f, 0.92f));
                float bw = std::max(2.0f, 14.0f * (batPct_ / 100.0f));
                rt_->FillRoundedRectangle(D2D1::RoundedRect({rBatBtn_.left + 6.0f, cy - 3.0f, rBatBtn_.left + 6.0f + bw, cy + 3.0f}, 1.0f, 1.0f), brush_.Get());

                std::wstring bTxt = std::to_wstring(batPct_) + L"%";
                if (batCharging_) bTxt += (batPct_ >= 99) ? L" · Full" : L" · Charging";
                else if (batMinutes_ > 0) bTxt += L" · " + std::to_wstring(batMinutes_ / 60) + L"h " + std::to_wstring(batMinutes_ % 60) + L"m";
                if (fmtSmall_) {
                    brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.85f));
                    rt_->DrawTextW(bTxt.c_str(), static_cast<UINT32>(bTxt.size()), fmtSmall_.Get(),
                                   {rBatBtn_.left + 28.0f, rBatBtn_.top, rBatBtn_.right, rBatBtn_.bottom}, brush_.Get());
                }
            }
            drawIconBtn(rAllSetBtn_, hoverKind_ == 10);
            if (fmtSmall_) {
                fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_CENTER);
                brush_->SetColor(D2D1::ColorF(hiAcc.r, hiAcc.g, hiAcc.b, 0.96f));
                rt_->DrawTextW(L"All Settings >", 14, fmtSmall_.Get(), rAllSetBtn_, brush_.Get());
                fmtSmall_->SetTextAlignment(DWRITE_TEXT_ALIGNMENT_LEADING);
            }
        }
    } else {
        // Sub-pages: Wi-Fi Networks, Bluetooth Devices, or Sound Output Devices
        drawIconBtn(rSubBack_, hoverKind_ == 14);
        {
            float cy = (rSubBack_.top + rSubBack_.bottom) * 0.5f;
            float ax = rSubBack_.left + 10.0f;
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.92f));
            rt_->DrawLine({ax + 4.0f, cy - 4.5f}, {ax - 1.0f, cy}, brush_.Get(), 1.6f, rStk);
            rt_->DrawLine({ax - 1.0f, cy}, {ax + 4.0f, cy + 4.5f}, brush_.Get(), 1.6f, rStk);
        }
        const wchar_t* hdr = (page_ == QuickPage::Wifi) ? L"Wi-Fi Networks"
                           : ((page_ == QuickPage::Bluetooth) ? L"Bluetooth Devices" : L"Output Device");
        if (fmtTitle_) {
            brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.96f));
            rt_->DrawTextW(hdr, static_cast<UINT32>(wcslen(hdr)), fmtTitle_.Get(),
                           {rSubBack_.left + 24.0f, rSubBack_.top, rSubBack_.right + 20.0f, rSubBack_.bottom}, brush_.Get());
        }

        // Top-right toggle pill
        bool subOn = (page_ == QuickPage::Wifi) ? wifiOn_ : ((page_ == QuickPage::Bluetooth) ? btOn_ : !volMuted_);
        brush_->SetColor(subOn ? D2D1::ColorF(hiAcc.r, hiAcc.g, hiAcc.b, 0.88f) : D2D1::ColorF(1, 1, 1, 0.16f));
        rt_->FillRoundedRectangle(D2D1::RoundedRect(rSubToggle_, 12.0f, 12.0f), brush_.Get());
        float kX = subOn ? (rSubToggle_.right - 12.0f) : (rSubToggle_.left + 12.0f);
        float kY = (rSubToggle_.top + rSubToggle_.bottom) * 0.5f;
        brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.98f));
        rt_->FillEllipse(D2D1::Ellipse({kX, kY}, 8.0f, 8.0f), brush_.Get());

        if (rListRows_.empty()) {
            const wchar_t* emptyMsg = (page_ == QuickPage::Wifi) ? (wifiOn_ ? L"Scanning networks..." : L"Wi-Fi is turned off")
                                    : ((page_ == QuickPage::Bluetooth) ? L"No paired Bluetooth devices found" : L"No active audio outputs");
            if (fmtSmall_) {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.62f));
                rt_->DrawTextW(emptyMsg, static_cast<UINT32>(wcslen(emptyMsg)), fmtSmall_.Get(), {18.0f, 62.0f, 330.0f, 94.0f}, brush_.Get());
            }
        }

        for (size_t v = 0; v < rListRows_.size(); v++) {
            size_t itemIdx = static_cast<size_t>(scrollOffset_) + v;
            const D2D1_RECT_F& row = rListRows_[v];
            bool hov = (hoverKind_ == 17 && hoverIdx_ == static_cast<int>(v));

            bool isConn = false;
            std::wstring mainTxt, subTxt;
            int sig = 0;

            if (page_ == QuickPage::Wifi && itemIdx < wifiNets_.size()) {
                const auto& w = wifiNets_[itemIdx];
                isConn = w.connected;
                mainTxt = TruncateText(w.ssid, 25);
                subTxt = w.connected ? L"Connected · Click to disconnect"
                       : (w.hasProfile ? L"Saved network" : (w.secured ? L"Secured" : L"Open"));
                sig = w.signal;
            } else if (page_ == QuickPage::Bluetooth && itemIdx < btDevices_.size()) {
                const auto& b = btDevices_[itemIdx];
                isConn = b.connected;
                mainTxt = TruncateText(b.name, 26);
                subTxt = b.connected ? L"Connected" : L"Paired";
            } else if (page_ == QuickPage::Audio && itemIdx < audioDevs_.size()) {
                const auto& a = audioDevs_[itemIdx];
                isConn = a.active;
                mainTxt = TruncateText(a.name, 28);
                subTxt = a.active ? L"Current output device" : L"Click to switch output";
            }

            if (isConn) {
                brush_->SetColor(D2D1::ColorF(acc.r * 0.35f + 0.08f, acc.g * 0.35f + 0.12f, acc.b * 0.38f + 0.16f, hov ? 0.90f : 0.72f));
            } else {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, hov ? 0.14f : 0.06f));
            }
            rt_->FillRoundedRectangle(D2D1::RoundedRect(row, 8.0f, 8.0f), brush_.Get());
            if (isConn) {
                brush_->SetColor(D2D1::ColorF(mint.r, mint.g, mint.b, 0.72f));
                rt_->DrawRoundedRectangle(D2D1::RoundedRect(row, 8.0f, 8.0f), brush_.Get(), 1.0f);
            }

            float cy = (row.top + row.bottom) * 0.5f;
            if (page_ == QuickPage::Wifi) {
                int bars = (sig >= 70) ? 3 : ((sig >= 35) ? 2 : 1);
                drawWifiMini(row.left + 16.0f, cy, true, bars);
            } else {
                brush_->SetColor(isConn ? mint : D2D1::ColorF(1, 1, 1, 0.72f));
                rt_->FillEllipse(D2D1::Ellipse({row.left + 16.0f, cy}, 4.0f, 4.0f), brush_.Get());
            }

            if (fmtBody_) {
                brush_->SetColor(D2D1::ColorF(1, 1, 1, 0.96f));
                rt_->DrawTextW(mainTxt.c_str(), static_cast<UINT32>(mainTxt.size()), fmtBody_.Get(),
                               {row.left + 32.0f, row.top + 4.0f, row.right - 12.0f, row.top + 22.0f}, brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
            if (fmtSmall_) {
                brush_->SetColor(isConn ? mint : D2D1::ColorF(1, 1, 1, 0.55f));
                rt_->DrawTextW(subTxt.c_str(), static_cast<UINT32>(subTxt.size()), fmtSmall_.Get(),
                               {row.left + 32.0f, row.top + 21.0f, row.right - 12.0f, row.bottom - 3.0f}, brush_.Get(), D2D1_DRAW_TEXT_OPTIONS_CLIP);
            }
        }

        drawIconBtn(rSubFooter_, hoverKind_ == 16);
        const wchar_t* fTxt = (page_ == QuickPage::Wifi) ? L"More Wi-Fi settings >"
                            : ((page_ == QuickPage::Bluetooth) ? L"Manage Bluetooth devices >" : L"Volume mixer & Sound settings >");
        if (fmtSmall_) {
            brush_->SetColor(D2D1::ColorF(hiAcc.r, hiAcc.g, hiAcc.b, 0.95f));
            rt_->DrawTextW(fTxt, static_cast<UINT32>(wcslen(fTxt)), fmtSmall_.Get(),
                           {rSubFooter_.left + 6.0f, rSubFooter_.top, rSubFooter_.right, rSubFooter_.bottom}, brush_.Get());
        }
    }

    HRESULT hr = rt_->EndDraw();
    if (hr == D2DERR_RECREATE_TARGET) {
        artBmp_.Reset();
        brush_.Reset();
        rt_.Reset();
    }
}

LRESULT CALLBACK QuickPanel::WndProcStatic(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    QuickPanel* q = nullptr;
    if (msg == WM_NCCREATE) {
        auto* cs = reinterpret_cast<CREATESTRUCTW*>(lp);
        q = static_cast<QuickPanel*>(cs->lpCreateParams);
        SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(q));
    } else {
        q = reinterpret_cast<QuickPanel*>(GetWindowLongPtrW(hwnd, GWLP_USERDATA));
    }
    return q ? q->WndProc(hwnd, msg, wp, lp) : DefWindowProcW(hwnd, msg, wp, lp);
}

LRESULT QuickPanel::WndProc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp) {
    const float dpi = std::max(1.0f, anchor_.dpi);
    switch (msg) {
        case WM_ERASEBKGND:
            return 1;
        case WM_PAINT: {
            PAINTSTRUCT ps{};
            BeginPaint(hwnd, &ps);
            Paint();
            EndPaint(hwnd, &ps);
            return 0;
        }
        case WM_ACTIVATE:
            if (LOWORD(wp) == WA_INACTIVE) {
                Close();
            }
            return 0;
        case WM_KEYDOWN:
            if (wp == VK_ESCAPE) {
                Close();
                return 0;
            }
            return 0;
        case WM_MOUSEMOVE: {
            float fx = static_cast<float>(GET_X_LPARAM(lp)) / dpi;
            float fy = static_cast<float>(GET_Y_LPARAM(lp)) / dpi;

            if (draggingSlider_ == 1) {
                float norm = (fx - rBriTrack_.left) / std::max(1.0f, rBriTrack_.right - rBriTrack_.left);
                SetBrightnessPct(static_cast<int>(std::lround(std::clamp(norm, 0.0f, 1.0f) * 100.0f)));
                Paint();
                return 0;
            }
            if (draggingSlider_ == 2) {
                float norm = (fx - rVolTrack_.left) / std::max(1.0f, rVolTrack_.right - rVolTrack_.left);
                SetVolume01(std::clamp(norm, 0.0f, 1.0f));
                Paint();
                return 0;
            }

            int nk = 0, ni = -1;
            if (page_ == QuickPage::Main) {
                if (PtInRectF(rSettingsBtn_, fx, fy)) nk = 7;
                else if (PtInRectF(rDockCfgBtn_, fx, fy)) nk = 8;
                else if (PtInRectF(rBriHit_, fx, fy)) nk = 3;
                else if (PtInRectF(rVolHit_, fx, fy)) nk = 4;
                else if (PtInRectF(rVolMute_, fx, fy)) nk = 5;
                else if (PtInRectF(rVolSub_, fx, fy)) nk = 6;
                else if (hasBat_ && PtInRectF(rBatBtn_, fx, fy)) nk = 9;
                else if (PtInRectF(rAllSetBtn_, fx, fy)) nk = 10;
                else if ((media_.playing || !media_.title.empty()) && PtInRectF(rMediaPrev_, fx, fy)) nk = 11;
                else if ((media_.playing || !media_.title.empty()) && PtInRectF(rMediaPlay_, fx, fy)) nk = 12;
                else if ((media_.playing || !media_.title.empty()) && PtInRectF(rMediaNext_, fx, fy)) nk = 13;
                else {
                    for (int i = 0; i < 6; i++) {
                        if (tiles_[i].hasSub && PtInRectF(tiles_[i].subAction, fx, fy)) { nk = 2; ni = i; break; }
                        if (PtInRectF(tiles_[i].mainAction, fx, fy)) { nk = 1; ni = i; break; }
                    }
                }
            } else {
                if (PtInRectF(rSubBack_, fx, fy)) nk = 14;
                else if (PtInRectF(rSubToggle_, fx, fy)) nk = 15;
                else if (PtInRectF(rSubFooter_, fx, fy)) nk = 16;
                else {
                    for (int v = 0; v < static_cast<int>(rListRows_.size()); v++) {
                        if (PtInRectF(rListRows_[v], fx, fy)) { nk = 17; ni = v; break; }
                    }
                }
            }
            if (nk != hoverKind_ || ni != hoverIdx_) {
                hoverKind_ = nk;
                hoverIdx_ = ni;
                Paint();
            }
            return 0;
        }
        case WM_LBUTTONDOWN: {
            float fx = static_cast<float>(GET_X_LPARAM(lp)) / dpi;
            float fy = static_cast<float>(GET_Y_LPARAM(lp)) / dpi;
            if (page_ == QuickPage::Main) {
                if (hasBrightness_ && PtInRectF(rBriHit_, fx, fy)) {
                    draggingSlider_ = 1;
                    SetCapture(hwnd);
                    float norm = (fx - rBriTrack_.left) / std::max(1.0f, rBriTrack_.right - rBriTrack_.left);
                    SetBrightnessPct(static_cast<int>(std::lround(std::clamp(norm, 0.0f, 1.0f) * 100.0f)));
                    Paint();
                    return 0;
                }
                if (PtInRectF(rVolHit_, fx, fy)) {
                    draggingSlider_ = 2;
                    SetCapture(hwnd);
                    float norm = (fx - rVolTrack_.left) / std::max(1.0f, rVolTrack_.right - rVolTrack_.left);
                    SetVolume01(std::clamp(norm, 0.0f, 1.0f));
                    Paint();
                    return 0;
                }
            }
            return 0;
        }
        case WM_LBUTTONUP: {
            float fx = static_cast<float>(GET_X_LPARAM(lp)) / dpi;
            float fy = static_cast<float>(GET_Y_LPARAM(lp)) / dpi;
            if (draggingSlider_ != 0) {
                draggingSlider_ = 0;
                if (GetCapture() == hwnd) ReleaseCapture();
                Paint();
                return 0;
            }
            if (page_ == QuickPage::Main) {
                if (PtInRectF(rSettingsBtn_, fx, fy) || PtInRectF(rAllSetBtn_, fx, fy)) {
                    ShellExecuteW(hwnd_, L"open", L"ms-settings:", nullptr, nullptr, SW_SHOWNORMAL);
                    Close();
                    return 0;
                }
                if (PtInRectF(rDockCfgBtn_, fx, fy)) {
                    Close();
                    if (onOpenDockSettings_) onOpenDockSettings_();
                    return 0;
                }
                if (PtInRectF(rVolMute_, fx, fy)) { ToggleMute(); return 0; }
                if (PtInRectF(rVolSub_, fx, fy)) {
                    page_ = QuickPage::Audio;
                    scrollOffset_ = 0;
                    RefreshAudioDevices();
                    RepositionAndResize();
                    Paint();
                    return 0;
                }
                if (hasBat_ && PtInRectF(rBatBtn_, fx, fy)) {
                    ShellExecuteW(hwnd_, L"open", L"ms-settings:powersleep", nullptr, nullptr, SW_SHOWNORMAL);
                    Close();
                    return 0;
                }
                if (media_.playing || !media_.title.empty()) {
                    if (PtInRectF(rMediaPrev_, fx, fy)) { SendMediaKey(VK_MEDIA_PREV_TRACK); return 0; }
                    if (PtInRectF(rMediaPlay_, fx, fy)) {
                        SendMediaKey(VK_MEDIA_PLAY_PAUSE);
                        media_.playing = !media_.playing;
                        Paint();
                        return 0;
                    }
                    if (PtInRectF(rMediaNext_, fx, fy)) { SendMediaKey(VK_MEDIA_NEXT_TRACK); return 0; }
                }
                for (int i = 0; i < 6; i++) {
                    if (tiles_[i].hasSub && PtInRectF(tiles_[i].subAction, fx, fy)) {
                        page_ = (i == 0) ? QuickPage::Wifi : QuickPage::Bluetooth;
                        scrollOffset_ = 0;
                        if (page_ == QuickPage::Wifi) RefreshWifi(true);
                        else RefreshBluetooth();
                        RepositionAndResize();
                        Paint();
                        return 0;
                    }
                    if (PtInRectF(tiles_[i].mainAction, fx, fy)) {
                        if (i == 0) ToggleWifiRadio();
                        else if (i == 1) ToggleBluetoothRadio();
                        else if (i == 2) {
                            page_ = QuickPage::Audio;
                            scrollOffset_ = 0;
                            RefreshAudioDevices();
                            RepositionAndResize();
                            Paint();
                        } else if (i == 3) CyclePowerMode();
                        else if (i == 4) { Close(); SendKeyChord(VK_LWIN, 'P'); }
                        else if (i == 5) { Close(); Sleep(80); SendKeyChord(VK_LWIN, VK_LSHIFT, 'S'); }
                        return 0;
                    }
                }
            } else {
                if (PtInRectF(rSubBack_, fx, fy)) {
                    page_ = QuickPage::Main;
                    scrollOffset_ = 0;
                    RepositionAndResize();
                    Paint();
                    return 0;
                }
                if (PtInRectF(rSubToggle_, fx, fy)) {
                    if (page_ == QuickPage::Wifi) ToggleWifiRadio();
                    else if (page_ == QuickPage::Bluetooth) ToggleBluetoothRadio();
                    else ToggleMute();
                    return 0;
                }
                if (PtInRectF(rSubFooter_, fx, fy)) {
                    const wchar_t* uri = (page_ == QuickPage::Wifi) ? L"ms-settings:network-wifi"
                                       : ((page_ == QuickPage::Bluetooth) ? L"ms-settings:bluetooth" : L"ms-settings:apps-volume");
                    ShellExecuteW(hwnd_, L"open", uri, nullptr, nullptr, SW_SHOWNORMAL);
                    Close();
                    return 0;
                }
                for (size_t v = 0; v < rListRows_.size(); v++) {
                    if (!PtInRectF(rListRows_[v], fx, fy)) continue;
                    size_t idx = static_cast<size_t>(scrollOffset_) + v;
                    if (page_ == QuickPage::Wifi) {
                        ConnectOrDisconnectWifi(idx);
                    } else if (page_ == QuickPage::Bluetooth) {
                        ToggleBluetoothDevice(idx);
                    } else if (page_ == QuickPage::Audio && idx < audioDevs_.size()) {
                        SwitchAudioDevice(audioDevs_[idx].id);
                    }
                    return 0;
                }
            }
            return 0;
        }
        case WM_CAPTURECHANGED:
            draggingSlider_ = 0;
            return 0;
        case WM_MOUSEWHEEL: {
            int delta = GET_WHEEL_DELTA_WPARAM(wp);
            if (page_ == QuickPage::Main) {
                float step = (delta > 0) ? 0.04f : -0.04f;
                SetVolume01(volLevel_ + step);
                Paint();
            } else {
                int total = static_cast<int>((page_ == QuickPage::Wifi) ? wifiNets_.size()
                          : ((page_ == QuickPage::Bluetooth) ? btDevices_.size() : audioDevs_.size()));
                int maxScroll = std::max(0, total - 6);
                scrollOffset_ = std::clamp(scrollOffset_ + ((delta > 0) ? -1 : 1), 0, maxScroll);
                ComputeLayout();
                Paint();
            }
            return 0;
        }
    }
    return DefWindowProcW(hwnd, msg, wp, lp);
}
