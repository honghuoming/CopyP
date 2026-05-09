#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#elif _WIN32_WINNT < 0x0A00
#undef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif

#include "App.h"

#include <windows.h>
#include <commctrl.h>

namespace {

// Single-instance guard. If the mutex already exists, ping the existing
// window so the user gets one popup, not two.
HANDLE EnsureSingleInstance() {
    HANDLE m = CreateMutexW(nullptr, TRUE, L"CopyP.SingleInstance.Mutex");
    if (m && GetLastError() == ERROR_ALREADY_EXISTS) {
        if (HWND existing = FindWindowW(L"CopyP_MainWindow", nullptr)) {
            PostMessageW(existing, WM_HOTKEY, 0x4350, 0);
        }
        CloseHandle(m);
        return nullptr;
    }
    return m;
}

}  // namespace

int APIENTRY wWinMain(HINSTANCE hi, HINSTANCE, LPWSTR, int) {
    HANDLE mtx = EnsureSingleInstance();
    if (!mtx) return 0;

    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);

    INITCOMMONCONTROLSEX icc{ sizeof(icc), ICC_STANDARD_CLASSES };
    InitCommonControlsEx(&icc);

    int rc = 0;
    {
        copyp::App app(hi);
        rc = app.Run() ? 0 : 1;
    }

    ReleaseMutex(mtx);
    CloseHandle(mtx);
    return rc;
}
