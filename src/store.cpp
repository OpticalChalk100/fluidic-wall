#include "store.hpp"
#include "video_shader_renderer.hpp"
#include <winhttp.h>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>

namespace {

std::wstring UrlEncodePathSegment(const std::string& s) {
    std::wstring out;
    for (unsigned char c : s) {
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
            c == '-' || c == '_' || c == '.' || c == '/') {
            out += static_cast<wchar_t>(c);
        } else {
            wchar_t buf[8];
            swprintf_s(buf, L"%%%02X", c);
            out += buf;
        }
    }
    return out;
}

std::wstring SanitizeName(const std::wstring& s) {
    std::wstring out;
    for (wchar_t c : s) {
        if (c == L'<' || c == L'>' || c == L':' || c == L'"' || c == L'/' ||
            c == L'\\' || c == L'|' || c == L'?' || c == L'*') {
            out += L'_';
        } else {
            out += c;
        }
    }
    if (out.empty()) out = L"Wallpaper";
    return out;
}

bool HasExt(const std::wstring& path, const std::vector<const wchar_t*>& exts) {
    auto dot = path.find_last_of(L'.');
    if (dot == std::wstring::npos) return false;
    std::wstring ext = path.substr(dot);
    for (auto& c : ext) c = towlower(c);
    for (const wchar_t* e : exts) {
        if (ext == e) return true;
    }
    return false;
}

bool HttpGetToBuffer(const std::wstring& url, std::string& outBody) {
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {};
    wchar_t path[2048] = {};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return false;

    HINTERNET ses = WinHttpOpen(L"FluidicWall/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (!ses) return false;
    WinHttpSetTimeouts(ses, 5000, 5000, 8000, 15000);
    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    if (!con) { WinHttpCloseHandle(ses); return false; }
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET req = WinHttpOpenRequest(con, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!req) { WinHttpCloseHandle(con); WinHttpCloseHandle(ses); return false; }

    bool ok = false;
    if (WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
        DWORD status = 0, ssz = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &ssz, nullptr);
        if (status >= 200 && status < 300) {
            outBody.clear();
            DWORD avail = 0;
            while (WinHttpQueryDataAvailable(req, &avail) && avail > 0) {
                std::string chunk(avail, '\0');
                DWORD read = 0;
                if (WinHttpReadData(req, chunk.data(), avail, &read) && read > 0) {
                    outBody.append(chunk.data(), read);
                } else break;
                if (outBody.size() > 150ULL * 1024 * 1024) break;
            }
            ok = !outBody.empty();
        }
    }
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}

bool HttpDownloadFile(const std::wstring& url, const std::wstring& destPath, WallpaperStore::ProgressCb onProgress = nullptr) {
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[256] = {};
    wchar_t path[2048] = {};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 256;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 2048;
    if (!WinHttpCrackUrl(url.c_str(), 0, 0, &uc)) return false;

    HINTERNET ses = WinHttpOpen(L"FluidicWall/1.0", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, nullptr, nullptr, 0);
    if (!ses) return false;
    WinHttpSetTimeouts(ses, 5000, 5000, 8000, 15000);
    HINTERNET con = WinHttpConnect(ses, host, uc.nPort, 0);
    if (!con) { WinHttpCloseHandle(ses); return false; }
    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    HINTERNET req = WinHttpOpenRequest(con, L"GET", path, nullptr, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!req) { WinHttpCloseHandle(con); WinHttpCloseHandle(ses); return false; }

    std::wstring tmpPath = destPath + L".part";
    bool ok = false;
    if (WinHttpSendRequest(req, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(req, nullptr)) {
        DWORD status = 0, ssz = sizeof(status);
        WinHttpQueryHeaders(req, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, nullptr, &status, &ssz, nullptr);

        uint64_t totalBytes = 0;
        wchar_t lenBuf[64] = {};
        DWORD lsz = sizeof(lenBuf);
        if (WinHttpQueryHeaders(req, WINHTTP_QUERY_CONTENT_LENGTH, nullptr, lenBuf, &lsz, nullptr)) {
            totalBytes = _wcstoui64(lenBuf, nullptr, 10);
        }

        if (status >= 200 && status < 300) {
            std::ofstream out(WideToUtf8(tmpPath), std::ios::binary | std::ios::trunc);
            if (out.is_open()) {
                uint64_t downloaded = 0;
                uint64_t lastNotify = 0;
                if (onProgress) onProgress(0, totalBytes);
                std::vector<char> buf(65536);
                DWORD read = 0;
                bool writeOk = true;
                while (WinHttpReadData(req, buf.data(), static_cast<DWORD>(buf.size()), &read) && read > 0) {
                    out.write(buf.data(), static_cast<std::streamsize>(read));
                    if (!out.good()) { writeOk = false; break; }
                    downloaded += read;
                    if (onProgress && (downloaded - lastNotify >= 65536 || (totalBytes > 0 && downloaded >= totalBytes))) {
                        onProgress(downloaded, totalBytes);
                        lastNotify = downloaded;
                    }
                    if (downloaded > 200ULL * 1024 * 1024) { writeOk = false; break; }
                }
                out.close();
                if (writeOk && downloaded > 0) {
                    if (onProgress) onProgress(downloaded, totalBytes > 0 ? totalBytes : downloaded);
                    MoveFileExW(tmpPath.c_str(), destPath.c_str(), MOVEFILE_REPLACE_EXISTING);
                    ok = true;
                } else {
                    DeleteFileW(tmpPath.c_str());
                }
            }
        }
    }
    WinHttpCloseHandle(req);
    WinHttpCloseHandle(con);
    WinHttpCloseHandle(ses);
    return ok;
}

std::wstring FindMediaInFolder(const std::wstring& dir, WallpaperKind& outKind, std::wstring& outTitle, std::wstring& outThumb) {
    std::ifstream infoIn(WideToUtf8(dir + L"\\SucroseInfo.json"), std::ios::binary);
    std::wstring preferredSrc;
    if (infoIn.is_open()) {
        std::string raw((std::istreambuf_iterator<char>(infoIn)), std::istreambuf_iterator<char>());
        JsonVal j = ParseJson(raw);
        std::string t = j.StrVal("Title");
        if (!t.empty()) outTitle = Utf8ToWide(t);
        std::string s = j.StrVal("Source");
        if (!s.empty() && s.rfind("http", 0) != 0) preferredSrc = Utf8ToWide(s);
        std::string th = j.StrVal("Thumbnail");
        if (!th.empty()) {
            std::wstring cand = dir + L"\\" + Utf8ToWide(th);
            if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES) outThumb = cand;
        }
    }

    auto classify = [&](const std::wstring& fn) -> bool {
        if (HasExt(fn, {L".mp4", L".mkv", L".webm", L".mov", L".avi"})) { outKind = WallpaperKind::Video; return true; }
        if (HasExt(fn, {L".html", L".htm"})) { outKind = WallpaperKind::Web; return true; }
        if (HasExt(fn, {L".hlsl", L".glsl", L".frag"})) { outKind = WallpaperKind::Shader; return true; }
        if (HasExt(fn, {L".gif"})) { outKind = WallpaperKind::Gif; return true; }
        if (HasExt(fn, {L".jpg", L".jpeg", L".png", L".webp", L".bmp"})) { outKind = WallpaperKind::Image; return true; }
        return false;
    };

    WIN32_FIND_DATAW fd{};
    HANDLE h = FindFirstFileW((dir + L"\\*").c_str(), &fd);
    std::wstring bestVid, bestWeb, bestGif, bestImg;
    if (h != INVALID_HANDLE_VALUE) {
        do {
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
            std::wstring fn = fd.cFileName;
            if (_wcsicmp(fn.c_str(), L"thumbnail.jpg") == 0 || _wcsicmp(fn.c_str(), L"thumbnail.png") == 0 || _wcsicmp(fn.c_str(), L"preview.gif") == 0) {
                if (outThumb.empty() || _wcsicmp(fn.c_str(), L"thumbnail.jpg") == 0) outThumb = dir + L"\\" + fn;
                continue;
            }
            if (HasExt(fn, {L".mp4", L".mkv", L".webm", L".mov"})) bestVid = dir + L"\\" + fn;
            else if (_wcsicmp(fn.c_str(), L"index.html") == 0 || HasExt(fn, {L".html", L".htm"})) {
                if (bestWeb.empty() || _wcsicmp(fn.c_str(), L"index.html") == 0) bestWeb = dir + L"\\" + fn;
            }
            else if (HasExt(fn, {L".gif"}) && bestGif.empty()) bestGif = dir + L"\\" + fn;
            else if (HasExt(fn, {L".jpg", L".jpeg", L".png", L".webp"}) && bestImg.empty()) bestImg = dir + L"\\" + fn;
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    }

    if (!preferredSrc.empty()) {
        std::wstring cand = dir + L"\\" + preferredSrc;
        if (GetFileAttributesW(cand.c_str()) != INVALID_FILE_ATTRIBUTES && classify(cand)) {
            if (outThumb.empty() && (outKind == WallpaperKind::Image || outKind == WallpaperKind::Gif)) outThumb = cand;
            return cand;
        }
    }
    if (!bestWeb.empty()) { outKind = WallpaperKind::Web; return bestWeb; }
    if (!bestVid.empty()) { outKind = WallpaperKind::Video; return bestVid; }
    if (!bestGif.empty()) { outKind = WallpaperKind::Gif; if (outThumb.empty()) outThumb = bestGif; return bestGif; }
    if (!bestImg.empty()) { outKind = WallpaperKind::Image; if (outThumb.empty()) outThumb = bestImg; return bestImg; }
    return {};
}

uint64_t Fnv1a(const std::wstring& s) {
    uint64_t h = 14695981039346656037ULL;
    for (wchar_t c : s) {
        h ^= static_cast<uint64_t>(c);
        h *= 1099511628211ULL;
    }
    return h;
}

bool ContainsAsciiWord(const std::string& hayLower, const char* wordLower) {
    size_t wlen = strlen(wordLower);
    size_t pos = 0;
    auto isWordCh = [](unsigned char c) { return std::isalnum(c) != 0; };
    while ((pos = hayLower.find(wordLower, pos)) != std::string::npos) {
        bool leftOk = (pos == 0) || !isWordCh(static_cast<unsigned char>(hayLower[pos - 1]));
        bool rightOk = (pos + wlen >= hayLower.size()) || !isWordCh(static_cast<unsigned char>(hayLower[pos + wlen]));
        if (leftOk && rightOk) return true;
        pos += 1;
    }
    return false;
}

bool IsNsfwStoreItem(const std::string& idUtf8, const std::string& catUtf8) {
    std::string hay;
    hay.reserve(idUtf8.size() + catUtf8.size() + 1);
    for (unsigned char c : idUtf8) hay += static_cast<char>(std::tolower(c));
    hay += ' ';
    for (unsigned char c : catUtf8) hay += static_cast<char>(std::tolower(c));

    static const char* kNsfwWords[] = {
        "nsfw", "ecchi", "hentai", "lewd", "nude", "naked", "bikini", "lingerie",
        "swimsuit", "succubus", "babe", "maid", "sexy", "erotic",
        "seductive", "boudoir", "pinup", "pin-up", "oppai", "ahegao", "cleavage",
        "panties", "topless", "swimming"
    };
    for (const char* w : kNsfwWords) {
        if (ContainsAsciiWord(hay, w)) return true;
    }
    static const char* kNsfwPhrases[] = {
        "bunny girl", "girl bunny", "hot spring", "hot summer girl", "in the pool",
        "pool girl", "night beach", "summer beach", "dressing room", "china dress"
    };
    for (const char* p : kNsfwPhrases) {
        if (hay.find(p) != std::string::npos) return true;
    }
    return false;
}

} // namespace

WallpaperStore::WallpaperStore() {
    dataDir_ = GetWallDataDir();
    libraryDir_ = dataDir_ + L"\\Library";
    thumbDir_ = dataDir_ + L"\\ThumbCache";
    catalogPath_ = dataDir_ + L"\\Store.json";

    auto seedIfMissing = [&](const wchar_t* name, const char* content) {
        std::wstring p = libraryDir_ + L"\\" + name;
        if (GetFileAttributesW(p.c_str()) == INVALID_FILE_ATTRIBUTES) {
            std::ofstream out(WideToUtf8(p), std::ios::binary | std::ios::trunc);
            if (out.is_open()) out << content;
        }
    };
    seedIfMissing(L"Interactive_Neural_Mesh.html", R"HTML(<!doctype html><html><head><meta charset="utf-8"><style>
html,body{margin:0;height:100%;overflow:hidden;background:#050811}canvas{display:block;width:100%;height:100%}
</style></head><body><canvas id="c"></canvas><script>
const c=document.getElementById('c'),x=c.getContext('2d');let w=0,h=0,paused=false,st={beat:0,bass:0,mid:0,high:0,mx:.5,my:.5,accentA:'#2EE0C8',accentB:'#6185F5'};
function rsz(){w=c.width=innerWidth;h=c.height=innerHeight}addEventListener('resize',rsz);rsz();
const N=68,pts=Array.from({length:N},()=>({x:Math.random()*w,y:Math.random()*h,vx:(Math.random()-.5)*.6,vy:(Math.random()-.5)*.6}));
window.fluidicPause=p=>{paused=p};window.fluidicOnAudio=s=>{st=s};
function draw(){if(!paused){x.fillStyle='rgba(5,8,17,0.22)';x.fillRect(0,0,w,h);
const mx=st.mx*w,my=st.my*h,boost=1+st.beat*1.8+st.bass*1.5;
for(let i=0;i<N;i++){const p=pts[i];p.x+=p.vx*boost;p.y+=p.vy*boost;
if(p.x<0||p.x>w)p.vx*=-1;if(p.y<0||p.y>h)p.vy*=-1;
const dm=Math.hypot(p.x-mx,p.y-my);if(dm<190){p.x+=(p.x-mx)*.015;p.y+=(p.y-my)*.015;}
for(let j=i+1;j<N;j++){const q=pts[j],d=Math.hypot(p.x-q.x,p.y-q.y);
if(d<155){x.strokeStyle=st.accentA;x.globalAlpha=(1-d/155)*(.28+st.beat*.45);x.beginPath();x.moveTo(p.x,p.y);x.lineTo(q.x,q.y);x.stroke();}}
x.globalAlpha=.85;x.fillStyle=i%2?st.accentA:st.accentB;x.beginPath();x.arc(p.x,p.y,2+st.bass*2.5,0,6.283);x.fill();}}
requestAnimationFrame(draw);}requestAnimationFrame(draw);
</script></body></html>)HTML");
    seedIfMissing(L"Shadertoy_Spectral_Caustics.glsl", R"GLSL(
void mainImage(out vec4 fragColor, in vec2 fragCoord) {
    vec2 uv = (fragCoord - 0.5 * iResolution.xy) / iResolution.y;
    vec2 m = (iMouse.xy / iResolution.xy) - 0.5;
    uv += m * 0.18;
    float t = iTime * 0.55 + iAudio.w * 2.0;
    vec3 col = vec3(0.02, 0.03, 0.07);
    for (float i = 1.0; i < 6.0; i += 1.0) {
        uv.x += 0.25 / i * sin(i * 2.8 * uv.y + t + i * 1.1);
        uv.y += 0.25 / i * cos(i * 2.4 * uv.x + t * 0.9);
        float d = abs(uv.x + uv.y) * (1.2 + i * 0.35);
        vec3 c = mix(iAccentA.rgb, iAccentB.rgb, i / 5.0);
        col += c * (0.014 + iAudio.x * 0.025) / (d + 0.045);
    }
    fragColor = vec4(col, 1.0);
}
)GLSL");
}

std::vector<LocalWallpaper> WallpaperStore::ScanLocalAndBuiltin() const {
    std::vector<LocalWallpaper> list;
    int sc = VideoShaderRenderer::BuiltinShaderCount();
    for (int i = 0; i < sc; i++) {
        auto info = VideoShaderRenderer::GetBuiltinShader(i);
        LocalWallpaper w;
        w.id = L"builtin:" + std::to_wstring(i);
        w.title = info.name;
        w.author = info.subtitle;
        w.kind = WallpaperKind::Shader;
        w.shaderIndex = i;
        std::wstring sp = thumbDir_ + L"\\shader_" + std::to_wstring(i) + L".png";
        if (GetFileAttributesW(sp.c_str()) != INVALID_FILE_ATTRIBUTES) w.thumbPath = sp;
        list.push_back(std::move(w));
    }

    auto scanDir = [&](const std::wstring& rootDir, bool fromSucrose) {
        WIN32_FIND_DATAW fd{};
        HANDLE h = FindFirstFileW((rootDir + L"\\*").c_str(), &fd);
        if (h == INVALID_HANDLE_VALUE) return;
        do {
            std::wstring fn = fd.cFileName;
            if (fn == L"." || fn == L"..") continue;
            std::wstring full = rootDir + L"\\" + fn;
            if (fd.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) {
                WallpaperKind k = WallpaperKind::Video;
                std::wstring title = fn;
                std::wstring thumb;
                std::wstring media = FindMediaInFolder(full, k, title, thumb);
                if (!media.empty()) {
                    LocalWallpaper item;
                    item.id = (fromSucrose ? L"sucrose:" : L"local:") + fn;
                    item.title = title;
                    item.author = (k == WallpaperKind::Web) ? L"Interactive Web"
                                : ((k == WallpaperKind::Video) ? L"HD Video"
                                : ((k == WallpaperKind::Shader) ? L"GLSL / HLSL Shader"
                                : ((k == WallpaperKind::Gif) ? L"Animated GIF" : L"Image")));
                    item.path = media;
                    item.thumbPath = thumb;
                    item.kind = k;
                    item.fromSucrose = fromSucrose;
                    list.push_back(std::move(item));
                }
            } else {
                WallpaperKind k = WallpaperKind::Video;
                bool ok = false;
                if (HasExt(fn, {L".mp4", L".mkv", L".webm", L".mov", L".avi"})) { k = WallpaperKind::Video; ok = true; }
                else if (HasExt(fn, {L".html", L".htm"})) { k = WallpaperKind::Web; ok = true; }
                else if (HasExt(fn, {L".gif"})) { k = WallpaperKind::Gif; ok = true; }
                else if (HasExt(fn, {L".jpg", L".jpeg", L".png", L".webp", L".bmp"})) { k = WallpaperKind::Image; ok = true; }
                else if (HasExt(fn, {L".hlsl", L".glsl", L".frag"})) { k = WallpaperKind::Shader; ok = true; }
                if (ok) {
                    LocalWallpaper item;
                    item.id = L"file:" + fn;
                    item.title = fn;
                    item.author = (k == WallpaperKind::Web) ? L"Interactive HTML"
                                : ((k == WallpaperKind::Shader) ? L"Custom Shader" : L"Local File");
                    item.path = full;
                    item.kind = k;
                    if (k == WallpaperKind::Image || k == WallpaperKind::Gif) item.thumbPath = full;
                    item.shaderIndex = -1;
                    list.push_back(std::move(item));
                }
            }
        } while (FindNextFileW(h, &fd));
        FindClose(h);
    };

    scanDir(libraryDir_, false);
    return list;
}

bool WallpaperStore::EnsureVideoThumbnail(const LocalWallpaper& item, std::wstring& outThumbPath) const {
    if (!item.thumbPath.empty() && GetFileAttributesW(item.thumbPath.c_str()) != INVALID_FILE_ATTRIBUTES) {
        outThumbPath = item.thumbPath;
        return true;
    }
    if (item.path.empty() || item.kind != WallpaperKind::Video) return false;

    wchar_t buf[64];
    swprintf_s(buf, L"vid_%016llx.jpg", Fnv1a(item.path));
    outThumbPath = thumbDir_ + L"\\" + buf;
    if (GetFileAttributesW(outThumbPath.c_str()) != INVALID_FILE_ATTRIBUTES) return true;

    // Extract clean frame at 1s using ffmpeg if present on system
    std::wstring cmd = L"ffmpeg.exe -y -ss 00:00:01 -i \"" + item.path +
                       L"\" -frames:v 1 -vf scale=320:-1 -q:v 4 \"" + outThumbPath + L"\"";
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESHOWWINDOW;
    si.wShowWindow = SW_HIDE;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr, nullptr, &si, &pi)) {
        WaitForSingleObject(pi.hProcess, 4000);
        CloseHandle(pi.hProcess);
        CloseHandle(pi.hThread);
    }
    return GetFileAttributesW(outThumbPath.c_str()) != INVALID_FILE_ATTRIBUTES;
}

bool WallpaperStore::DeleteLocalWallpaper(const LocalWallpaper& item) {
    if (item.id.rfind(L"builtin:", 0) == 0) return false;
    std::error_code ec;
    auto clearReadOnly = [&](const std::filesystem::path& p) {
        std::error_code pec;
        if (std::filesystem::is_directory(p, pec)) {
            for (const auto& entry : std::filesystem::recursive_directory_iterator(p, pec)) {
                DWORD attr = GetFileAttributesW(entry.path().c_str());
                if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_READONLY)) {
                    SetFileAttributesW(entry.path().c_str(), attr & ~FILE_ATTRIBUTE_READONLY);
                }
            }
        } else {
            DWORD attr = GetFileAttributesW(p.c_str());
            if (attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_READONLY)) {
                SetFileAttributesW(p.c_str(), attr & ~FILE_ATTRIBUTE_READONLY);
            }
        }
    };

    if (item.id.rfind(L"local:", 0) == 0) {
        std::wstring folder = libraryDir_ + L"\\" + item.id.substr(6);
        clearReadOnly(folder);
        for (int attempt = 0; attempt < 20; attempt++) {
            std::filesystem::remove_all(folder, ec);
            if (!std::filesystem::exists(folder, ec)) return true;
            Sleep(40);
        }
        return !std::filesystem::exists(folder, ec);
    }
    if (item.id.rfind(L"file:", 0) == 0 && !item.path.empty()) {
        clearReadOnly(item.path);
        for (int attempt = 0; attempt < 20; attempt++) {
            std::filesystem::remove(item.path, ec);
            if (!std::filesystem::exists(item.path, ec)) return true;
            Sleep(40);
        }
        return !std::filesystem::exists(item.path, ec);
    }
    return false;
}

bool WallpaperStore::LoadOrFetchCatalog(std::vector<StoreEntry>& outEntries, std::vector<CategoryCount>& outCategories, bool forceRefresh) {
    outEntries.clear();
    outCategories.clear();

    std::string raw;
    if (!forceRefresh) {
        std::ifstream f(WideToUtf8(catalogPath_), std::ios::binary);
        if (f.is_open()) {
            raw.assign((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
        }
    }

    if (raw.empty() || forceRefresh) {
        if (!HttpGetToBuffer(L"https://raw.githubusercontent.com/Taiizor/Store/develop/src/Store.json", raw)) {
            if (raw.empty()) return false;
        } else {
            std::ofstream cf(WideToUtf8(catalogPath_), std::ios::binary | std::ios::trunc);
            if (cf.is_open()) cf.write(raw.data(), static_cast<std::streamsize>(raw.size()));
        }
    }

    JsonVal root = ParseJson(raw);
    const JsonVal* cats = root.Get("Categories");
    if (!cats || cats->type != JsonVal::Obj) return false;

    for (const auto& catKv : cats->obj) {
        const JsonVal* walls = catKv.second.Get("Wallpapers");
        if (!walls || walls->type != JsonVal::Obj || walls->obj.empty()) continue;
        int addedInCat = 0;
        for (const auto& wKv : walls->obj) {
            bool adult = wKv.second.BoolVal("Adult", false);
            bool nsfw = IsNsfwStoreItem(wKv.first, catKv.first);
            StoreEntry e;
            e.id = wKv.first;
            e.title = Utf8ToWide(wKv.first);
            e.category = catKv.first;
            e.relSource = wKv.second.StrVal("Source");
            e.coverFile = wKv.second.StrVal("Cover", "thumbnail.jpg");
            e.isAdult = adult;
            e.isNsfw = nsfw;
            outEntries.push_back(std::move(e));
            addedInCat++;
        }
        if (addedInCat > 0) outCategories.push_back({catKv.first, addedInCat});
    }
    return !outEntries.empty();
}

bool WallpaperStore::DownloadThumbnail(const StoreEntry& entry, std::wstring& outThumbPath) {
    std::wstring safe = SanitizeName(Utf8ToWide(entry.id)) + L".jpg";
    outThumbPath = thumbDir_ + L"\\" + safe;
    if (GetFileAttributesW(outThumbPath.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    std::wstring url = L"https://raw.githubusercontent.com/Taiizor/Store/develop/" +
                       UrlEncodePathSegment(entry.relSource) + L"/" +
                       UrlEncodePathSegment(entry.id) + L"/" +
                       UrlEncodePathSegment(entry.coverFile);
    return HttpDownloadFile(url, outThumbPath);
}

StoreDownloadResult WallpaperStore::DownloadStoreWallpaper(const StoreEntry& entry, ProgressCb onProgress) {
    StoreDownloadResult res;
    std::wstring baseUrl = L"https://raw.githubusercontent.com/Taiizor/Store/develop/" +
                           UrlEncodePathSegment(entry.relSource) + L"/" +
                           UrlEncodePathSegment(entry.id) + L"/";

    std::string infoRaw;
    if (!HttpGetToBuffer(baseUrl + L"SucroseInfo.json", infoRaw)) {
        res.errorMsg = L"Failed to read metadata from store.";
        return res;
    }

    JsonVal info = ParseJson(infoRaw);
    std::string src = info.StrVal("Source");
    std::string title = info.StrVal("Title", entry.id);
    std::string author = info.StrVal("Author", "Community");
    std::string thumb = info.StrVal("Thumbnail", entry.coverFile);

    if (src.empty()) {
        res.errorMsg = L"No media source listed in wallpaper info.";
        return res;
    }
    if (src.rfind("http", 0) == 0) {
        res.errorMsg = L"YouTube/Web stream item (pick a Video or GIF wallpaper for ~30MB RAM).";
        return res;
    }

    std::wstring wSrc = Utf8ToWide(src);
    WallpaperKind kind = WallpaperKind::Video;
    if (HasExt(wSrc, {L".mp4", L".mkv", L".webm", L".mov", L".avi"})) kind = WallpaperKind::Video;
    else if (HasExt(wSrc, {L".gif"})) kind = WallpaperKind::Gif;
    else if (HasExt(wSrc, {L".jpg", L".jpeg", L".png", L".webp", L".bmp"})) kind = WallpaperKind::Image;
    else {
        res.errorMsg = L"Web/HTML wallpaper (browser-only). Pick a Video or GIF item instead!";
        return res;
    }

    std::wstring folder = libraryDir_ + L"\\" + SanitizeName(Utf8ToWide(entry.id));
    CreateDirectoryW(folder.c_str(), nullptr);

    {
        std::ofstream mf(WideToUtf8(folder + L"\\SucroseInfo.json"), std::ios::binary | std::ios::trunc);
        if (mf.is_open()) mf.write(infoRaw.data(), static_cast<std::streamsize>(infoRaw.size()));
    }

    // Grab thumbnail first so My Library has an instant icon even while video downloads!
    auto safeLeaf = [](const std::wstring& raw, const wchar_t* fallback) -> std::wstring {
        std::wstring s = raw;
        if (auto sl = s.find_last_of(L"\\/"); sl != std::wstring::npos) s = s.substr(sl + 1);
        s = SanitizeName(s);
        while (!s.empty() && (s.front() == L'.' || s.front() == L' ')) s.erase(s.begin());
        if (s.empty() || s == L"." || s == L"..") s = fallback;
        return s;
    };
    std::wstring thumbLeaf = safeLeaf(Utf8ToWide(thumb.empty() ? entry.coverFile : thumb), L"thumbnail.jpg");
    std::wstring mediaLeaf = safeLeaf(wSrc, L"wallpaper.mp4");

    std::wstring destThumb = folder + L"\\" + thumbLeaf;
    if (GetFileAttributesW(destThumb.c_str()) == INVALID_FILE_ATTRIBUTES) {
        std::wstring cachedThumb = thumbDir_ + L"\\" + SanitizeName(Utf8ToWide(entry.id)) + L".jpg";
        if (GetFileAttributesW(cachedThumb.c_str()) != INVALID_FILE_ATTRIBUTES) {
            CopyFileW(cachedThumb.c_str(), destThumb.c_str(), FALSE);
        } else {
            HttpDownloadFile(baseUrl + UrlEncodePathSegment(thumb.empty() ? entry.coverFile : thumb), destThumb);
        }
    }

    std::wstring destMedia = folder + L"\\" + mediaLeaf;
    if (GetFileAttributesW(destMedia.c_str()) == INVALID_FILE_ATTRIBUTES) {
        if (!HttpDownloadFile(baseUrl + UrlEncodePathSegment(src), destMedia, onProgress)) {
            res.errorMsg = L"Download failed for " + wSrc;
            return res;
        }
    }

    res.ok = true;
    res.item.id = L"local:" + SanitizeName(Utf8ToWide(entry.id));
    res.item.title = Utf8ToWide(title);
    res.item.author = Utf8ToWide(author);
    res.item.path = destMedia;
    res.item.thumbPath = destThumb;
    res.item.kind = kind;
    return res;
}
