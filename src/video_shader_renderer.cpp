#include "video_shader_renderer.hpp"
#include <d3dcompiler.h>
#include <mfapi.h>
#include <mfidl.h>
#include <mfmediaengine.h>
#include <fstream>
#include <sstream>

namespace {

const char* kVertexShaderHLSL = R"(
struct VSOut {
    float4 pos : SV_POSITION;
    float2 uv  : TEXCOORD0;
};
VSOut main(uint id : SV_VertexID) {
    VSOut o;
    float2 u = float2((id << 1) & 2, id & 2);
    o.uv = u;
    o.pos = float4(u.x * 2.0 - 1.0, 1.0 - u.y * 2.0, 0.0, 1.0);
    return o;
}
)";

// Cover-fit textured quad shader for GIF / Image wallpapers
const char* kTextureCoverPS = R"(
Texture2D tex0 : register(t0);
SamplerState samp0 : register(s0);
cbuffer CB : register(b0) {
    float iTime;
    float iMouseX;
    float iMouseY;
    float iAspect; // screenAspect / imageAspect
};
float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float2 c = uv - 0.5;
    if (iAspect > 1.0) c.y /= iAspect;
    else if (iAspect > 0.001) c.x *= iAspect;
    return tex0.Sample(samp0, c + 0.5);
}
)";

const BuiltinShaderInfo kBuiltinShaders[] = {
    {
        L"Aurora Silk",
        L"Flowing emerald & violet northern lights",
        R"(
cbuffer CB : register(b0) { float iTime; float iMouseX; float iMouseY; float iAspect; };
float hash(float2 p){ return frac(sin(dot(p,float2(127.1,311.7)))*43758.5453); }
float noise(float2 p){
    float2 i=floor(p), f=frac(p); f=f*f*(3.0-2.0*f);
    return lerp(lerp(hash(i),hash(i+float2(1,0)),f.x), lerp(hash(i+float2(0,1)),hash(i+float2(1,1)),f.x), f.y);
}
float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float2 p = uv;
    float mx = (iMouseX - 0.5) * 0.25;
    float t = iTime * 0.28;
    float3 col = float3(0.02, 0.03, 0.07) + float3(0.01, 0.02, 0.05) * (1.0 - uv.y);
    for (int i = 0; i < 4; i++) {
        float fi = (float)i;
        float yWave = 0.35 + 0.12 * sin(p.x * 3.2 + t * (1.0 + fi*0.25) + fi*1.7 + mx * 3.0)
                    + 0.07 * noise(float2(p.x * 4.0 + t, fi * 2.3));
        float band = exp(-abs(p.y - yWave) * (10.0 + fi * 3.0));
        float3 c1 = (i % 2 == 0) ? float3(0.12, 0.88, 0.64) : float3(0.45, 0.35, 0.98);
        col += c1 * band * (0.38 - fi * 0.05);
    }
    float stars = pow(max(0.0, hash(floor(uv * float2(320.0*iAspect, 320.0)))), 48.0);
    col += stars * (0.4 + 0.6 * sin(iTime * 2.0 + uv.x * 50.0));
    return float4(col, 1.0);
}
)"
    },
    {
        L"Cosmic Nebula",
        L"Volumetric deep-space plasma clouds",
        R"(
cbuffer CB : register(b0) { float iTime; float iMouseX; float iMouseY; float iAspect; };
float hash(float2 p){ return frac(sin(dot(p,float2(41.3,289.1)))*43758.5453); }
float noise(float2 p){
    float2 i=floor(p), f=frac(p); f=f*f*(3.0-2.0*f);
    return lerp(lerp(hash(i),hash(i+float2(1,0)),f.x), lerp(hash(i+float2(0,1)),hash(i+float2(1,1)),f.x), f.y);
}
float fbm(float2 p){
    float s=0.0, a=0.5;
    for(int i=0;i<5;i++){ s+=a*noise(p); p=p*2.03+float2(1.7,9.2); a*=0.5; }
    return s;
}
float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float2 p = (uv - 0.5) * float2(iAspect, 1.0) * 2.4;
    p += (float2(iMouseX, iMouseY) - 0.5) * 0.35;
    float t = iTime * 0.08;
    float q = fbm(p + float2(t, -t*0.6));
    float r = fbm(p + q * 1.8 + float2(-t*0.5, t));
    float3 col = lerp(float3(0.03,0.02,0.08), float3(0.18,0.12,0.48), q);
    col = lerp(col, float3(0.85,0.24,0.56), smoothstep(0.45, 0.85, r) * 0.75);
    col += float3(0.2, 0.7, 0.95) * pow(max(0.0, 1.0 - abs(r - 0.52)*5.0), 2.0) * 0.45;
    float star = pow(hash(floor(uv * float2(380.0*iAspect, 380.0))), 60.0);
    col += star * 0.9;
    return float4(col, 1.0);
}
)"
    },
    {
        L"Neon Matrix",
        L"Crisp emerald cyber rain columns",
        R"(
cbuffer CB : register(b0) { float iTime; float iMouseX; float iMouseY; float iAspect; };
float hash(float p){ return frac(sin(p*127.1)*43758.5453); }
float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float cols = 90.0;
    float colId = floor(uv.x * cols);
    float speed = 0.25 + hash(colId) * 0.45;
    float offset = hash(colId + 19.3) * 10.0;
    float y = frac(uv.y + iTime * speed + offset);
    float trail = pow(y, 5.5);
    float cell = step(0.18, frac(uv.x * cols)) * step(0.2, frac((uv.y + iTime*speed*0.1) * 52.0));
    float head = smoothstep(0.96, 1.0, y);
    float dMouse = length((uv - float2(iMouseX, iMouseY)) * float2(iAspect, 1.0));
    float glow = exp(-dMouse * 5.0) * 0.35;
    float3 bg = float3(0.01, 0.03, 0.02);
    float3 rain = float3(0.05, 0.85, 0.38) * trail * cell + float3(0.75, 1.0, 0.85) * head * cell;
    return float4(bg + rain * 0.85 + float3(0.05, 0.45, 0.25) * glow, 1.0);
}
)"
    },
    {
        L"Synthwave Horizon",
        L"Retro neon sun and moving cyber grid",
        R"(
cbuffer CB : register(b0) { float iTime; float iMouseX; float iMouseY; float iAspect; };
float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float2 p = (uv - 0.5) * float2(iAspect, 1.0);
    float horizon = 0.02 + (iMouseY - 0.5) * 0.06;
    float3 col = float3(0.06, 0.02, 0.12);
    if (p.y > -horizon) {
        // Sky + Sunset disk
        float2 sp = p - float2((iMouseX-0.5)*0.15, 0.16);
        float d = length(sp);
        float sun = smoothstep(0.24, 0.235, d);
        float stripes = step(0.18, frac(sp.y * 22.0)) + step(0.05, sp.y);
        float3 sunCol = lerp(float3(1.0, 0.2, 0.55), float3(1.0, 0.85, 0.25), saturate((sp.y + 0.22)*2.5));
        float skyGrad = exp(-abs(p.y + horizon) * 6.0);
        col = lerp(float3(0.04,0.02,0.10), float3(0.45,0.10,0.42), skyGrad);
        col = lerp(col, sunCol, sun * saturate(stripes));
        col += float3(1.0, 0.3, 0.6) * exp(-d * 6.0) * 0.35;
    } else {
        // Perspective Grid
        float z = 0.25 / max(0.01, -(p.y + horizon));
        float gx = p.x * z;
        float gz = z + iTime * 2.2;
        float lineX = smoothstep(0.07, 0.0, abs(frac(gx) - 0.5));
        float lineZ = smoothstep(0.07, 0.0, abs(frac(gz) - 0.5));
        float grid = max(lineX, lineZ) * exp(-z * 0.08);
        col = float3(0.03, 0.01, 0.08) + float3(0.18, 0.82, 0.98) * grid * 0.85;
    }
    return float4(col, 1.0);
}
)"
    },
    {
        L"Deep Ocean",
        L"Underwater caustics synced with Island & Taskbar",
        R"(
cbuffer CB : register(b0) { float iTime; float iMouseX; float iMouseY; float iAspect; float4 iAccentA; float4 iAccentB; float4 iAudio; };
float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float2 q = uv * float2(iAspect, 1.0) * 3.1;
    float beat = saturate(iAccentB.a);
    float bass = saturate(iAudio.x);
    float mid  = saturate(iAudio.y);
    float high = saturate(iAudio.z);
    float t = iTime * 0.36 + iAudio.w;

    // Singularity-free traveling ocean swell driven by bass and mids (zero shift when silent)
    q.x += sin(q.y * 0.95 + t * 1.15) * (mid * 0.075);
    q.y += sin(q.x * 1.10 - t * 1.35) * (bass * 0.105 + beat * 0.055);

    float2 w = q;
    float caustSum = 0.0;
    float haloSum = 0.0;
    for (int i = 0; i < 4; i++) {
        float fi = (float)i;
        w = w * 1.18 + float2(
            cos(t * 0.65 - w.y * 1.1 + fi * 1.9) + sin(t * 0.52 + w.x * 0.9),
            sin(t * 0.58 + w.x * 1.1 - fi * 1.4) + cos(t * 0.46 - w.y * 0.9)
        ) * (0.52 + beat * 0.075 + bass * 0.045);
        float ridge = abs(sin(w.x * 1.45 + t * 0.42 + fi) + cos(w.y * 1.45 - t * 0.36 - fi * 0.7));
        float f = saturate(1.0 - ridge * (0.68 - high * 0.06));
        caustSum += pow(f, 5.2 - beat * 0.95) * (0.46 - fi * 0.06);
        haloSum  += pow(f, 2.1 - bass * 0.24) * (0.20 - fi * 0.03);
    }

    float3 prim = lerp(float3(0.16, 0.76, 0.96), iAccentA.rgb, saturate(iAccentA.a));
    float3 sec  = lerp(float3(0.10, 0.92, 0.74), iAccentB.rgb, saturate(iAccentA.a));

    // Rich dark midnight-ocean base tinted with the synced theme
    float3 abyssBot = lerp(float3(0.01, 0.025, 0.055), sec * 0.10, 0.75);
    float3 abyssTop = lerp(float3(0.015, 0.05, 0.10),  prim * 0.22, 0.80);
    float3 deep = lerp(abyssBot, abyssTop, pow(saturate(1.0 - uv.y), 1.35));

    // Luminous full-saturation caustic glow + island-matched color halo
    float caustic = saturate(caustSum);
    float halo = saturate(haloSum);
    float colorWave = 0.5 + 0.5 * sin(uv.x * 3.0 - uv.y * 2.1 + t * 0.4);
    float3 caustHue = lerp(prim, sec, colorWave);
    float3 caustCore = lerp(caustHue * 1.45, float3(1.0, 0.99, 0.99), pow(caustic, 6.0) * 0.16);
    float3 caust = caustCore * caustic * (0.78 + beat * 0.48 + high * 0.18) + caustHue * halo * (0.40 + beat * 0.28 + bass * 0.14);

    // Underwater surface glow toward pointer X
    float rayDist = length((uv - float2(iMouseX, 0.0)) * float2(iAspect, 1.0));
    float ray = exp(-rayDist * 2.3) * (0.22 + beat * 0.10);
    float3 rayCol = lerp(prim, float3(1.0, 1.0, 1.0), 0.12) * ray;

    // Hue-preserving highlight roll-off (keeps rich crimson/emerald/blue matching the Island!)
    float3 hdr = deep + caust + rayCol;
    float mx = max(hdr.r, max(hdr.g, hdr.b));
    float3 col = (mx > 0.0001) ? (hdr * ((1.0 - exp(-mx * 1.38)) / mx)) : hdr;
    return float4(saturate(col), 1.0);
}
)"
    },
    {
        L"Starfield Warp",
        L"Hyperspace stars drifting toward cursor",
        R"(
cbuffer CB : register(b0) { float iTime; float iMouseX; float iMouseY; float iAspect; };
float hash(float2 p){ return frac(sin(dot(p,float2(127.1,311.7)))*43758.5453); }
float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float2 center = lerp(float2(0.5, 0.5), float2(iMouseX, iMouseY), 0.35);
    float2 p = (uv - center) * float2(iAspect, 1.0);
    float3 col = float3(0.015, 0.02, 0.045);
    for (int i = 0; i < 4; i++) {
        float fi = (float)i;
        float z = frac(fi * 0.25 - iTime * 0.18);
        float scale = lerp(18.0, 1.5, z);
        float2 gp = p * scale;
        float2 id = floor(gp);
        float2 gv = frac(gp) - 0.5;
        float h = hash(id + fi * 31.7);
        float2 off = (float2(h, frac(h * 17.3)) - 0.5) * 0.7;
        float d = length(gv - off);
        float fade = smoothstep(0.0, 0.25, z) * smoothstep(1.0, 0.35, z);
        float star = smoothstep(0.06, 0.0, d) * fade;
        float3 tint = lerp(float3(0.6,0.8,1.0), float3(0.95,0.75,1.0), frac(h*7.1));
        col += tint * star;
    }
    return float4(col, 1.0);
}
)"
    },
    {
        L"Ember Drift",
        L"Warm rising glowing embers on obsidian",
        R"(
cbuffer CB : register(b0) { float iTime; float iMouseX; float iMouseY; float iAspect; };
float hash(float2 p){ return frac(sin(dot(p,float2(41.3,289.1)))*43758.5453); }
float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float3 col = lerp(float3(0.14, 0.03, 0.02), float3(0.02, 0.015, 0.025), 1.0 - uv.y * 0.85);
    float2 p = uv * float2(iAspect, 1.0);
    for (int i = 0; i < 3; i++) {
        float fi = (float)i;
        float2 q = p * (10.0 + fi * 6.0);
        q.y += iTime * (0.9 + fi * 0.35);
        q.x += sin(q.y * 0.6 + iTime + fi) * 0.6 + (iMouseX - 0.5) * 1.5;
        float2 id = floor(q);
        float2 gv = frac(q) - 0.5;
        float h = hash(id + fi * 13.0);
        if (h > 0.72) {
            float d = length(gv - (float2(h, frac(h*13.7))-0.5)*0.4);
            float g = exp(-d * 10.0) * (0.5 + 0.5 * sin(iTime * 3.0 + h * 40.0));
            col += lerp(float3(1.0, 0.32, 0.08), float3(1.0, 0.78, 0.25), h) * g * 0.65;
        }
    }
    return float4(col, 1.0);
}
)"
    },
    {
        L"Obsidian Mesh",
        L"Minimalist breathing OLED glass gradient",
        R"(
cbuffer CB : register(b0) { float iTime; float iMouseX; float iMouseY; float iAspect; };
float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float t = iTime * 0.35;
    float2 p = (uv - 0.5) * float2(iAspect, 1.0);
    float2 c1 = float2(sin(t)*0.45, cos(t*0.7)*0.3);
    float2 c2 = float2(cos(t*0.8)*0.45, sin(t*0.6)*0.35);
    float2 c3 = (float2(iMouseX, iMouseY) - 0.5) * float2(iAspect, 1.0);
    float b1 = exp(-dot(p-c1, p-c1) * 3.2);
    float b2 = exp(-dot(p-c2, p-c2) * 3.0);
    float b3 = exp(-dot(p-c3, p-c3) * 4.0);
    float3 col = float3(0.03, 0.035, 0.055);
    col += float3(0.15, 0.38, 0.78) * b1 * 0.45;
    col += float3(0.42, 0.18, 0.68) * b2 * 0.40;
    col += float3(0.12, 0.68, 0.62) * b3 * 0.22;
    return float4(col, 1.0);
}
)"
    },
    {
        L"Interactive Ripple",
        L"Cursor & beat-reactive fluid wave caustics",
        R"(
cbuffer CB : register(b0) { float iTime; float iMouseX; float iMouseY; float iAspect; float4 iAccentA; float4 iAccentB; float4 iAudio; };
float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float2 p = (uv - 0.5) * float2(iAspect, 1.0);
    float2 m = (float2(iMouseX, iMouseY) - 0.5) * float2(iAspect, 1.0);
    float d = length(p - m);
    float t = iTime * 1.4 + iAudio.w * 2.2;
    float rip = sin(d * 26.0 - t * 3.5) * exp(-d * 3.2) * (0.65 + iAudio.x * 1.4);
    float base = sin(p.x * 5.0 + t * 0.6) * cos(p.y * 4.2 - t * 0.5) * 0.25;
    float v = saturate(0.5 + rip * 0.7 + base);
    float3 a = lerp(float3(0.08, 0.78, 0.94), iAccentA.rgb, saturate(iAccentA.w));
    float3 b = lerp(float3(0.42, 0.32, 0.98), iAccentB.rgb, saturate(iAccentA.w));
    float3 col = float3(0.02, 0.03, 0.06) + lerp(b, a, v) * (0.18 + pow(abs(rip), 1.3) * 0.85);
    return float4(col, 1.0);
}
)"
    },
    {
        L"Audio Vortex Rings",
        L"Shadertoy-style spectral ring tunnel",
        R"(
cbuffer CB : register(b0) { float iTime; float iMouseX; float iMouseY; float iAspect; float4 iAccentA; float4 iAccentB; float4 iAudio; };
float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float2 p = (uv - 0.5) * float2(iAspect, 1.0);
    p += (float2(iMouseX, iMouseY) - 0.5) * 0.14;
    float r = length(p) + 0.001;
    float a = atan2(p.y, p.x);
    float sp = iTime * 0.7 + iAudio.w * 2.8;
    float rings = sin(10.0 / (r + 0.18) - sp * 3.0 + sin(a * 6.0) * (0.3 + iAudio.y * 0.9));
    float glow = exp(-abs(rings) * 3.6) * smoothstep(0.02, 0.25, r);
    float3 cA = lerp(float3(0.14, 0.92, 0.78), iAccentA.rgb, saturate(iAccentA.w));
    float3 cB = lerp(float3(0.88, 0.26, 0.72), iAccentB.rgb, saturate(iAccentA.w));
    float3 col = float3(0.02, 0.02, 0.05) + lerp(cA, cB, 0.5 + 0.5 * sin(a * 2.0 + iTime)) * glow * (0.55 + iAccentB.w * 0.75);
    return float4(col, 1.0);
}
)"
    },
    {
        L"Synth Horizon Grid",
        L"Mouse-parallax neon grid & spectral sun",
        R"(
cbuffer CB : register(b0) { float iTime; float iMouseX; float iMouseY; float iAspect; float4 iAccentA; float4 iAccentB; float4 iAudio; };
float4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {
    float2 p = (uv - 0.5) * float2(iAspect, 1.0);
    float mx = (iMouseX - 0.5) * 0.22;
    float hy = 0.04 + (0.5 - iMouseY) * 0.08;
    float3 cA = lerp(float3(0.96, 0.30, 0.66), iAccentA.rgb, saturate(iAccentA.w));
    float3 cB = lerp(float3(0.20, 0.86, 0.98), iAccentB.rgb, saturate(iAccentA.w));
    float3 col = float3(0.03, 0.02, 0.07);
    if (p.y < hy) {
        float sunD = length(p - float2(-mx * 0.8, hy - 0.16));
        float sun = smoothstep(0.22 + iAudio.x * 0.03, 0.21, sunD);
        float sl = step(0.32, frac((p.y - hy) * 32.0));
        col += lerp(cA, cB, saturate((p.y - (hy - 0.36)) * 2.8)) * sun * sl * 0.85;
    } else {
        float z = 0.22 / max(0.015, p.y - hy);
        float gx = abs(frac((p.x + mx) * z * 1.6) - 0.5);
        float gz = abs(frac(z + iTime * 1.2 + iAudio.w * 2.4) - 0.5);
        float lineG = smoothstep(0.07, 0.01, min(gx, gz)) * exp(-z * 0.11);
        col += cB * lineG * (0.6 + iAccentB.w * 0.7);
    }
    return float4(col, 1.0);
}
)"
    }
};

struct ShaderCB {
    float iTime;
    float iMouseX;
    float iMouseY;
    float iAspect;
    float iAccentA[4];
    float iAccentB[4];
    float iAudio[4];
};

} // namespace

// --- Media Foundation Video Wrapper ---
struct VideoNotify final : public IMFMediaEngineNotify {
    ULONG refCount = 1;
    IMFMediaEngine* engine = nullptr;
    bool ready = false;
    bool mute = true;

    HRESULT STDMETHODCALLTYPE QueryInterface(REFIID riid, void** ppv) override {
        if (!ppv) return E_POINTER;
        if (riid == __uuidof(IUnknown) || riid == __uuidof(IMFMediaEngineNotify)) {
            *ppv = static_cast<IMFMediaEngineNotify*>(this);
            AddRef();
            return S_OK;
        }
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    ULONG STDMETHODCALLTYPE AddRef() override { return InterlockedIncrement(&refCount); }
    ULONG STDMETHODCALLTYPE Release() override {
        ULONG r = InterlockedDecrement(&refCount);
        if (r == 0) delete this;
        return r;
    }
    HRESULT STDMETHODCALLTYPE EventNotify(DWORD event, DWORD_PTR, DWORD) override {
        if (event == MF_MEDIA_ENGINE_EVENT_CANPLAY || event == MF_MEDIA_ENGINE_EVENT_LOADEDMETADATA) {
            ready = true;
            if (engine) {
                engine->SetLoop(TRUE);
                engine->SetMuted(mute ? TRUE : FALSE);
                engine->Play();
            }
        }
        return S_OK;
    }
};

struct VideoShaderRenderer::VideoImpl {
    ComPtr<IMFDXGIDeviceManager> dxgiMgr;
    ComPtr<IMFMediaEngine> engine;
    VideoNotify* notify = nullptr;
    UINT resetToken = 0;
};

int VideoShaderRenderer::BuiltinShaderCount() {
    return static_cast<int>(sizeof(kBuiltinShaders) / sizeof(kBuiltinShaders[0]));
}

BuiltinShaderInfo VideoShaderRenderer::GetBuiltinShader(int index) {
    int n = BuiltinShaderCount();
    index = ((index % n) + n) % n;
    return kBuiltinShaders[index];
}

bool VideoShaderRenderer::EnsureShaderThumbnailPng(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11VertexShader* vs,
                                                   int index, const std::wstring& outPngPath) {
    if (GetFileAttributesW(outPngPath.c_str()) != INVALID_FILE_ATTRIBUTES) return true;
    if (!dev || !ctx || !vs) return false;

    const int tw = 320, th = 180;
    auto info = GetBuiltinShader(index);

    ComPtr<ID3DBlob> blob, err;
    if (FAILED(D3DCompile(info.hlsl, strlen(info.hlsl), nullptr, nullptr, nullptr, "main", "ps_4_0", 0, 0, blob.Put(), err.Put())))
        return false;
    ComPtr<ID3D11PixelShader> ps;
    if (FAILED(dev->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, ps.Put())))
        return false;

    D3D11_TEXTURE2D_DESC td{};
    td.Width = tw;
    td.Height = th;
    td.MipLevels = 1;
    td.ArraySize = 1;
    td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    td.SampleDesc.Count = 1;
    td.Usage = D3D11_USAGE_DEFAULT;
    td.BindFlags = D3D11_BIND_RENDER_TARGET;

    ComPtr<ID3D11Texture2D> rtTex, stageTex;
    ComPtr<ID3D11RenderTargetView> rtv;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, rtTex.Put()))) return false;
    if (FAILED(dev->CreateRenderTargetView(rtTex.Get(), nullptr, rtv.Put()))) return false;

    td.Usage = D3D11_USAGE_STAGING;
    td.BindFlags = 0;
    td.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
    if (FAILED(dev->CreateTexture2D(&td, nullptr, stageTex.Put()))) return false;

    D3D11_BUFFER_DESC cbd{sizeof(ShaderCB), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    ComPtr<ID3D11Buffer> cb;
    ShaderCB initCb{2.6f, 0.62f, 0.42f, static_cast<float>(tw) / static_cast<float>(th),
                    {0.16f, 0.76f, 0.96f, 0.0f}, {0.10f, 0.92f, 0.74f, 0.0f}, {0.0f, 0.0f, 0.0f, 0.0f}};
    D3D11_SUBRESOURCE_DATA initData{&initCb, 0, 0};
    if (FAILED(dev->CreateBuffer(&cbd, &initData, cb.Put()))) return false;

    D3D11_VIEWPORT vp{0, 0, static_cast<float>(tw), static_cast<float>(th), 0, 1};
    ctx->RSSetViewports(1, &vp);
    ID3D11RenderTargetView* rtvs[] = {rtv.Get()};
    ctx->OMSetRenderTargets(1, rtvs, nullptr);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->VSSetShader(vs, nullptr, 0);
    ctx->PSSetShader(ps.Get(), nullptr, 0);
    ID3D11Buffer* cbs[] = {cb.Get()};
    ctx->PSSetConstantBuffers(0, 1, cbs);
    ctx->Draw(3, 0);
    ctx->CopyResource(stageTex.Get(), rtTex.Get());

    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(stageTex.Get(), 0, D3D11_MAP_READ, 0, &mapped))) return false;

    ComPtr<IWICImagingFactory> wic;
    bool ok = false;
    if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.Put())))) {
        ComPtr<IWICStream> stream;
        ComPtr<IWICBitmapEncoder> enc;
        ComPtr<IWICBitmapFrameEncode> frame;
        if (SUCCEEDED(wic->CreateStream(stream.Put())) &&
            SUCCEEDED(stream->InitializeFromFilename(outPngPath.c_str(), GENERIC_WRITE)) &&
            SUCCEEDED(wic->CreateEncoder(GUID_ContainerFormatPng, nullptr, enc.Put())) &&
            SUCCEEDED(enc->Initialize(stream.Get(), WICBitmapEncoderNoCache)) &&
            SUCCEEDED(enc->CreateNewFrame(frame.Put(), nullptr)) &&
            SUCCEEDED(frame->Initialize(nullptr)) &&
            SUCCEEDED(frame->SetSize(tw, th))) {
            WICPixelFormatGUID fmt = GUID_WICPixelFormat32bppBGRA;
            frame->SetPixelFormat(&fmt);
            if (SUCCEEDED(frame->WritePixels(th, mapped.RowPitch, mapped.RowPitch * th, static_cast<BYTE*>(mapped.pData))) &&
                SUCCEEDED(frame->Commit()) &&
                SUCCEEDED(enc->Commit())) {
                ok = true;
            }
        }
    }
    ctx->Unmap(stageTex.Get(), 0);
    return ok;
}

bool VideoShaderRenderer::GenerateAllBuiltinThumbnails(const std::wstring& thumbDir) {
    if (!device_ || !ctx_ || !vs_) return false;
    for (int i = 0; i < BuiltinShaderCount(); i++) {
        std::wstring outPath = thumbDir + L"\\shader_" + std::to_wstring(i) + L".png";
        EnsureShaderThumbnailPng(device_.Get(), ctx_.Get(), vs_.Get(), i, outPath);
    }
    return true;
}

VideoShaderRenderer::VideoShaderRenderer() {
    startTime_ = std::chrono::steady_clock::now();
}

VideoShaderRenderer::~VideoShaderRenderer() { Shutdown(); }

bool VideoShaderRenderer::Init(HWND hwnd) {
    hwnd_ = hwnd;
    RECT rc{};
    GetClientRect(hwnd_, &rc);
    width_ = std::max(1L, rc.right - rc.left);
    height_ = std::max(1L, rc.bottom - rc.top);
    POINT pt{0, 0};
    ClientToScreen(hwnd_, &pt);
    monitorLeft_ = pt.x;
    monitorTop_ = pt.y;

    if (!CreateD3D()) return false;
    mfStarted_ = SUCCEEDED(MFStartup(MF_VERSION));
    return LoadShader(0);
}

void VideoShaderRenderer::Shutdown() {
    ClearMedia();
    frames_.clear();
    if (mfStarted_) {
        MFShutdown();
        mfStarted_ = false;
    }
    DestroySwapChain();
    scissorRs_.Reset();
    sampler_.Reset();
    cbuf_.Reset();
    texPs_.Reset();
    ps_.Reset();
    vs_.Reset();
    ctx_.Reset();
    device_.Reset();
}

bool VideoShaderRenderer::CreateD3D() {
    UINT flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT | D3D11_CREATE_DEVICE_VIDEO_SUPPORT;
    D3D_FEATURE_LEVEL fls[] = {D3D_FEATURE_LEVEL_11_1, D3D_FEATURE_LEVEL_11_0, D3D_FEATURE_LEVEL_10_0};
    D3D_FEATURE_LEVEL outFl{};

    if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, fls, 3, D3D11_SDK_VERSION,
                                 device_.Put(), &outFl, ctx_.Put()))) {
        flags = D3D11_CREATE_DEVICE_BGRA_SUPPORT;
        if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_HARDWARE, nullptr, flags, fls, 3, D3D11_SDK_VERSION,
                                     device_.Put(), &outFl, ctx_.Put()))) {
            if (FAILED(D3D11CreateDevice(nullptr, D3D_DRIVER_TYPE_WARP, nullptr, flags, fls, 3, D3D11_SDK_VERSION,
                                         device_.Put(), &outFl, ctx_.Put()))) {
                return false;
            }
        }
    }

    ComPtr<ID3D10Multithread> mt;
    if (SUCCEEDED(device_->QueryInterface(IID_PPV_ARGS(mt.Put()))) && mt) {
        mt->SetMultithreadProtected(TRUE);
    }

    ComPtr<IDXGIDevice> dxgiDev;
    ComPtr<IDXGIAdapter> adapter;
    ComPtr<IDXGIFactory2> factory;
    if (FAILED(device_->QueryInterface(IID_PPV_ARGS(dxgiDev.Put())))) return false;
    if (FAILED(dxgiDev->GetAdapter(adapter.Put()))) return false;
    if (FAILED(adapter->GetParent(IID_PPV_ARGS(factory.Put())))) return false;

    DXGI_SWAP_CHAIN_DESC1 scd{};
    scd.Width = static_cast<UINT>(width_);
    scd.Height = static_cast<UINT>(height_);
    scd.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
    scd.SampleDesc.Count = 1;
    scd.BufferUsage = DXGI_USAGE_RENDER_TARGET_OUTPUT;
    scd.BufferCount = 2;
    scd.SwapEffect = DXGI_SWAP_EFFECT_FLIP_SEQUENTIAL;

    if (FAILED(factory->CreateSwapChainForHwnd(device_.Get(), hwnd_, &scd, nullptr, nullptr, swapChain_.Put())))
        return false;
    fullSyncFrames_ = 2;

    ComPtr<ID3D11Texture2D> bb;
    if (FAILED(swapChain_->GetBuffer(0, IID_PPV_ARGS(bb.Put())))) return false;
    if (FAILED(device_->CreateRenderTargetView(bb.Get(), nullptr, rtv_.Put()))) return false;

    // Compile shared Vertex Shader & Texture Cover Pixel Shader
    ComPtr<ID3DBlob> vsBlob, psBlob, err;
    if (FAILED(D3DCompile(kVertexShaderHLSL, strlen(kVertexShaderHLSL), nullptr, nullptr, nullptr, "main", "vs_4_0", 0, 0, vsBlob.Put(), err.Put())))
        return false;
    if (FAILED(device_->CreateVertexShader(vsBlob->GetBufferPointer(), vsBlob->GetBufferSize(), nullptr, vs_.Put())))
        return false;

    if (SUCCEEDED(D3DCompile(kTextureCoverPS, strlen(kTextureCoverPS), nullptr, nullptr, nullptr, "main", "ps_4_0", 0, 0, psBlob.Put(), err.Put()))) {
        device_->CreatePixelShader(psBlob->GetBufferPointer(), psBlob->GetBufferSize(), nullptr, texPs_.Put());
    }

    D3D11_BUFFER_DESC cbd{sizeof(ShaderCB), D3D11_USAGE_DYNAMIC, D3D11_BIND_CONSTANT_BUFFER, D3D11_CPU_ACCESS_WRITE, 0, 0};
    device_->CreateBuffer(&cbd, nullptr, cbuf_.Put());

    D3D11_SAMPLER_DESC sd{};
    sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR;
    sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP;
    device_->CreateSamplerState(&sd, sampler_.Put());

    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode = D3D11_FILL_SOLID;
    rd.CullMode = D3D11_CULL_NONE;
    rd.ScissorEnable = TRUE;
    rd.DepthClipEnable = TRUE;
    device_->CreateRasterizerState(&rd, scissorRs_.Put());

    return true;
}

void VideoShaderRenderer::DestroySwapChain() {
    rtv_.Reset();
    swapChain_.Reset();
}

void VideoShaderRenderer::Resize(int width, int height) {
    width = std::max(1, width);
    height = std::max(1, height);
    POINT pt{0, 0};
    if (hwnd_) ClientToScreen(hwnd_, &pt);
    monitorLeft_ = pt.x;
    monitorTop_ = pt.y;
    if (width == width_ && height == height_) return;
    width_ = width;
    height_ = height;
    if (!swapChain_) return;
    rtv_.Reset();
    ctx_->OMSetRenderTargets(0, nullptr, nullptr);
    swapChain_->ResizeBuffers(2, static_cast<UINT>(width_), static_cast<UINT>(height_), DXGI_FORMAT_B8G8R8A8_UNORM, 0);
    ComPtr<ID3D11Texture2D> bb;
    if (SUCCEEDED(swapChain_->GetBuffer(0, IID_PPV_ARGS(bb.Put())))) {
        device_->CreateRenderTargetView(bb.Get(), nullptr, rtv_.Put());
    }
    staticPresented_ = false;
    fullSyncFrames_ = 2;
}

void VideoShaderRenderer::ClearMedia() {
    if (video_) {
        if (video_->engine) {
            video_->engine->Pause();
            video_->engine->SetSource(nullptr);
            video_->engine->Shutdown();
            video_->engine.Reset();
        }
        if (video_->notify) {
            video_->notify->engine = nullptr;
            video_->notify->Release();
            video_->notify = nullptr;
        }
        video_.reset();
    }
}

bool VideoShaderRenderer::TranslateShadertoyToHlsl(const std::string& glslSrc, std::string& outHlsl) {
    if (glslSrc.empty()) return false;
    if (glslSrc.find("SV_TARGET") != std::string::npos || glslSrc.find("SV_Target") != std::string::npos) {
        outHlsl = glslSrc;
        return true;
    }

    // Strip preprocessor lines (#version, #extension) and precision / uniform declarations
    std::istringstream iss(glslSrc);
    std::string line, cleaned;
    while (std::getline(iss, line)) {
        std::string trim = line;
        size_t f = trim.find_first_not_of(" \t\r");
        if (f != std::string::npos) trim = trim.substr(f);
        if (trim.rfind("#version", 0) == 0 || trim.rfind("#extension", 0) == 0 ||
            trim.rfind("precision ", 0) == 0 || trim.rfind("uniform ", 0) == 0) {
            continue;
        }
        cleaned += line + "\n";
    }

    auto replaceWord = [](const std::string& s, const char* from, const char* to) {
        std::string res;
        size_t fl = strlen(from);
        size_t i = 0;
        auto isId = [](unsigned char c) { return std::isalnum(c) || c == '_'; };
        while (i < s.size()) {
            if (i + fl <= s.size() && s.compare(i, fl, from) == 0) {
                bool lOk = (i == 0) || !isId(static_cast<unsigned char>(s[i - 1]));
                bool rOk = (i + fl >= s.size()) || !isId(static_cast<unsigned char>(s[i + fl]));
                if (lOk && rOk) {
                    res += to;
                    i += fl;
                    continue;
                }
            }
            res.push_back(s[i++]);
        }
        return res;
    };

    auto expandSingleScalarCtor = [](std::string s, const std::string& fnName) {
        std::string out;
        size_t i = 0;
        auto isId = [](unsigned char c) { return std::isalnum(c) || c == '_'; };
        while (i < s.size()) {
            if (i + fnName.size() < s.size() && s.compare(i, fnName.size(), fnName) == 0) {
                bool lOk = (i == 0) || !isId(static_cast<unsigned char>(s[i - 1]));
                size_t j = i + fnName.size();
                while (j < s.size() && (s[j] == ' ' || s[j] == '\t')) j++;
                if (lOk && j < s.size() && s[j] == '(') {
                    int depth = 1;
                    size_t k = j + 1;
                    bool hasComma = false;
                    while (k < s.size() && depth > 0) {
                        if (s[k] == '(') depth++;
                        else if (s[k] == ')') depth--;
                        else if (s[k] == ',' && depth == 1) hasComma = true;
                        if (depth > 0) k++;
                    }
                    if (depth == 0 && !hasComma) {
                        out += "((" + fnName + ")(" + s.substr(j + 1, k - (j + 1)) + "))";
                        i = k + 1;
                        continue;
                    }
                }
            }
            out.push_back(s[i++]);
        }
        return out;
    };

    std::string h = cleaned;
    h = replaceWord(h, "vec2", "float2");
    h = replaceWord(h, "vec3", "float3");
    h = replaceWord(h, "vec4", "float4");
    h = replaceWord(h, "ivec2", "int2");
    h = replaceWord(h, "ivec3", "int3");
    h = replaceWord(h, "ivec4", "int4");
    h = replaceWord(h, "uvec2", "uint2");
    h = replaceWord(h, "uvec3", "uint3");
    h = replaceWord(h, "uvec4", "uint4");
    h = replaceWord(h, "bvec2", "bool2");
    h = replaceWord(h, "bvec3", "bool3");
    h = replaceWord(h, "bvec4", "bool4");
    h = replaceWord(h, "mat2", "float2x2");
    h = replaceWord(h, "mat3", "float3x3");
    h = replaceWord(h, "mat4", "float4x4");
    h = replaceWord(h, "mix", "lerp");
    h = replaceWord(h, "fract", "frac");
    h = replaceWord(h, "mod", "fmod");
    h = replaceWord(h, "inversesqrt", "rsqrt");
    h = replaceWord(h, "dFdx", "ddx");
    h = replaceWord(h, "dFdy", "ddy");
    h = replaceWord(h, "atan", "st_atan");
    h = replaceWord(h, "in", "");
    h = replaceWord(h, "inout", "inout");
    h = expandSingleScalarCtor(h, "float2");
    h = expandSingleScalarCtor(h, "float3");
    h = expandSingleScalarCtor(h, "float4");

    bool hasMainImage = (h.find("mainImage") != std::string::npos);
    std::string preamble =
        "cbuffer CB : register(b0) { float iTime; float iMouseX; float iMouseY; float iAspect; float4 iAccentA; float4 iAccentB; float4 iAudio; };\n"
        "static float3 iResolution;\n"
        "static float4 iMouse;\n"
        "static float iTimeDelta = 0.0166;\n"
        "static int iFrame = 0;\n"
        "float st_atan(float a) { return atan(a); }\n"
        "float st_atan(float y, float x) { return atan2(y, x); }\n"
        "float2x2 st_m2(float a, float b, float c, float d) { return float2x2(a, b, c, d); }\n";

    if (hasMainImage) {
        outHlsl = preamble + h +
            "\nfloat4 main(float4 pos : SV_POSITION, float2 uv : TEXCOORD0) : SV_TARGET {\n"
            "    float asp = max(0.1, iAspect);\n"
            "    iResolution = float3(1080.0 * asp, 1080.0, 1.0);\n"
            "    iMouse = float4(iMouseX * iResolution.x, (1.0 - iMouseY) * iResolution.y, 0.0, 0.0);\n"
            "    float4 fragColor = float4(0.0, 0.0, 0.0, 1.0);\n"
            "    mainImage(fragColor, float2(uv.x, 1.0 - uv.y) * iResolution.xy);\n"
            "    return fragColor;\n"
            "}\n";
    } else {
        outHlsl = preamble + h;
    }
    return true;
}

bool VideoShaderRenderer::CompileShaderSource(const char* psSource) {
    std::string translated;
    const char* srcPtr = psSource;
    if (TranslateShadertoyToHlsl(psSource ? psSource : "", translated)) {
        srcPtr = translated.c_str();
    }
    ComPtr<ID3DBlob> blob, err;
    if (FAILED(D3DCompile(srcPtr, strlen(srcPtr), nullptr, nullptr, nullptr, "main", "ps_4_0", 0, 0, blob.Put(), err.Put()))) {
        return false;
    }
    ComPtr<ID3D11PixelShader> newPs;
    if (FAILED(device_->CreatePixelShader(blob->GetBufferPointer(), blob->GetBufferSize(), nullptr, newPs.Put()))) {
        return false;
    }
    ps_ = std::move(newPs);
    return true;
}

bool VideoShaderRenderer::LoadShader(int builtinIndex, const std::wstring& customHlslPath) {
    ClearMedia();
    frames_.clear();
    if (!customHlslPath.empty()) {
        std::ifstream f(WideToUtf8(customHlslPath), std::ios::binary);
        if (f.is_open()) {
            std::ostringstream ss;
            ss << f.rdbuf();
            if (CompileShaderSource(ss.str().c_str())) {
                kind_ = WallpaperKind::Shader;
                return true;
            }
        }
    }
    auto info = GetBuiltinShader(builtinIndex);
    if (CompileShaderSource(info.hlsl)) {
        kind_ = WallpaperKind::Shader;
        return true;
    }
    return false;
}

bool VideoShaderRenderer::LoadVideo(const std::wstring& path, bool mute) {
    ClearMedia();
    frames_.clear();
    muted_ = mute;
    if (!mfStarted_ || !device_) return false;

    auto vi = std::make_unique<VideoImpl>();
    if (FAILED(MFCreateDXGIDeviceManager(&vi->resetToken, vi->dxgiMgr.Put()))) return false;
    if (FAILED(vi->dxgiMgr->ResetDevice(device_.Get(), vi->resetToken))) return false;

    ComPtr<IMFMediaEngineClassFactory> factory;
    if (FAILED(CoCreateInstance(CLSID_MFMediaEngineClassFactory, nullptr, CLSCTX_ALL, IID_PPV_ARGS(factory.Put()))))
        return false;

    ComPtr<IMFAttributes> attr;
    if (FAILED(MFCreateAttributes(attr.Put(), 4))) return false;
    vi->notify = new VideoNotify();
    vi->notify->mute = mute;
    attr->SetUnknown(MF_MEDIA_ENGINE_CALLBACK, vi->notify);
    attr->SetUnknown(MF_MEDIA_ENGINE_DXGI_MANAGER, vi->dxgiMgr.Get());
    attr->SetUINT32(MF_MEDIA_ENGINE_VIDEO_OUTPUT_FORMAT, DXGI_FORMAT_B8G8R8A8_UNORM);

    if (FAILED(factory->CreateInstance(0, attr.Get(), vi->engine.Put())) || !vi->engine) {
        vi->notify->Release();
        return false;
    }
    vi->notify->engine = vi->engine.Get();
    vi->engine->SetLoop(TRUE);
    vi->engine->SetMuted(mute ? TRUE : FALSE);

    BSTR bstr = SysAllocString(path.c_str());
    HRESULT hr = vi->engine->SetSource(bstr);
    SysFreeString(bstr);
    if (FAILED(hr)) return false;

    video_ = std::move(vi);
    kind_ = WallpaperKind::Video;
    return true;
}

bool VideoShaderRenderer::LoadImageOrGif(const std::wstring& path) {
    ClearMedia();
    frames_.clear();
    currentFrame_ = 0;
    staticPresented_ = false;

    ComPtr<IWICImagingFactory> wic;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(wic.Put()))))
        return false;
    ComPtr<IWICBitmapDecoder> dec;
    if (FAILED(wic->CreateDecoderFromFilename(path.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnDemand, dec.Put())))
        return false;

    UINT count = 0;
    dec->GetFrameCount(&count);
    count = std::min<UINT>(count, 180); // cap runaway huge GIFs safely

    for (UINT i = 0; i < count; i++) {
        ComPtr<IWICBitmapFrameDecode> fr;
        if (FAILED(dec->GetFrame(i, fr.Put()))) continue;
        UINT fw = 0, fh = 0;
        fr->GetSize(&fw, &fh);
        if (fw == 0 || fh == 0) continue;

        int delayMs = 80;
        ComPtr<IWICMetadataQueryReader> meta;
        if (SUCCEEDED(fr->GetMetadataQueryReader(meta.Put())) && meta) {
            PROPVARIANT pv;
            PropVariantInit(&pv);
            if (SUCCEEDED(meta->GetMetadataByName(L"/grctlext/Delay", &pv)) && pv.vt == VT_UI2) {
                delayMs = std::max(20, static_cast<int>(pv.uiVal) * 10);
            }
            PropVariantClear(&pv);
        }

        ComPtr<IWICFormatConverter> conv;
        if (FAILED(wic->CreateFormatConverter(conv.Put()))) continue;
        if (FAILED(conv->Initialize(fr.Get(), GUID_WICPixelFormat32bppPBGRA,
                                    WICBitmapDitherTypeNone, nullptr, 0.0, WICBitmapPaletteTypeCustom))) continue;

        std::vector<uint8_t> pixels(fw * fh * 4);
        if (FAILED(conv->CopyPixels(nullptr, fw * 4, static_cast<UINT>(pixels.size()), pixels.data()))) continue;

        D3D11_TEXTURE2D_DESC td{};
        td.Width = fw;
        td.Height = fh;
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_UNORM;
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_IMMUTABLE;
        td.BindFlags = D3D11_BIND_SHADER_RESOURCE;

        D3D11_SUBRESOURCE_DATA initData{pixels.data(), fw * 4, 0};
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        if (SUCCEEDED(device_->CreateTexture2D(&td, &initData, tex.Put())) &&
            SUCCEEDED(device_->CreateShaderResourceView(tex.Get(), nullptr, srv.Put()))) {
            frames_.push_back({std::move(srv), delayMs, static_cast<int>(fw), static_cast<int>(fh)});
        }
    }

    if (frames_.empty()) return false;
    kind_ = (frames_.size() > 1) ? WallpaperKind::Gif : WallpaperKind::Image;
    lastFrameSwitch_ = std::chrono::steady_clock::now();
    return true;
}

void VideoShaderRenderer::SetMuted(bool mute) {
    muted_ = mute;
    if (video_ && video_->engine) {
        video_->engine->SetMuted(mute ? TRUE : FALSE);
        if (video_->notify) video_->notify->mute = mute;
    }
}

void VideoShaderRenderer::SetPaused(bool pause) {
    if (paused_ == pause) return;
    paused_ = pause;
    if (video_ && video_->engine) {
        if (paused_) video_->engine->Pause();
        else video_->engine->Play();
    }
}

void VideoShaderRenderer::SetStripOnly(bool enable, int stripTopPx) {
    int clampedTop = std::clamp(stripTopPx, 0, std::max(0, height_ - 1));
    if (stripOnly_ == enable && stripTopPx_ == clampedTop) return;
    if (stripOnly_ && !enable) fullSyncFrames_ = 2;
    stripOnly_ = enable;
    stripTopPx_ = clampedTop;
}

void VideoShaderRenderer::SetSyncedTheme(D2D1_COLOR_F accentA, D2D1_COLOR_F accentB, float beatEnergy, float syncStrength,
                                          float bass, float mid, float high) {
    targetA_ = accentA;
    targetB_ = accentB;
    targetBeat_ = std::clamp(beatEnergy, 0.0f, 1.0f);
    targetSync_ = std::clamp(syncStrength, 0.0f, 1.0f);
    targetBass_ = std::clamp(bass, 0.0f, 1.0f);
    targetMid_  = std::clamp(mid, 0.0f, 1.0f);
    targetHigh_ = std::clamp(high, 0.0f, 1.0f);
}

bool VideoShaderRenderer::RenderTick() {
    if (!device_ || !swapChain_ || !rtv_) return false;
    if (paused_) return false;

    auto now = std::chrono::steady_clock::now();

    if (kind_ == WallpaperKind::Video && video_ && video_->engine) {
        LONGLONG pts = 0;
        if (video_->engine->OnVideoStreamTick(&pts) == S_OK) {
            ComPtr<ID3D11Texture2D> bb;
            if (SUCCEEDED(swapChain_->GetBuffer(0, IID_PPV_ARGS(bb.Put())))) {
                DWORD vw = 0, vh = 0;
                video_->engine->GetNativeVideoSize(&vw, &vh);
                RECT dst{0, 0, width_, height_};
                if (vw > 0 && vh > 0) {
                    double sa = static_cast<double>(width_) / static_cast<double>(height_);
                    double va = static_cast<double>(vw) / static_cast<double>(vh);
                    // MF TransferVideoFrame scales into dst; use normalized source rect for clean Cover crop!
                    MFVideoNormalizedRect srcNorm{0.0f, 0.0f, 1.0f, 1.0f};
                    if (va > sa) {
                        float keep = static_cast<float>(sa / va);
                        float m = (1.0f - keep) * 0.5f;
                        srcNorm.left = m; srcNorm.right = 1.0f - m;
                    } else if (va < sa) {
                        float keep = static_cast<float>(va / sa);
                        float m = (1.0f - keep) * 0.5f;
                        srcNorm.top = m; srcNorm.bottom = 1.0f - m;
                    }
                    MFARGB black{0, 0, 0, 255};
                    if (SUCCEEDED(video_->engine->TransferVideoFrame(bb.Get(), &srcNorm, &dst, &black))) {
                        swapChain_->Present(1, 0);
                        return true;
                    }
                }
            }
        }
        return false;
    }

    if (kind_ == WallpaperKind::Image || kind_ == WallpaperKind::Gif) {
        if (frames_.empty() || !texPs_) return false;
        if (kind_ == WallpaperKind::Image && staticPresented_) return false;
        if (kind_ == WallpaperKind::Gif) {
            int ms = static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(now - lastFrameSwitch_).count());
            if (staticPresented_ && ms < frames_[currentFrame_].delayMs) return false;
            if (staticPresented_) {
                currentFrame_ = (currentFrame_ + 1) % frames_.size();
                lastFrameSwitch_ = now;
            }
        }

        const auto& fr = frames_[currentFrame_];
        float sAsp = static_cast<float>(width_) / static_cast<float>(height_);
        float iAsp = static_cast<float>(fr.w) / static_cast<float>(fr.h);

        D3D11_MAPPED_SUBRESOURCE map{};
        if (SUCCEEDED(ctx_->Map(cbuf_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
            auto* cb = static_cast<ShaderCB*>(map.pData);
            cb->iTime = 0.0f;
            cb->iMouseX = 0.5f;
            cb->iMouseY = 0.5f;
            cb->iAspect = sAsp / std::max(0.01f, iAsp);
            cb->iAccentA[0] = curA_.r; cb->iAccentA[1] = curA_.g; cb->iAccentA[2] = curA_.b; cb->iAccentA[3] = curSync_;
            cb->iAccentB[0] = curB_.r; cb->iAccentB[1] = curB_.g; cb->iAccentB[2] = curB_.b; cb->iAccentB[3] = curBeat_;
            cb->iAudio[0] = 0.0f; cb->iAudio[1] = 0.0f; cb->iAudio[2] = 0.0f; cb->iAudio[3] = 0.0f;
            ctx_->Unmap(cbuf_.Get(), 0);
        }

        D3D11_VIEWPORT vp{0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1};
        ctx_->RSSetViewports(1, &vp);
        ID3D11RenderTargetView* rtvs[] = {rtv_.Get()};
        ctx_->OMSetRenderTargets(1, rtvs, nullptr);
        ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx_->VSSetShader(vs_.Get(), nullptr, 0);
        ctx_->PSSetShader(texPs_.Get(), nullptr, 0);
        ID3D11Buffer* cbs[] = {cbuf_.Get()};
        ctx_->PSSetConstantBuffers(0, 1, cbs);
        ID3D11ShaderResourceView* srvs[] = {fr.srv.Get()};
        ctx_->PSSetShaderResources(0, 1, srvs);
        ID3D11SamplerState* smps[] = {sampler_.Get()};
        ctx_->PSSetSamplers(0, 1, smps);
        ctx_->RSSetState(nullptr);
        ctx_->Draw(3, 0);
        swapChain_->Present(1, 0);
        fullSyncFrames_ = 0;
        staticPresented_ = true;
        return true;
    }

    // Shader mode
    if (!ps_ || !vs_ || !cbuf_) return false;
    float dtAudio = 0.016f;
    if (lastAudioTick_.time_since_epoch().count() != 0) {
        dtAudio = std::clamp(std::chrono::duration<float>(now - lastAudioTick_).count(), 0.002f, 0.05f);
    }
    lastAudioTick_ = now;
    auto expK = [dtAudio](float rate) { return 1.0f - std::exp(-rate * dtAudio); };
    auto lerpF = [](float a, float b, float k) { return a + (b - a) * k; };
    float kCol = expK(5.6f);
    float kBeat = expK(16.5f);
    float kBass = expK(18.0f);
    float kMid  = expK(16.5f);
    float kHigh = expK(19.5f);
    curA_.r = lerpF(curA_.r, targetA_.r, kCol);
    curA_.g = lerpF(curA_.g, targetA_.g, kCol);
    curA_.b = lerpF(curA_.b, targetA_.b, kCol);
    curB_.r = lerpF(curB_.r, targetB_.r, kCol);
    curB_.g = lerpF(curB_.g, targetB_.g, kCol);
    curB_.b = lerpF(curB_.b, targetB_.b, kCol);
    curSync_ = lerpF(curSync_, targetSync_, kCol);
    curBeat_ = lerpF(curBeat_, targetBeat_, kBeat);
    curBass_ = lerpF(curBass_, targetBass_, kBass);
    curMid_  = lerpF(curMid_,  targetMid_,  kMid);
    curHigh_ = lerpF(curHigh_, targetHigh_, kHigh);

    audioPhase_ = std::fmod(audioPhase_ + dtAudio * (curBeat_ * 0.55f + curBass_ * 0.32f), 43200.0f);

    POINT cur{};
    GetCursorPos(&cur);
    D3D11_MAPPED_SUBRESOURCE map{};
    if (SUCCEEDED(ctx_->Map(cbuf_.Get(), 0, D3D11_MAP_WRITE_DISCARD, 0, &map))) {
        auto* cb = static_cast<ShaderCB*>(map.pData);
        cb->iTime = std::chrono::duration<float>(now - startTime_).count();
        cb->iMouseX = std::clamp(static_cast<float>(cur.x - monitorLeft_) / static_cast<float>(width_), 0.0f, 1.0f);
        cb->iMouseY = std::clamp(static_cast<float>(cur.y - monitorTop_) / static_cast<float>(height_), 0.0f, 1.0f);
        cb->iAspect = static_cast<float>(width_) / static_cast<float>(height_);
        cb->iAccentA[0] = curA_.r; cb->iAccentA[1] = curA_.g; cb->iAccentA[2] = curA_.b; cb->iAccentA[3] = curSync_;
        cb->iAccentB[0] = curB_.r; cb->iAccentB[1] = curB_.g; cb->iAccentB[2] = curB_.b; cb->iAccentB[3] = curBeat_;
        cb->iAudio[0] = curBass_; cb->iAudio[1] = curMid_; cb->iAudio[2] = curHigh_; cb->iAudio[3] = audioPhase_;
        ctx_->Unmap(cbuf_.Get(), 0);
    }

    D3D11_VIEWPORT vp{0, 0, static_cast<float>(width_), static_cast<float>(height_), 0, 1};
    ctx_->RSSetViewports(1, &vp);
    ID3D11RenderTargetView* rtvs[] = {rtv_.Get()};
    ctx_->OMSetRenderTargets(1, rtvs, nullptr);
    ctx_->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx_->VSSetShader(vs_.Get(), nullptr, 0);
    ctx_->PSSetShader(ps_.Get(), nullptr, 0);
    ID3D11Buffer* cbs[] = {cbuf_.Get()};
    ctx_->PSSetConstantBuffers(0, 1, cbs);
    if (stripOnly_ && stripTopPx_ > 0 && scissorRs_ && fullSyncFrames_ <= 0) {
        ctx_->RSSetState(scissorRs_.Get());
        D3D11_RECT sr{0, stripTopPx_, width_, height_};
        ctx_->RSSetScissorRects(1, &sr);
        ctx_->Draw(3, 0);
        ctx_->RSSetState(nullptr);
        RECT dirty{0, stripTopPx_, width_, height_};
        DXGI_PRESENT_PARAMETERS pp{};
        pp.DirtyRectsCount = 1;
        pp.pDirtyRects = &dirty;
        if (FAILED(swapChain_->Present1(1, 0, &pp))) {
            swapChain_->Present(1, 0);
            fullSyncFrames_ = 1;
        }
    } else {
        ctx_->RSSetState(nullptr);
        ctx_->Draw(3, 0);
        swapChain_->Present(1, 0);
        if (fullSyncFrames_ > 0) fullSyncFrames_--;
    }
    return true;
}
