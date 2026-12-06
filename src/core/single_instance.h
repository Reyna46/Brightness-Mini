#pragma once

#include <windows.h>

namespace bm {

class SingleInstanceGuard {
public:
    SingleInstanceGuard() = default;
    ~SingleInstanceGuard();

    SingleInstanceGuard(const SingleInstanceGuard&) = delete;
    SingleInstanceGuard& operator=(const SingleInstanceGuard&) = delete;

    // Returns true if this process is the sole instance; false if another instance is already running.
    bool Acquire();

    // Wakes the already-running instance (shows its popup window).
    static void NotifyExistingInstance();

private:
    HANDLE mutex_ = nullptr;
};

} // namespace bm
