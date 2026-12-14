#include "app.hpp"

int WINAPI wWinMain(HINSTANCE hInst, HINSTANCE, PWSTR cmdLine, int) {
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\FluidicWallSingleInstance");
    if (mutex && GetLastError() == ERROR_ALREADY_EXISTS) {
        // If already running, bring up Gallery window if user clicked exe again
        HWND existing = FindWindowW(L"FluidicWallDesktopHostWnd", L"FluidicWall");
        if (existing) PostMessageW(existing, WM_COMMAND, 3001, 0);
        CloseHandle(mutex);
        return 0;
    }

    bool openGallery = true;
    if (cmdLine && wcsstr(cmdLine, L"--minimized") != nullptr) {
        openGallery = false;
    }

    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    FluidicWallApp app;
    int code = 0;
    if (app.Init(hInst, openGallery)) {
        code = app.Run();
    }
    if (SUCCEEDED(hr)) CoUninitialize();
    if (mutex) CloseHandle(mutex);
    return code;
}

