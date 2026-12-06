#include "monitor/monitor_worker.h"
#include "core/brightness_math.h"
#include "core/config.h"
#include "monitor/display_enum.h"
#include "monitor/mccs_capabilities.h"

#include <algorithm>

namespace bm {

namespace {
constexpr uint64_t kIdleResourceReleaseMs = 2500;
} // namespace

MonitorWorker::MonitorWorker() = default;

MonitorWorker::~MonitorWorker() {
    Stop();
}

bool MonitorWorker::Start(HWND notifyWindow, const std::wstring& capsCachePath) {
    if (thread_) return true;
    notifyHwnd_ = notifyWindow;
    capsCachePath_ = capsCachePath;
    stopRequested_ = false;
    thread_ = CreateThread(nullptr, 0, ThreadEntry, this, 0, nullptr);
    return thread_ != nullptr;
}

void MonitorWorker::Stop() {
    if (!thread_) return;

    AcquireSRWLockExclusive(&lock_);
    stopRequested_ = true;
    WakeConditionVariable(&cv_);
    ReleaseSRWLockExclusive(&lock_);

    WaitForSingleObject(thread_, 4000);
    CloseHandle(thread_);
    thread_ = nullptr;
}

void MonitorWorker::SetSavedStates(const std::vector<MonitorSavedState>& savedStates) {
    AcquireSRWLockExclusive(&lock_);
    savedStates_ = savedStates;
    ReleaseSRWLockExclusive(&lock_);
}

void MonitorWorker::RequestRefresh(bool applySavedState, uint32_t delayMs) {
    const uint64_t now = GetTickCount64();
    AcquireSRWLockExclusive(&lock_);
    refreshRequested_ = true;
    refreshApplySaved_ = refreshApplySaved_ || applySavedState;
    refreshReadyAtMs_ = now + delayMs;
    WakeConditionVariable(&cv_);
    ReleaseSRWLockExclusive(&lock_);
}

void MonitorWorker::RequestSyncHardwareBrightness() {
    AcquireSRWLockExclusive(&lock_);
    syncRequested_ = true;
    WakeConditionVariable(&cv_);
    ReleaseSRWLockExclusive(&lock_);
}

void MonitorWorker::RequestSetBrightness(const std::wstring& monitorId, int brightness, bool immediate) {
    const uint64_t now = GetTickCount64();
    const int clamped = ClampBrightness(brightness);
    AcquireSRWLockExclusive(&lock_);
    for (auto& m : monitors_) {
        if (m.id == monitorId) {
            m.brightness = clamped;
            break;
        }
    }
    coalescer_.Enqueue(monitorId, clamped, now, immediate);
    WakeConditionVariable(&cv_);
    ReleaseSRWLockExclusive(&lock_);
}

void MonitorWorker::RequestSetVcpFeature(const std::wstring& monitorId, uint8_t vcpCode, uint32_t value, bool immediate) {
    if (vcpCode == vcp::kBrightness) {
        RequestSetBrightness(monitorId, static_cast<int>(value), immediate);
        return;
    }
    const uint64_t now = GetTickCount64();
    AcquireSRWLockExclusive(&lock_);
    // Optimistically update cached currentValue so sliders feel instant
    for (auto& c : capsCache_) {
        if (c.monitorId == monitorId) {
            if (auto* f = c.FindFeature(vcpCode)) {
                f->currentValue = value;
            }
            break;
        }
    }
    coalescer_.EnqueueVcp(monitorId, vcpCode, value, now, immediate);
    WakeConditionVariable(&cv_);
    ReleaseSRWLockExclusive(&lock_);
}

void MonitorWorker::RequestDiscoverCapabilities(const std::wstring& monitorId, bool forceRefresh) {
    AcquireSRWLockExclusive(&lock_);
    bool exists = false;
    for (auto& q : capsQueue_) {
        if (q.monitorId == monitorId) {
            q.forceRefresh = q.forceRefresh || forceRefresh;
            exists = true;
            break;
        }
    }
    if (!exists && capsQueue_.size() < 16) {
        capsQueue_.push_back(PendingCapsRequest{ monitorId, forceRefresh });
    }
    WakeConditionVariable(&cv_);
    ReleaseSRWLockExclusive(&lock_);
}

void MonitorWorker::RequestCaptureSnapshot(const std::wstring& monitorId) {
    AcquireSRWLockExclusive(&lock_);
    if (captureQueue_.size() < 16) {
        captureQueue_.push_back(monitorId);
    }
    WakeConditionVariable(&cv_);
    ReleaseSRWLockExclusive(&lock_);
}

void MonitorWorker::RequestRestoreSnapshot(const std::wstring& monitorId) {
    AcquireSRWLockExclusive(&lock_);
    if (restoreQueue_.size() < 16) {
        restoreQueue_.push_back(monitorId);
    }
    WakeConditionVariable(&cv_);
    ReleaseSRWLockExclusive(&lock_);
}

void MonitorWorker::OnSuspend() {
    AcquireSRWLockExclusive(&lock_);
    coalescer_.Clear();
    releaseRequested_ = true;
    WakeConditionVariable(&cv_);
    ReleaseSRWLockExclusive(&lock_);
}

void MonitorWorker::OnResume(bool restoreSavedState) {
    RequestRefresh(restoreSavedState, 800);
}

std::vector<MonitorInfo> MonitorWorker::GetMonitorsSnapshot() const {
    AcquireSRWLockShared(&lock_);
    std::vector<MonitorInfo> copy = monitors_;
    ReleaseSRWLockShared(&lock_);
    return copy;
}

bool MonitorWorker::GetCapabilitiesSnapshot(const std::wstring& monitorId, MonitorCapabilitySet& out) const {
    AcquireSRWLockShared(&lock_);
    for (const auto& c : capsCache_) {
        if (c.monitorId == monitorId) {
            out = c;
            ReleaseSRWLockShared(&lock_);
            return true;
        }
    }
    ReleaseSRWLockShared(&lock_);
    return false;
}

bool MonitorWorker::HasSnapshot(const std::wstring& monitorId) const {
    AcquireSRWLockShared(&lock_);
    for (const auto& s : snapshots_) {
        if (s.monitorId == monitorId && !s.values.empty()) {
            ReleaseSRWLockShared(&lock_);
            return true;
        }
    }
    ReleaseSRWLockShared(&lock_);
    return false;
}

DWORD WINAPI MonitorWorker::ThreadEntry(LPVOID param) {
    auto* self = static_cast<MonitorWorker*>(param);
    if (self) {
        self->WorkerLoop();
    }
    return 0;
}

void MonitorWorker::ReleaseIdleResources() noexcept {
    handleCache_.clear();
    wmi_.Release();
    hasActiveHandles_ = false;
}

bool MonitorWorker::AcquirePhysicalHandle(const MonitorInfo& mon, HANDLE& outHandle) {
    for (auto& entry : handleCache_) {
        if (entry.monitorId == mon.id && entry.hMonitor == mon.hMonitor && !entry.group.Empty()) {
            outHandle = entry.group.PrimaryHandle();
            return true;
        }
    }

    PhysicalMonitorGroup grp;
    if (!grp.Open(mon.hMonitor)) {
        outHandle = INVALID_HANDLE_VALUE;
        return false;
    }

    outHandle = grp.PrimaryHandle();
    handleCache_.push_back(CachedHandle{ mon.id, mon.hMonitor, std::move(grp) });
    hasActiveHandles_ = true;
    lastIoTickMs_ = GetTickCount64();
    return true;
}

void MonitorWorker::DoRefresh(bool applySavedState) {
    ReleaseIdleResources();

    std::vector<MonitorInfo> detected = EnumerateDisplayMonitors();

    bool hasInternalCandidate = false;
    for (const auto& m : detected) {
        if (m.isInternal) {
            hasInternalCandidate = true;
            break;
        }
    }

    std::vector<WmiDisplayBrightness> wmiDisplays;
    bool wmiQueried = false;

    auto ensureWmiQueried = [&]() {
        if (!wmiQueried) {
            wmiQueried = true;
            wmi_.QueryDisplays(wmiDisplays);
            if (!wmiDisplays.empty()) {
                hasActiveHandles_ = true;
                lastIoTickMs_ = GetTickCount64();
            }
        }
    };

    if (hasInternalCandidate) {
        ensureWmiQueried();
    }

    size_t wmiAssignIndex = 0;
    for (auto& mon : detected) {
        bool probed = false;

        if (mon.isInternal && wmiAssignIndex < wmiDisplays.size()) {
            const auto& wd = wmiDisplays[wmiAssignIndex++];
            mon.method = ControlMethod::WmiInternal;
            mon.hardwareSupported = true;
            mon.rawMin = 0;
            mon.rawMax = 100;
            mon.rawCurrent = static_cast<uint32_t>(ClampBrightness(wd.currentBrightness));
            mon.brightness = ClampBrightness(wd.currentBrightness);
            mon.wmiLevels = wd.levels;
            mon.statusNote = wd.instanceName;
            probed = true;
        }

        if (!probed) {
            PhysicalMonitorGroup grp;
            if (grp.Open(mon.hMonitor)) {
                const DxvaProbeResult pr = ProbeDxvaHandle(grp.PrimaryHandle());
                if (pr.supported) {
                    mon.method = pr.method;
                    mon.hardwareSupported = true;
                    mon.rawMin = pr.rawMin;
                    mon.rawMax = pr.rawMax;
                    mon.rawCurrent = pr.rawCurrent;
                    mon.brightness = RawToNormalized(pr.rawCurrent, pr.rawMin, pr.rawMax);
                    probed = true;
                }
            }
        }

        if (!probed && !wmiQueried) {
            ensureWmiQueried();
            if (wmiAssignIndex < wmiDisplays.size()) {
                const auto& wd = wmiDisplays[wmiAssignIndex++];
                mon.isInternal = true;
                mon.method = ControlMethod::WmiInternal;
                mon.hardwareSupported = true;
                mon.rawMin = 0;
                mon.rawMax = 100;
                mon.rawCurrent = static_cast<uint32_t>(ClampBrightness(wd.currentBrightness));
                mon.brightness = ClampBrightness(wd.currentBrightness);
                mon.wmiLevels = wd.levels;
                mon.statusNote = wd.instanceName;
                probed = true;
            }
        }

        if (!probed) {
            mon.method = ControlMethod::SoftwareOnly;
            mon.hardwareSupported = false;
            mon.rawMin = 0;
            mon.rawMax = 100;
            mon.brightness = 100;
            mon.statusNote = L"DDC/CI unavailable (software fallback)";
        }
    }

    std::vector<MonitorSavedState> savedCopy;
    AcquireSRWLockShared(&lock_);
    savedCopy = savedStates_;
    ReleaseSRWLockShared(&lock_);

    std::vector<CoalescedCommand> restoreCmds;
    for (auto& mon : detected) {
        for (const auto& st : savedCopy) {
            if (st.id == mon.id) {
                mon.softwareDim = ClampSoftwareDim(st.softwareDim);
                mon.hidden = st.hidden;
                mon.customName = st.customName;
                mon.minBrightness = ClampBrightness(st.minBrightness);
                mon.maxBrightness = std::max(mon.minBrightness, ClampBrightness(st.maxBrightness));
                mon.controlEnabled = st.controlEnabled;
                mon.syncSelected = st.syncSelected;
                if (applySavedState && mon.controlEnabled) {
                    const int desired = ApplyBrightnessLimits(st.brightness, mon.minBrightness, mon.maxBrightness);
                    if (mon.hardwareSupported && desired != mon.brightness) {
                        mon.brightness = desired;
                        restoreCmds.push_back(CoalescedCommand{ mon.id, vcp::kBrightness, static_cast<uint32_t>(desired), 0 });
                    } else if (!mon.hardwareSupported) {
                        mon.brightness = desired;
                    }
                }
                break;
            }
        }
    }

    AcquireSRWLockExclusive(&lock_);
    monitors_ = detected;
    ReleaseSRWLockExclusive(&lock_);

    for (const auto& cmd : restoreCmds) {
        DoApplyCommand(cmd);
    }

    if (notifyHwnd_) {
        PostMessageW(notifyHwnd_, WM_APP_MONITORS_UPDATED, 0, 0);
    }
}

void MonitorWorker::DoSyncHardwareBrightness() {
    std::vector<MonitorInfo> snap;
    AcquireSRWLockShared(&lock_);
    snap = monitors_;
    ReleaseSRWLockShared(&lock_);

    if (snap.empty()) return;

    bool anyChanged = false;
    std::vector<WmiDisplayBrightness> wmiDisplays;
    bool wmiQueried = false;

    for (auto& mon : snap) {
        if (!mon.hardwareSupported) continue;

        if (mon.method == ControlMethod::WmiInternal) {
            if (!wmiQueried) {
                wmiQueried = true;
                wmi_.QueryDisplays(wmiDisplays);
                hasActiveHandles_ = true;
                lastIoTickMs_ = GetTickCount64();
            }
            for (const auto& wd : wmiDisplays) {
                if (wd.instanceName == mon.statusNote) {
                    const int fresh = ClampBrightness(wd.currentBrightness);
                    if (fresh != mon.brightness) {
                        mon.brightness = fresh;
                        mon.rawCurrent = static_cast<uint32_t>(fresh);
                        anyChanged = true;
                    }
                    break;
                }
            }
        } else if (mon.method == ControlMethod::DxvaHighLevel || mon.method == ControlMethod::DdcVcp0x10) {
            HANDLE hPhys = INVALID_HANDLE_VALUE;
            if (AcquirePhysicalHandle(mon, hPhys)) {
                const DxvaProbeResult pr = ProbeDxvaHandle(hPhys);
                lastIoTickMs_ = GetTickCount64();
                if (pr.supported) {
                    const int fresh = RawToNormalized(pr.rawCurrent, pr.rawMin, pr.rawMax);
                    if (fresh != mon.brightness || pr.rawMin != mon.rawMin || pr.rawMax != mon.rawMax) {
                        mon.rawMin = pr.rawMin;
                        mon.rawMax = pr.rawMax;
                        mon.rawCurrent = pr.rawCurrent;
                        mon.brightness = fresh;
                        mon.method = pr.method;
                        mon.hasError = false;
                        anyChanged = true;
                    }
                }
            }
        }
    }

    if (anyChanged) {
        AcquireSRWLockExclusive(&lock_);
        for (auto& dst : monitors_) {
            for (const auto& src : snap) {
                if (dst.id == src.id) {
                    dst.brightness = src.brightness;
                    dst.rawMin = src.rawMin;
                    dst.rawMax = src.rawMax;
                    dst.rawCurrent = src.rawCurrent;
                    dst.method = src.method;
                    dst.hasError = src.hasError;
                    break;
                }
            }
        }
        ReleaseSRWLockExclusive(&lock_);

        if (notifyHwnd_) {
            PostMessageW(notifyHwnd_, WM_APP_MONITORS_UPDATED, 0, 0);
        }
    }
}

void MonitorWorker::DoDiscoverCapabilities(const PendingCapsRequest& req) {
    // Load local capability cache strictly lazily on first discovery request
    if (!capsCacheLoaded_ && !capsCachePath_.empty()) {
        capsCacheLoaded_ = true;
        std::vector<MonitorCapabilitySet> loaded;
        if (LoadCapabilityCache(capsCachePath_, loaded)) {
            for (auto& c : loaded) HydrateCapabilityMetadata(c);
            AcquireSRWLockExclusive(&lock_);
            capsCache_ = std::move(loaded);
            ReleaseSRWLockExclusive(&lock_);
        }
    }

    MonitorInfo monCopy;
    bool found = false;
    AcquireSRWLockShared(&lock_);
    for (const auto& m : monitors_) {
        if (m.id == req.monitorId) {
            monCopy = m;
            found = true;
            break;
        }
    }
    ReleaseSRWLockShared(&lock_);
    if (!found) return;

    // Check valid cache hit (matching monitorId + EDID hash)
    MonitorCapabilitySet cached;
    bool haveCacheHit = false;
    if (!req.forceRefresh) {
        AcquireSRWLockShared(&lock_);
        for (const auto& c : capsCache_) {
            if (c.monitorId == monCopy.id && c.probed && c.edidHash == monCopy.edid.edidHash) {
                cached = c;
                haveCacheHit = true;
                break;
            }
        }
        ReleaseSRWLockShared(&lock_);
    }

    if (haveCacheHit) {
        // Refresh current values quickly on open so sliders reflect real hardware values!
        if (monCopy.method == ControlMethod::DxvaHighLevel || monCopy.method == ControlMethod::DdcVcp0x10) {
            HANDLE hPhys = INVALID_HANDLE_VALUE;
            if (AcquirePhysicalHandle(monCopy, hPhys)) {
                for (auto& f : cached.features) {
                    if (f.isWriteOnly || f.status != VcpCapabilityStatus::Writable) continue;
                    uint32_t cur = 0, mx = 0;
                    MC_VCP_CODE_TYPE vt = MC_SET_PARAMETER;
                    if (ReadVcpFeature(hPhys, f.code, cur, mx, vt)) {
                        f.currentValue = cur;
                        if (mx > 0) f.maxValue = mx;
                    }
                }
                lastIoTickMs_ = GetTickCount64();
            }
        }
        AcquireSRWLockExclusive(&lock_);
        for (auto& c : capsCache_) {
            if (c.monitorId == monCopy.id) { c = cached; break; }
        }
        ReleaseSRWLockExclusive(&lock_);

        if (notifyHwnd_) PostMessageW(notifyHwnd_, WM_APP_CAPS_READY, 1, 0);
        return;
    }

    // Perform live MCCS/VCP capability discovery
    MonitorCapabilitySet discovered;
    discovered.monitorId = monCopy.id;
    discovered.edidHash = monCopy.edid.edidHash;
    discovered.probed = true;

    if (monCopy.method == ControlMethod::DxvaHighLevel || monCopy.method == ControlMethod::DdcVcp0x10) {
        HANDLE hPhys = INVALID_HANDLE_VALUE;
        if (AcquirePhysicalHandle(monCopy, hPhys)) {
            DiscoverMonitorCapabilities(hPhys, monCopy, discovered);
            lastIoTickMs_ = GetTickCount64();
        }
    } else if (monCopy.method == ControlMethod::WmiInternal) {
        // Internal laptop panel exposes brightness via WMI only
        VcpFeatureInfo br{};
        br.code = vcp::kBrightness;
        br.name = L"Brightness (WMI Internal)";
        br.category = VcpCategory::Image;
        br.status = VcpCapabilityStatus::Writable;
        br.isContinuous = true;
        br.currentValue = static_cast<uint32_t>(monCopy.brightness);
        br.maxValue = 100;
        discovered.features.push_back(std::move(br));
        discovered.mccsVersion = L"WMI (Internal Panel)";
    }

    std::vector<MonitorCapabilitySet> cacheSnapshot;
    AcquireSRWLockExclusive(&lock_);
    bool replaced = false;
    for (auto& c : capsCache_) {
        if (c.monitorId == monCopy.id) {
            c = discovered;
            replaced = true;
            break;
        }
    }
    if (!replaced) {
        capsCache_.push_back(discovered);
    }
    cacheSnapshot = capsCache_;
    ReleaseSRWLockExclusive(&lock_);

    if (!capsCachePath_.empty()) {
        SaveCapabilityCache(capsCachePath_, cacheSnapshot);
    }

    if (notifyHwnd_) {
        PostMessageW(notifyHwnd_, WM_APP_CAPS_READY, 1, 0);
    }
}

void MonitorWorker::DoCaptureSnapshot(const std::wstring& monitorId) {
    MonitorInfo monCopy;
    MonitorCapabilitySet capsCopy;
    bool ok = false;
    AcquireSRWLockShared(&lock_);
    for (const auto& m : monitors_) {
        if (m.id == monitorId) { monCopy = m; ok = true; break; }
    }
    for (const auto& c : capsCache_) {
        if (c.monitorId == monitorId) { capsCopy = c; break; }
    }
    ReleaseSRWLockShared(&lock_);
    if (!ok || !capsCopy.probed) return;

    HANDLE hPhys = INVALID_HANDLE_VALUE;
    if (AcquirePhysicalHandle(monCopy, hPhys)) {
        MonitorVcpSnapshot snap;
        if (CaptureMonitorVcpSnapshot(hPhys, capsCopy, snap)) {
            AcquireSRWLockExclusive(&lock_);
            bool replaced = false;
            for (auto& s : snapshots_) {
                if (s.monitorId == monitorId) { s = std::move(snap); replaced = true; break; }
            }
            if (!replaced) snapshots_.push_back(std::move(snap));
            ReleaseSRWLockExclusive(&lock_);
            if (notifyHwnd_) PostMessageW(notifyHwnd_, WM_APP_SNAPSHOT_READY, 1, 0);
        }
        lastIoTickMs_ = GetTickCount64();
    }
}

void MonitorWorker::DoRestoreSnapshot(const std::wstring& monitorId) {
    MonitorInfo monCopy;
    MonitorVcpSnapshot snapCopy;
    bool ok = false;
    AcquireSRWLockShared(&lock_);
    for (const auto& m : monitors_) {
        if (m.id == monitorId) { monCopy = m; ok = true; break; }
    }
    for (const auto& s : snapshots_) {
        if (s.monitorId == monitorId) { snapCopy = s; break; }
    }
    ReleaseSRWLockShared(&lock_);
    if (!ok || snapCopy.values.empty()) return;

    HANDLE hPhys = INVALID_HANDLE_VALUE;
    if (AcquirePhysicalHandle(monCopy, hPhys)) {
        const bool restored = RestoreMonitorVcpSnapshot(hPhys, snapCopy);
        lastIoTickMs_ = GetTickCount64();
        if (notifyHwnd_) {
            PostMessageW(notifyHwnd_, WM_APP_VCP_APPLIED, restored ? 1 : 0, 0);
        }
    }
}

void MonitorWorker::DoApplyCommand(const CoalescedCommand& cmd) {
    MonitorInfo monCopy;
    bool found = false;

    AcquireSRWLockShared(&lock_);
    for (const auto& m : monitors_) {
        if (m.id == cmd.monitorId) {
            monCopy = m;
            found = true;
            break;
        }
    }
    ReleaseSRWLockShared(&lock_);

    if (!found || !monCopy.hardwareSupported) {
        return;
    }

    bool ok = false;
    ControlMethod updatedMethod = monCopy.method;

    if (cmd.vcpCode == vcp::kBrightness) {
        const int targetPct = ClampBrightness(static_cast<int>(cmd.targetValue));
        if (monCopy.method == ControlMethod::WmiInternal) {
            const uint8_t snapped = SnapToWmiLevel(targetPct, monCopy.wmiLevels);
            ok = wmi_.SetBrightness(monCopy.statusNote, snapped);
            hasActiveHandles_ = true;
            lastIoTickMs_ = GetTickCount64();
        } else if (monCopy.method == ControlMethod::DxvaHighLevel || monCopy.method == ControlMethod::DdcVcp0x10) {
            HANDLE hPhys = INVALID_HANDLE_VALUE;
            if (AcquirePhysicalHandle(monCopy, hPhys)) {
                ok = SetDxvaHandleBrightness(hPhys, updatedMethod, monCopy.rawMin, monCopy.rawMax, targetPct);
                if (!ok) {
                    handleCache_.erase(
                        std::remove_if(handleCache_.begin(), handleCache_.end(),
                                       [&](const CachedHandle& c) { return c.monitorId == monCopy.id; }),
                        handleCache_.end());
                    if (AcquirePhysicalHandle(monCopy, hPhys)) {
                        ok = SetDxvaHandleBrightness(hPhys, updatedMethod, monCopy.rawMin, monCopy.rawMax, targetPct);
                    }
                }
                lastIoTickMs_ = GetTickCount64();
            }
        }

        AcquireSRWLockExclusive(&lock_);
        for (auto& m : monitors_) {
            if (m.id == cmd.monitorId) {
                m.method = updatedMethod;
                m.hasError = !ok;
                if (ok) {
                    m.rawCurrent = NormalizedToRaw(targetPct, m.rawMin, m.rawMax);
                }
                break;
            }
        }
        for (auto& c : capsCache_) {
            if (c.monitorId == cmd.monitorId) {
                if (auto* f = c.FindFeature(vcp::kBrightness)) {
                    f->currentValue = NormalizedToRaw(targetPct, monCopy.rawMin, monCopy.rawMax);
                }
                break;
            }
        }
        ReleaseSRWLockExclusive(&lock_);

        if (notifyHwnd_) {
            PostMessageW(notifyHwnd_, WM_APP_BRIGHTNESS_APPLIED, ok ? 1 : 0, 0);
        }
    } else {
        // Generic MCCS VCP write (external DDC/CI monitors only)
        if (monCopy.method == ControlMethod::DxvaHighLevel || monCopy.method == ControlMethod::DdcVcp0x10) {
            HANDLE hPhys = INVALID_HANDLE_VALUE;
            if (AcquirePhysicalHandle(monCopy, hPhys)) {
                ok = WriteVcpFeature(hPhys, cmd.vcpCode, cmd.targetValue);
                lastIoTickMs_ = GetTickCount64();
            }
        }
        if (notifyHwnd_) {
            PostMessageW(notifyHwnd_, WM_APP_VCP_APPLIED, ok ? 1 : 0, static_cast<LPARAM>(cmd.vcpCode));
        }
    }
}

void MonitorWorker::WorkerLoop() {
    while (true) {
        bool doRefresh = false;
        bool applySaved = false;
        bool doSync = false;
        bool doRelease = false;
        std::vector<CoalescedCommand> readyCmds;
        PendingCapsRequest capsReq{};
        bool doCaps = false;
        std::wstring snapCapId;
        std::wstring snapRestId;

        AcquireSRWLockExclusive(&lock_);
        while (true) {
            if (stopRequested_) {
                ReleaseSRWLockExclusive(&lock_);
                ReleaseIdleResources();
                wmi_.UninitializeThread();
                return;
            }

            if (releaseRequested_) {
                releaseRequested_ = false;
                doRelease = true;
                break;
            }

            const uint64_t now = GetTickCount64();

            if (refreshRequested_ && refreshReadyAtMs_ <= now) {
                refreshRequested_ = false;
                doRefresh = true;
                applySaved = refreshApplySaved_;
                refreshApplySaved_ = false;
                break;
            }

            readyCmds = coalescer_.PopReady(now);
            if (!readyCmds.empty()) {
                break;
            }

            if (!capsQueue_.empty()) {
                capsReq = std::move(capsQueue_.front());
                capsQueue_.erase(capsQueue_.begin());
                doCaps = true;
                break;
            }

            if (!captureQueue_.empty()) {
                snapCapId = std::move(captureQueue_.front());
                captureQueue_.erase(captureQueue_.begin());
                break;
            }

            if (!restoreQueue_.empty()) {
                snapRestId = std::move(restoreQueue_.front());
                restoreQueue_.erase(restoreQueue_.begin());
                break;
            }

            if (syncRequested_) {
                syncRequested_ = false;
                doSync = true;
                break;
            }

            uint64_t waitMs = UINT64_MAX;
            if (refreshRequested_) {
                waitMs = (refreshReadyAtMs_ > now) ? (refreshReadyAtMs_ - now) : 0ULL;
            }
            const uint64_t cmdWait = coalescer_.NextWaitMs(now);
            if (cmdWait < waitMs) {
                waitMs = cmdWait;
            }
            if (hasActiveHandles_) {
                const uint64_t idleExpiry = lastIoTickMs_ + kIdleResourceReleaseMs;
                if (idleExpiry <= now) {
                    doRelease = true;
                    break;
                }
                const uint64_t relWait = idleExpiry - now;
                if (relWait < waitMs) {
                    waitMs = relWait;
                }
            }

            const DWORD dwWait = (waitMs == UINT64_MAX)
                ? INFINITE
                : static_cast<DWORD>(std::min<uint64_t>(waitMs, 60000ULL));
            SleepConditionVariableSRW(&cv_, &lock_, dwWait, 0);
        }
        ReleaseSRWLockExclusive(&lock_);

        if (doRelease) {
            ReleaseIdleResources();
            continue;
        }
        if (doRefresh) {
            DoRefresh(applySaved);
            continue;
        }
        if (doCaps) {
            DoDiscoverCapabilities(capsReq);
            continue;
        }
        if (!snapCapId.empty()) {
            DoCaptureSnapshot(snapCapId);
            continue;
        }
        if (!snapRestId.empty()) {
            DoRestoreSnapshot(snapRestId);
            continue;
        }
        if (doSync) {
            DoSyncHardwareBrightness();
            continue;
        }
        for (const auto& cmd : readyCmds) {
            DoApplyCommand(cmd);
        }
    }
}

} // namespace bm
