#pragma once
#include "common.hpp"

struct BuiltinShaderInfo {
    const wchar_t* name;
    const wchar_t* subtitle;
    const char* hlsl;
};

class VideoShaderRenderer {
public:
    static int BuiltinShaderCount();
    static BuiltinShaderInfo GetBuiltinShader(int index);
    static bool EnsureShaderThumbnailPng(ID3D11Device* dev, ID3D11DeviceContext* ctx, ID3D11VertexShader* vs,
                                         int index, const std::wstring& outPngPath);
    bool GenerateAllBuiltinThumbnails(const std::wstring& thumbDir);

    VideoShaderRenderer();
    ~VideoShaderRenderer();

    bool Init(HWND hwnd);
    void Resize(int width, int height);
    void Shutdown();

    bool LoadShader(int builtinIndex, const std::wstring& customHlslPath = L"");
    bool LoadVideo(const std::wstring& path, bool mute);
    bool LoadImageOrGif(const std::wstring& path);

    void SetMuted(bool mute);
    void SetPaused(bool pause);
    bool IsPaused() const { return paused_; }
    WallpaperKind CurrentKind() const { return kind_; }

    // Called at ~30-60 Hz when active; returns true if frame presented
    bool RenderTick();

private:
    bool CreateD3D();
    void DestroySwapChain();
    void ClearMedia();
    bool CompileShaderSource(const char* psSource);

    HWND hwnd_ = nullptr;
    int width_ = 1920;
    int height_ = 1080;
    WallpaperKind kind_ = WallpaperKind::Shader;
    bool paused_ = false;
    bool muted_ = true;

    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> ctx_;
    ComPtr<IDXGISwapChain1> swapChain_;
    ComPtr<ID3D11RenderTargetView> rtv_;

    // Shader pipeline
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11PixelShader> texPs_;
    ComPtr<ID3D11Buffer> cbuf_;
    ComPtr<ID3D11SamplerState> sampler_;
    std::chrono::steady_clock::time_point startTime_{};

    // Image / GIF pipeline
    struct GifFrame {
        ComPtr<ID3D11ShaderResourceView> srv;
        int delayMs = 80;
        int w = 1;
        int h = 1;
    };
    std::vector<GifFrame> frames_;
    size_t currentFrame_ = 0;
    std::chrono::steady_clock::time_point lastFrameSwitch_{};
    bool staticPresented_ = false;

    // Media Foundation video pipeline (stored as opaque COM pointers to keep header minimal)
    struct VideoImpl;
    std::unique_ptr<VideoImpl> video_;
    bool mfStarted_ = false;
};
