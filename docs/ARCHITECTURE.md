# Brightness Mini — Architecture Documentation (v2.0 Monitor Control Center)

## Design Philosophy

Brightness Mini v2.0 extends the original tray brightness utility into a complete **Native Windows Monitor Control Center** (Universal EDID/MCCS Virtual Remote + Windows Display Mode Controls + Multi-Monitor Profiles + Independent Monitor/PC Power Manager + Eco Mode) while preserving strict native C++20/Win32 performance discipline:

- Zero browser runtimes, zero managed runtimes, zero external runtime DLLs.
- Single UI thread (`GetMessageW`) + single background `MonitorWorker` thread (`SRWLOCK` + `CONDITION_VARIABLE`).
- Zero continuous hardware polling, zero busy countdown loops, zero background services, zero network requests.
- Strictly lazy creation and immediate destruction of all heavy UI surfaces (`PopupWindow`, `ControlCenterWindow`, `OverlayDimmer`, and pre-shutdown warning dialogs).

---

## Modular Architecture

```text
+------------------------------------------------------------------------+
|                       Main UI Thread (GetMessageW)                     |
|                                                                        |
|  src/main.cpp (DPI PerMonitorV2, SingleInstanceGuard mutex)            |
|      |                                                                 |
|      v                                                                 |
|  AppController (hidden top-level host HWND: BrightnessMini_HostWnd)    |
|   ├── TrayIcon             (v4 tray icon, hover-only WH_MOUSE_LL wheel)|
|   ├── PopupWindow          (Compact Acrylic/Solid tray flyout)         |
|   ├── ControlCenterWindow  (Strictly lazy 5-tab native Win32 dialog)   |
|   │     ├── Tab 0: Virtual Remote (dynamic verified VCP sliders/combos)|
|   │     ├── Tab 1: Display & Windows (Res/Hz/Orient/HDR/Primary/DPI)   |
|   │     ├── Tab 2: Profiles & Limits (Per-mon limits, sync, import/exp)|
|   │     ├── Tab 3: Power Manager (Simultaneous Monitor + PC timers)    |
|   │     └── Tab 4: App, Eco Mode & Hotkeys                             |
|   ├── PowerManager         (One-shot Win32 timers + adaptive idle off) |
|   ├── HotkeyManager        (RegisterHotKey + guaranteed dim recovery)  |
|   ├── OverlayDimmer        (Lazy click-through overlays, max alpha 216)|
|   └── Config / Startup     (Atomic INI + Profile INI + Caps Cache INI) |
+------------------------------------+-----------------------------------+
                                     |  SRWLOCK + CONDITION_VARIABLE
                                     |  Bounded (monitorId, vcpCode) queue
                                     v
+------------------------------------------------------------------------+
|                    Background MonitorWorker Thread                     |
|                                                                        |
|  ├── DisplayEnum + EdidParser (QueryDisplayConfig + HKLM EDID blobs)   |
|  ├── CapabilityEngine (MCCS 2.2A parser + VCP read verify + MonitorDB) |
|  ├── DxvaBackend  (HL + Low-Level VCP + HANDLE(0) safe + VCP snapshots)|
|  ├── WmiBackend   (Strictly lazy MTA COM root\wmi for laptop panels)   |
|  └── Idle Releaser (Destroys handles & WMI proxies after 2.5s idle)    |
+------------------------------------------------------------------------+
```

---

## Key Subsystems

### 1. EDID Hardware Detection (`src/monitor/edid_parser.cpp`)
- Reads monitor EDID blocks from read-only `HKLM\SYSTEM\CurrentControlSet\Enum\DISPLAY\<HWID>\<Instance>\Device Parameters\EDID` matched against DisplayConfig's `monitorDevicePath` (zero admin required).
- Decodes 3-letter PNP manufacturer ID, product code, 32-bit / ASCII `0xFF` serial number, `0xFC` model name, manufacture week/year, preferred native timing resolution, and a 64-bit FNV-1a `edidHash` used to validate the local capability cache.

### 2. MCCS/VCP Capability Discovery Engine (`src/monitor/mccs_capabilities.cpp`, `dxva_backend.cpp`, `monitor_db.cpp`)
- **Strictly Lazy**: Never runs at startup; executes only when the user opens the Virtual Remote or exports a diagnostic report.
- **Resilient Parser**: Handles real-world firmware anomalies observed on physical displays, including HP's `port(monitor)` typo and AOC's extended 6-hex-digit vendor tokens (`E2A006(...)`, `F8E111(...)`) inside `vcp(...)`.
- **Verification**: Every standard MCCS 2.2A feature advertised in the capabilities string is verified by reading its live hardware value (`GetVCPFeatureAndVCPFeatureReply`) before displaying controls. Features are explicitly classified as `Writable`, `ReadOnly`, `Unverified`, or `Unsupported`. Unsupported controls are hidden — never faked.
- **Safety**: Extended vendor tokens (`>= 0xE0` or >2 hex digits) are safely logged and never probed or written. Input switching (`0x60`), hardware power-off (`0xD6`), and factory reset (`0x04`) require explicit confirmation and automatically capture a restorable VCP snapshot beforehand.
- **Caching**: Verified capability maps are stored in `BrightnessMini.caps.ini` keyed by `(monitorId, edidHash)` so subsequent Control Center openings only refresh live current values.

### 3. Safe Windows Display API Control (`src/monitor/windows_display_control.cpp`)
- Uses documented `EnumDisplaySettingsExW`, `ChangeDisplaySettingsExW`, `GetDpiForMonitor` (`shcore.dll`), and `DISPLAYCONFIG_DEVICE_INFO_GET/SET_ADVANCED_COLOR_INFO/STATE`.
- Resolution, refresh rate, and orientation changes are pre-validated with `CDS_TEST`, applied temporarily without `CDS_UPDATEREGISTRY`, and guarded by a **15-second modal confirmation countdown** with automatic rollback.
- Windows DPI scaling is read via documented `GetDpiForMonitor` and changed via Windows' official `ms-settings:display` URI (no undocumented DisplayConfig structs).

### 4. Event-Driven Power Manager (`src/power/power_manager.cpp`)
- Runs entirely on one-shot Win32 timers (`kTimerMonitorPower`, `kTimerPcPower`, `kTimerInactivity`) inside the main message loop — **zero additional threads and zero 1-second background polling**.
- Supports simultaneous independent timers for Monitors (all off via `SC_MONITORPOWER`, single off via `VCP 0xD6`) and PC actions (`Shutdown`, `Restart`, `Sleep`, `Hibernate`, `Lock`).
- Adaptive inactivity monitor-off computes `remaining = threshold - GetLastInputInfo_idle` and arms a single exact one-shot timer for `remaining`.
- Pre-shutdown/restart warning dialog gives a cancellable countdown (with `+10 min` defer) and never passes `EWX_FORCE` by default.
- Sleep/resume handler safely cancels expired one-shot PC power timers on wake to prevent accidental shutdowns.

### 5. Eco Mode (Ultra Low Resource Mode)
- Disables Acrylic backdrop composition, smooth fade timer animations, and automatic popup-open hardware sync, while keeping full tray control, hotkeys, and scheduled power timers active at minimum working set.
