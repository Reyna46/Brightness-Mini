#include "core/single_instance.h"
#include "ui/app_controller.h"

#include <windows.h>
#include <cstring>

namespace {

void EnablePerMonitorDpiV2() noexcept {
    using SetDpiCtxFn = BOOL(WINAPI*)(DPI_AWARENESS_CONTEXT);
    if (auto fn = reinterpret_cast<SetDpiCtxFn>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"user32.dll"), "SetProcessDpiAwarenessContext")))) {
        fn(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    }
}

bool HasCommandLineFlag(const wchar_t* cmdLine, const wchar_t* flag) noexcept {
    return cmdLine && flag && wcsstr(cmdLine, flag) != nullptr;
}

} // namespace

int WINAPI wWinMain(HINSTANCE hInstance, HINSTANCE, PWSTR lpCmdLine, int) {
    EnablePerMonitorDpiV2();

    bm::SingleInstanceGuard singleInstance;
    if (!singleInstance.Acquire()) {
        bm::SingleInstanceGuard::NotifyExistingInstance();
        return 0;
    }

    const bool startedAtBoot = HasCommandLineFlag(lpCmdLine, L"--startup");

    bm::AppController app;
    if (!app.Initialize(hInstance, startedAtBoot)) {
        return 1;
    }

    const int exitCode = app.RunMessageLoop();
    app.Shutdown();
    return exitCode;
}
