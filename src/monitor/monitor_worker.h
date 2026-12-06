#pragma once

#include "core/coalescer.h"
#include "core/types.h"
#include "monitor/dxva_backend.h"
#include "monitor/wmi_backend.h"

#include <windows.h>
#include <string>
#include <vector>

namespace bm {

// Event-driven background worker thread that owns all potentially slow DDC/CI and WMI I/O.
// - Sleeps infinitely when idle (0% CPU).
// - Coalesces and debounces rapid brightness & VCP updates per (monitorId, vcpCode).
// - Lazily discovers & caches MCCS/VCP capabilities on demand.
// - Automatically releases physical monitor handles and WMI COM interfaces after idle timeout.
class MonitorWorker {
public:
    MonitorWorker();
    ~MonitorWorker();

    MonitorWorker(const MonitorWorker&) = delete;
    MonitorWorker& operator=(const MonitorWorker&) = delete;

    bool Start(HWND notifyWindow, const std::wstring& capsCachePath);
    void Stop();

    void SetSavedStates(const std::vector<MonitorSavedState>& savedStates);

    // Asynchronous display re-enumeration (optionally debounced by delayMs).
    void RequestRefresh(bool applySavedState, uint32_t delayMs = 0);

    // Lightweight non-blocking sync of current hardware brightness (detects manual OSD changes).
    void RequestSyncHardwareBrightness();

    // Queue a coalesced hardware brightness write (0..100) for a specific monitor.
    void RequestSetBrightness(const std::wstring& monitorId, int brightness, bool immediate = false);

    // Queue a coalesced generic MCCS VCP write (contrast, sharpness, RGB gain, volume, input, power, etc.).
    void RequestSetVcpFeature(const std::wstring& monitorId, uint8_t vcpCode, uint32_t value, bool immediate = false);

    // Lazy capability discovery (uses local cache unless forceRefresh=true). Posts WM_APP_CAPS_READY.
    void RequestDiscoverCapabilities(const std::wstring& monitorId, bool forceRefresh = false);

    // Backup or restore readable VCP settings snapshot.
    void RequestCaptureSnapshot(const std::wstring& monitorId);
    void RequestRestoreSnapshot(const std::wstring& monitorId);

    // Power lifecycle notifications: release handles immediately on suspend, refresh on resume.
    void OnSuspend();
    void OnResume(bool restoreSavedState);

    // Thread-safe snapshots for UI thread.
    std::vector<MonitorInfo> GetMonitorsSnapshot() const;
    bool GetCapabilitiesSnapshot(const std::wstring& monitorId, MonitorCapabilitySet& out) const;
    bool HasSnapshot(const std::wstring& monitorId) const;

private:
    struct CachedHandle {
        std::wstring         monitorId;
        HMONITOR             hMonitor = nullptr;
        PhysicalMonitorGroup group;
    };

    struct PendingCapsRequest {
        std::wstring monitorId;
        bool         forceRefresh = false;
    };

    static DWORD WINAPI ThreadEntry(LPVOID param);
    void WorkerLoop();

    void DoRefresh(bool applySavedState);
    void DoSyncHardwareBrightness();
    void DoApplyCommand(const CoalescedCommand& cmd);
    void DoDiscoverCapabilities(const PendingCapsRequest& req);
    void DoCaptureSnapshot(const std::wstring& monitorId);
    void DoRestoreSnapshot(const std::wstring& monitorId);

    bool AcquirePhysicalHandle(const MonitorInfo& mon, HANDLE& outHandle);
    void ReleaseIdleResources() noexcept;

    HWND         notifyHwnd_ = nullptr;
    HANDLE       thread_ = nullptr;
    std::wstring capsCachePath_;

    mutable SRWLOCK    lock_ = SRWLOCK_INIT;
    CONDITION_VARIABLE cv_   = CONDITION_VARIABLE_INIT;

    bool        stopRequested_ = false;
    bool        refreshRequested_ = false;
    bool        refreshApplySaved_ = false;
    uint64_t    refreshReadyAtMs_ = 0;
    bool        syncRequested_ = false;
    bool        releaseRequested_ = false;

    BrightnessCoalescer               coalescer_{ 25 };
    std::vector<MonitorInfo>          monitors_;
    std::vector<MonitorSavedState>    savedStates_;
    std::vector<MonitorCapabilitySet> capsCache_;
    std::vector<MonitorVcpSnapshot>   snapshots_;
    std::vector<PendingCapsRequest>   capsQueue_;
    std::vector<std::wstring>         captureQueue_;
    std::vector<std::wstring>         restoreQueue_;

    // Worker-thread-only state:
    bool                      capsCacheLoaded_ = false;
    std::vector<CachedHandle> handleCache_;
    WmiBrightnessBackend      wmi_;
    uint64_t                  lastIoTickMs_ = 0;
    bool                      hasActiveHandles_ = false;
};

} // namespace bm
