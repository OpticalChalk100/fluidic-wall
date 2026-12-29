#pragma once
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <dxgi1_2.h>
#include <d2d1_1.h>
#include <dwrite.h>
#include <wincodec.h>
#include <shellapi.h>
#include <shlobj.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

template <typename T>
struct ComPtr {
    T* ptr = nullptr;
    ComPtr() = default;
    ComPtr(T* p) : ptr(p) {}
    ComPtr(const ComPtr& o) : ptr(o.ptr) { if (ptr) ptr->AddRef(); }
    ComPtr(ComPtr&& o) noexcept : ptr(o.ptr) { o.ptr = nullptr; }
    ~ComPtr() { Reset(); }
    ComPtr& operator=(const ComPtr& o) {
        if (this != &o) {
            if (o.ptr) o.ptr->AddRef();
            Reset();
            ptr = o.ptr;
        }
        return *this;
    }
    ComPtr& operator=(ComPtr&& o) noexcept {
        if (this != &o) {
            Reset();
            ptr = o.ptr;
            o.ptr = nullptr;
        }
        return *this;
    }
    void Reset() {
        if (ptr) {
            ptr->Release();
            ptr = nullptr;
        }
    }
    T* Get() const { return ptr; }
    operator T*() const { return ptr; }
    T** Put() { Reset(); return &ptr; }
    void** PutVoid() { return reinterpret_cast<void**>(Put()); }
    T* operator->() const { return ptr; }
    explicit operator bool() const { return ptr != nullptr; }
};

inline std::wstring Utf8ToWide(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w(n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), w.data(), n);
    return w;
}

inline std::string WideToUtf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), (int)w.size(), s.data(), n, nullptr, nullptr);
    return s;
}

inline std::wstring GetWallDataDir() {
    wchar_t* appData = nullptr;
    std::wstring dir;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &appData)) && appData) {
        dir = std::wstring(appData) + L"\\FluidicWall";
        CoTaskMemFree(appData);
    } else {
        dir = L".\\FluidicWallData";
    }
    CreateDirectoryW(dir.c_str(), nullptr);
    CreateDirectoryW((dir + L"\\Library").c_str(), nullptr);
    CreateDirectoryW((dir + L"\\ThumbCache").c_str(), nullptr);
    return dir;
}

// Minimal recursive-descent JSON value for Store.json and SucroseInfo.json
struct JsonVal {
    enum Type { Null, Bool, Num, Str, Arr, Obj };
    Type type = Null;
    bool b = false;
    double num = 0.0;
    std::string str;
    std::vector<JsonVal> arr;
    std::vector<std::pair<std::string, JsonVal>> obj;

    const JsonVal* Get(const char* key) const {
        if (type != Obj) return nullptr;
        for (const auto& kv : obj) {
            if (kv.first == key) return &kv.second;
        }
        return nullptr;
    }
    std::string StrVal(const char* key, const std::string& def = "") const {
        if (auto* v = Get(key)) {
            if (v->type == Str) return v->str;
        }
        return def;
    }
    int IntVal(const char* key, int def = 0) const {
        if (auto* v = Get(key)) {
            if (v->type == Num) return static_cast<int>(v->num);
        }
        return def;
    }
    bool BoolVal(const char* key, bool def = false) const {
        if (auto* v = Get(key)) {
            if (v->type == Bool) return v->b;
        }
        return def;
    }
};

inline JsonVal ParseJson(const std::string& src) {
    size_t pos = 0;
    auto skip = [&]() {
        while (pos < src.size() && (unsigned char)src[pos] <= ' ') pos++;
    };
    auto parseStr = [&]() -> std::string {
        if (pos >= src.size() || src[pos] != '"') return {};
        pos++;
        std::string out;
        while (pos < src.size()) {
            char c = src[pos++];
            if (c == '"') break;
            if (c == '\\' && pos < src.size()) {
                char e = src[pos++];
                if (e == 'n') out += '\n';
                else if (e == 'r') out += '\r';
                else if (e == 't') out += '\t';
                else if (e == 'u' && pos + 4 <= src.size()) {
                    unsigned cp = (unsigned)strtoul(src.substr(pos, 4).c_str(), nullptr, 16);
                    pos += 4;
                    if (cp < 0x80) out += (char)cp;
                    else if (cp < 0x800) {
                        out += (char)(0xC0 | (cp >> 6));
                        out += (char)(0x80 | (cp & 0x3F));
                    } else {
                        out += (char)(0xE0 | (cp >> 12));
                        out += (char)(0x80 | ((cp >> 6) & 0x3F));
                        out += (char)(0x80 | (cp & 0x3F));
                    }
                } else out += e;
            } else {
                out += c;
            }
        }
        return out;
    };

    auto parseAny = [&](auto& self) -> JsonVal {
        skip();
        JsonVal v;
        if (pos >= src.size()) return v;
        char c = src[pos];
        if (c == '{') {
            v.type = JsonVal::Obj;
            pos++;
            skip();
            if (pos < src.size() && src[pos] == '}') { pos++; return v; }
            while (pos < src.size()) {
                skip();
                std::string k = parseStr();
                skip();
                if (pos < src.size() && src[pos] == ':') pos++;
                JsonVal val = self(self);
                v.obj.emplace_back(std::move(k), std::move(val));
                skip();
                if (pos < src.size() && src[pos] == ',') { pos++; continue; }
                if (pos < src.size() && src[pos] == '}') { pos++; break; }
                break;
            }
        } else if (c == '[') {
            v.type = JsonVal::Arr;
            pos++;
            skip();
            if (pos < src.size() && src[pos] == ']') { pos++; return v; }
            while (pos < src.size()) {
                v.arr.push_back(self(self));
                skip();
                if (pos < src.size() && src[pos] == ',') { pos++; continue; }
                if (pos < src.size() && src[pos] == ']') { pos++; break; }
                break;
            }
        } else if (c == '"') {
            v.type = JsonVal::Str;
            v.str = parseStr();
        } else if (c == 't' && src.compare(pos, 4, "true") == 0) {
            v.type = JsonVal::Bool; v.b = true; pos += 4;
        } else if (c == 'f' && src.compare(pos, 5, "false") == 0) {
            v.type = JsonVal::Bool; v.b = false; pos += 5;
        } else if (c == 'n' && src.compare(pos, 4, "null") == 0) {
            v.type = JsonVal::Null; pos += 4;
        } else if (c == '-' || (c >= '0' && c <= '9')) {
            v.type = JsonVal::Num;
            char* endp = nullptr;
            v.num = strtod(src.c_str() + pos, &endp);
            if (endp && endp > src.c_str() + pos) pos = static_cast<size_t>(endp - src.c_str());
            else pos++;
        } else {
            pos++;
        }
        return v;
    };
    return parseAny(parseAny);
}

enum class WallpaperKind : int {
    Shader = 0,
    Video = 1,
    Gif = 2,
    Image = 3,
    Web = 4
};

struct MonitorSlotConfig {
    int monitorIndex = 0;
    WallpaperKind kind = WallpaperKind::Shader;
    int shaderIndex = 0;
    std::wstring mediaPath;
};

struct LocalWallpaper {
    std::wstring id;
    std::wstring title;
    std::wstring author;
    std::wstring path; // For Shader, stores shader index string "0".."7" or .hlsl file
    std::wstring thumbPath;
    WallpaperKind kind = WallpaperKind::Shader;
    int shaderIndex = 0;
    bool fromSucrose = false;
};

struct StoreEntry {
    std::string id;       // e.g. "Abstract Fluid Colorful-1"
    std::wstring title;
    std::string category;
    std::string relSource; // e.g. "src/Abstract"
    std::string coverFile; // e.g. "thumbnail.jpg"
    bool isAdult = false;
    bool isNsfw = false;
};

struct WallSettings {
    WallpaperKind activeKind = WallpaperKind::Shader;
    int shaderIndex = 0;
    std::wstring mediaPath;
    bool paused = false;
    bool muteAudio = true;
    int pauseRule = 0; // 0 = Maximized / >=95% / Fullscreen, 1 = Fullscreen Only, 2 = Never
    bool autoPauseBattery = false;
    bool launchAtLogin = true;
    bool allowNsfw = false;
    int targetFps = 60;
    bool dockEnabled = true;   // true = Interactive FluidicDock synced with FluidicIsland (toggle off anytime in Gallery)
    int dockPosition = 0;      // 0=Bottom, 1=Top, 2=Left, 3=Right
    int dockShape = 1;         // 0=Floating Pill, 1=Split Islands, 2=macOS Magnify Dock, 3=Full Bar, 4=Icons Only, 5=Cyber Chamfer
    int dockAlign = 0;         // 0=Center, 1=Left/Start, 2=Spread
    int dockHoverFx = 0;       // 0=macOS Magnify, 1=Bounce Lift, 2=Neon Halo, 3=Subtle
    int dockIconSize = 1;      // 0=Compact 28px, 1=Standard 36px, 2=Large 44px
    int dockCorners = 2;       // 0=Sharp, 1=Soft Rounded, 2=Full Pill
    int taskbarStyle = 12;     // 12 = Liquid Cover & Wall (wallpaper idle, song cover when playing)
    int taskbarWidthMode = 1;  // kept for compatibility
    int taskbarOpacity = 2;    // 0=Light, 1=Balanced, 2=Rich
    bool taskbarGlow = true;
    bool dockShowSearch = true;
    bool dockShowClock = true;
    bool dockFollowVideo = true;  // Dock accent follows colors of video playing on screen
    bool dockReserveSpace = true; // Reserve workarea with SHAppBarMessage when hiding native taskbar
    int activeMonitorTarget = -1; // -1 = Sync All / Primary, >=0 = specific monitor index
    std::vector<MonitorSlotConfig> monitorSlots;
};
