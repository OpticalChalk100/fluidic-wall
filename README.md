# PulseWall

An ultra-lightweight pure-native **C++20 Win32 + Direct3D 11 + Direct2D + Media Foundation** Live Wallpaper Engine and Floating Taskbar (`PulseDock`) for Windows 10/11 (x64), built with zero WebView2, Chromium, or .NET runtime overhead.

## Features
- **3 Zero-Browser Wallpaper Engines:**
  1. **8 Built-in Interactive 60fps GPU Shaders** (*Aurora Silk*, *Cosmic Nebula*, *Neon Matrix*, *Synthwave Horizon*, *Deep Ocean*, *Starfield Warp*, *Ember Drift*, *Obsidian Mesh*) + custom `.hlsl` shaders.
  2. **Hardware Video Player** (`IMFMediaEngine` DXGI GPU-accelerated `.mp4`, `.mkv`, `.webm`, `.mov`, `.avi`).
  3. **Animated GIF & Image Engine** (`WIC` + D3D11 Cover crop).
- **Interactive Floating PulseDock Taskbar:**
  - Split Dynamic Islands, macOS Magnify Dock, Capsule, Full Bar, or Icons Only.
  - **Live Song Cover + Wallpaper Sync:** Shows your wallpaper palette at rest and smoothly shifts to the active playing song's cover art colors—plus real-time 6-band audio visualizer waves.
  - Shares live theme state automatically with **PulseIsland**.
- **3,000+ Online Wallpapers & Local Import:** Built-in Gallery & Store browser + drag-and-drop video/GIF/image/shader import.
- **Smart Fullscreen Auto-Hide & Power Saving:** Automatically pauses wallpaper rendering and hides PulseDock during fullscreen games, VLC, and browser (Brave/Chrome/Edge YouTube/F11) playback.

## Installation (Any Windows 10/11 x64 Laptop)
Zero extra runtimes or DLLs needed—everything uses built-in Windows 10/11 APIs.

### Option 1: Installer (Recommended)
1. Download `PulseWall-Setup-1.0.0.exe` from the `releases` folder.
2. Run the installer (no Administrator rights required).
3. Launch **PulseWall** from the Start Menu—use the Gallery window or system tray icon to pick wallpapers and customize PulseDock.

### Option 2: Portable ZIP
1. Download `PulseWall-v1.0.0-win64-portable.zip` (or `PulseSuite-v1.0.0-win64.zip` with PulseIsland included).
2. Extract anywhere and double-click `PulseWall.exe`.

## System Requirements
- Windows 10 (1903+) or Windows 11 (64-bit x64)
- DirectX 10/11 compatible GPU (integrated or discrete)
- ~2 MB disk space (user settings & downloaded wallpapers are stored in `%LOCALAPPDATA%\PulseWall`)

## Build from Source
Requires LLVM-MinGW UCRT (`MartinStorsjo.LLVM-MinGW.UCRT`):
```powershell
.\build.ps1
```
Output: `build\PulseWall.exe`
