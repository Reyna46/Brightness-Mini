#include "core/single_instance.h"
#include "core/types.h"

namespace bm {

SingleInstanceGuard::~SingleInstanceGuard() {
    if (mutex_) {
        ReleaseMutex(mutex_);
        CloseHandle(mutex_);
        mutex_ = nullptr;
    }
}

bool SingleInstanceGuard::Acquire() {
    mutex_ = CreateMutexW(nullptr, TRUE, kSingleInstanceMutex);
    if (!mutex_) {
        return true; // Fail-open if mutex creation itself fails
    }
    if (GetLastError() == ERROR_ALREADY_EXISTS) {
        CloseHandle(mutex_);
        mutex_ = nullptr;
        return false;
    }
    return true;
}

void SingleInstanceGuard::NotifyExistingInstance() {
    HWND hwnd = FindWindowW(kHostWindowClass, nullptr);
    if (hwnd) {
        PostMessageW(hwnd, WM_APP_SHOW_POPUP, 0, 0);
    }
}

} // namespace bm
