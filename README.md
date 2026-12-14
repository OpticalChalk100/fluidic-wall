<div align="center">

<img src="assets/hero-preview.png" alt="FluidicWall Hero Preview" width="100%" />

# FluidicWall

**Ultra-lightweight pure-native C++20 Live Wallpaper Engine & Adaptive Floating Dock for Windows 10 / 11**

Zero Chromium. Zero WebView2. Zero .NET runtime. Just a single `~1.38 MB` native GPU binary.

[![Windows CI](https://github.com/OpticalChalk100/fluidic-wall/actions/workflows/build.yml/badge.svg)](https://github.com/OpticalChalk100/fluidic-wall/actions/workflows/build.yml)
[![Latest Release](https://img.shields.io/github/v/release/OpticalChalk100/fluidic-wall?label=Release&color=E6B441)](https://github.com/OpticalChalk100/fluidic-wall/releases/latest)
[![Downloads](https://img.shields.io/github/downloads/OpticalChalk100/fluidic-wall/total?color=38ADEB)](https://github.com/OpticalChalk100/fluidic-wall/releases)
![Platform](https://img.shields.io/badge/Platform-Windows%2010%20%2F%2011%20x64-0078D4)
![C++20](https://img.shields.io/badge/Built%20with-C%2B%2B20%20%2F%20Direct3D%2011%20%2F%20Direct2D-659BD3)
[![License: MIT](https://img.shields.io/badge/License-MIT-green.svg)](LICENSE)

[**Download Installer (.exe)**](https://github.com/OpticalChalk100/fluidic-wall/releases/latest/download/FluidicWall-Setup-1.0.0.exe) ·
[**Download Portable (.zip)**](https://github.com/OpticalChalk100/fluidic-wall/releases/latest/download/FluidicWall-v1.0.0-win64-portable.zip) ·
[**Download Full Suite Bundle**](https://github.com/OpticalChalk100/fluidic-wall/releases/latest/download/FluidicSuite-v1.0.0-win64.zip)

</div>

---

## Adaptive Translucent FluidicDock

<div align="center">
  <img src="assets/preview-dock.png" alt="FluidicWall Floating Split Dock Preview" width="100%" />
</div>

FluidicDock replaces or enhances the stock Windows taskbar with modular glass islands that match your active wallpaper when idle and smoothly transition to your currently playing track's album palette with live 6-band audio equalizer waves.

---

## Key Features

- **3 Native GPU Wallpaper Engines (Zero Browser Overhead)**
  1. **8 Built-in 60fps Pixel Shaders** (*Aurora Silk*, *Cosmic Nebula*, *Neon Matrix*, *Synthwave Horizon*, *Deep Ocean*, *Starfield Warp*, *Ember Drift*, *Obsidian Mesh*) + support for custom `.hlsl` shaders.
  2. **Hardware-Accelerated Video Wallpapers** via Windows `IMFMediaEngine` + DXGI (`.mp4`, `.mkv`, `.webm`, `.mov`, `.avi`).
  3. **Animated GIF & High-DPI Image Wallpapers** via WIC + D3D11 scaling.
- **5 Customizable FluidicDock Shapes**
  - **Split Dynamic Islands**, **macOS Magnify Dock**, **Unified Capsule**, **Full Edge-to-Edge Bar**, or **Icons Only**, with top/bottom/left/right placement and drag-and-drop pinning.
- **Music-Synced Theme + Audio Spectrum**
  - Samples desktop wallpaper colors at rest, blends seamlessly into active Spotify / browser / media album art while playing, and drives real-time WASAPI frequency ripples.
- **Smart Fullscreen Pause & Auto-Hide**
  - Automatically pauses GPU wallpaper rendering and hides FluidicDock during fullscreen games, VLC, and YouTube / F11 fullscreen in Chromium browsers (Brave, Chrome, Edge).
- **Windows Accessibility & Reduced Motion**
  - Exposes a native Windows UI Automation (`WM_GETOBJECT` / `IInvokeProvider`) tree for `FluidicWallDockWnd` controls and honors Windows' *Animation effects* (`SPI_GETCLIENTAREAANIMATION`) setting.

---

## Why Pure Native C++20?

| Metric | FluidicWall (Native C++20) | Typical Electron / WebView2 Engines |
|---|---|---|
| Binary Size | **`~1.38 MB`** single `.exe` | `80 – 250+ MB` |
| Extra Runtimes | **None** (built-in Windows DLLs) | Chromium / Node / .NET |
| Idle Pause in Fullscreen | **Automatic (`0%` render load)** | Often requires manual rules |
| Accessibility Tree | **Native Win32 UIA Provider** | Varies |

---

## Works Best Together: FluidicWall × FluidicIsland

Pair **FluidicWall** with [**FluidicIsland**](https://github.com/OpticalChalk100/fluidic-island) for a synchronized Windows 11 desktop experience—or download both together in **`FluidicSuite-v1.0.0-win64.zip`**:
- Both share live wallpaper & album-art colors 1:1 in real time.
- Both coordinate fullscreen detection cleanly so games and fullscreen videos stay completely unobstructed.
- Pairs seamlessly with FluidicIsland's 8-tab desktop controls, local Whisper voice commands, and Windows media HUD.

---

## Installation

> **Windows SmartScreen Note:** Because open-source builds are not yet signed with a paid commercial certificate, Microsoft Defender SmartScreen may show *"Windows protected your PC"* on first run. Click **More info → Run anyway**, or verify the file hash against [`SHA256SUMS.txt`](https://github.com/OpticalChalk100/fluidic-wall/releases/latest/download/SHA256SUMS.txt).

### Option 1: Installer (Recommended)
1. Download [`FluidicWall-Setup-1.0.0.exe`](https://github.com/OpticalChalk100/fluidic-wall/releases/latest/download/FluidicWall-Setup-1.0.0.exe).
2. Run it (installs per-user into `%LOCALAPPDATA%\FluidicWallApp`, no Administrator rights required).
3. Launch **FluidicWall** from the Start Menu and use the Gallery window or tray icon to pick wallpapers and customize FluidicDock.

### Option 2: Portable ZIP
1. Download [`FluidicWall-v1.0.0-win64-portable.zip`](https://github.com/OpticalChalk100/fluidic-wall/releases/latest/download/FluidicWall-v1.0.0-win64-portable.zip) (or [`FluidicSuite-v1.0.0-win64.zip`](https://github.com/OpticalChalk100/fluidic-wall/releases/latest/download/FluidicSuite-v1.0.0-win64.zip)).
2. Extract anywhere and double-click `FluidicWall.exe`.

---

## Build from Source

Requires **LLVM-MinGW UCRT (`x86_64`)**:

```powershell
winget install MartinStorsjo.LLVM-MinGW.UCRT
.\build.ps1
```

Outputs `build\FluidicWall.exe`.

---

## FAQ

- **Where are settings and downloaded wallpapers stored?** In `%LOCALAPPDATA%\FluidicWall` cleanly separated from the binary folder.
- **Does uninstalling restore the stock Windows taskbar?** Yes—closing or exiting FluidicWall cleanly restores stock taskbar visibility and auto-hide state.

## License

MIT License — see [LICENSE](LICENSE).
