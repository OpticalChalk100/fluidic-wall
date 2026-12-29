$ErrorActionPreference = 'Stop'
$clang = (Get-ChildItem "$env:LOCALAPPDATA\Microsoft\WinGet\Packages\MartinStorsjo.LLVM-MinGW*" -Recurse -Filter clang++.exe -ErrorAction SilentlyContinue | Select-Object -First 1).FullName
if (-not $clang) { $clang = (Get-Command clang++.exe -ErrorAction SilentlyContinue | Select-Object -First 1).Source }
if (-not $clang) { throw "clang++.exe (LLVM-MinGW UCRT) not found" }

$clangDir = Split-Path $clang -Parent
$windres = Get-ChildItem $clangDir -Filter "x86_64*windres*.exe" | Select-Object -First 1
if (-not $windres) { $windres = Get-ChildItem $clangDir -Filter "llvm-windres.exe" | Select-Object -First 1 }
if (-not $windres) { throw "x86_64/llvm-windres not found in $clangDir" }

New-Item -ItemType Directory -Path "$PSScriptRoot\build" -Force | Out-Null
$out = "$PSScriptRoot\build\FluidicWall.exe"
$resObj = "$PSScriptRoot\build\app.res.o"

& $windres.FullName "-F" "pe-x86-64" "--include-dir=$PSScriptRoot\src" "--include-dir=$PSScriptRoot\assets" -i "$PSScriptRoot\src\app.rc" -o $resObj -O coff
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }

$sources = @(
    "$PSScriptRoot\src\main.cpp",
    "$PSScriptRoot\src\app.cpp",
    "$PSScriptRoot\src\desktop_host.cpp",
    "$PSScriptRoot\src\video_shader_renderer.cpp",
    "$PSScriptRoot\src\webview_wallpaper.cpp",
    "$PSScriptRoot\src\taskbar_styler.cpp",
    "$PSScriptRoot\src\quick_panel.cpp",
    "$PSScriptRoot\src\store.cpp",
    "$PSScriptRoot\src\gallery.cpp",
    $resObj
)

$libs = @(
    '-ld3d11', '-ldxgi', '-ld3dcompiler', '-ld2d1', '-ldwrite',
    '-ldwmapi', '-lwinmm',
    '-lmfplat', '-lmfuuid', '-lwindowscodecs', '-lwinhttp',
    '-lcomdlg32', '-lole32', '-loleaut32', '-luuid', '-lruntimeobject',
    '-liphlpapi', '-lws2_32', '-lshell32', '-luser32', '-lgdi32', '-ladvapi32', '-luiautomationcore'
)

& $clang -std=c++20 -O2 -Os -I"$PSScriptRoot\third_party\webview2" -D_WIN32_WINNT=0x0A00 -DWINVER=0x0A00 -DNTDDI_VERSION=0x0A000008 `
    -Wall -Wextra -municode -mwindows `
    -static-libstdc++ -static-libgcc -s `
    @sources @libs -o $out

if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
$fi = Get-Item $out
Write-Output ("Built: {0} ({1:N0} bytes / {2:N2} MB)" -f $fi.FullName, $fi.Length, ($fi.Length / 1MB))

