# Brightness Mini (v2.0 — Native Windows Monitor Control Center)

An ultra-lightweight, native **C++20 / Win32** Monitor Control Center, Universal DDC/CI Virtual Remote, and Independent Monitor/PC Power Manager for Windows 10 and Windows 11.

Built with zero Electron, Chromium, WebView, .NET, Python, or Qt — delivering a **469 KB** zero-dependency portable executable, **~31 ms** startup, **0.19–2.32 MB** idle working set, **0.00% idle GPU**, **0 bytes idle disk I/O**, and near-zero idle CPU.

---

## Screenshots

<p align="center">
  <img src="docs/screenshots/tray-popup.png" width="320" alt="Brightness Mini Compact Tray Popup" />
</p>

| Profiles & Brightness Limits | Monitor & PC Power Manager |
| :---: | :---: |
| ![Profiles & Limits](docs/screenshots/control-center-profiles.png) | ![Power Manager](docs/screenshots/control-center-power.png) |

| Eco Mode, Warmth (f.lux) Auto Schedule & Global Hotkeys |
| :---: |
| <img src="docs/screenshots/control-center-settings.png" width="600" alt="App Settings, Eco Mode & Hotkeys" /> |

---

## Core Capabilities

### 1. Compact Tray Popup, Warmth (f.lux) & Fast Brightness Control
- Instant single-click tray popup (Windows 11 Acrylic translucency or solid Eco Mode) with Master + Per-Monitor sliders, **Warmth (f.lux)** color temperature slider (`6500K` daylight → `1900K` candlelight via zero-GPU hardware gamma LUT + one-click **Auto** Sunset→Sunrise schedule), **Night / Read / Work / Game / Day** presets, Startup toggle, Extra Dim toggle, and Screen Off button.
- Scroll mouse wheel directly over the system tray icon (hover-only hook; zero hooks when idle).
- External monitors via Dxva2 + VCP `0x10`, internal laptop panels via strictly lazy WMI, and safe click-through software dimming fallback with `Ctrl+Alt+Backspace` emergency recovery.

### 2. Universal Monitor Detection & Dynamic Virtual Remote (Control Center → Tab 0)
- Automatic hardware identification via EDID + Windows DisplayConfig: Manufacturer, Model, Serial Number, Hardware ID, Manufacture Date, Connection Type, Native Resolution, MCCS Version, and Firmware Version.
- Dedicated **MCCS/VCP Capability Discovery Engine** (`GetMonitorCapabilities`, `GetCapabilitiesStringLength`, `CapabilitiesRequestAndCapabilitiesReply`, `GetVCPFeatureAndVCPFeatureReply`, `SetVCPFeature`) with local caching (`BrightnessMini.caps.ini`) and verified manufacturer quirks DB.
- Dynamically builds per-monitor controls **strictly for verified writable features**: Brightness, Backlight, Contrast, Sharpness, Saturation, Hue, Gamma, RGB Gain & Offset, Color Temperature, Picture/Gaming Modes, Display Scaling, Speaker Volume, Audio Mute, Input Source (HDMI / DisplayPort / USB-C / DVI / VGA), Power Mode, OSD Language/Lock, and Factory Reset (with automatic VCP backup snapshot and confirmation warnings).
- Exports human-readable Markdown diagnostic capability reports.

### 3. Windows Display Controls with Auto-Rollback (Control Center → Tab 1)
- Resolution, Refresh Rate, and Orientation with `CDS_TEST` pre-validation and a **15-second confirmation countdown + automatic rollback**.
- Documented HDR toggle (automatically disabled when unsupported), safe Primary Display switching, and documented per-monitor Windows DPI scaling indicator with one-click `ms-settings:display` launch.

### 4. Individual Monitor Profiles, Limits & Sync (Control Center → Tab 2)
- Per-monitor rename, hide, enable/disable control, Master sync selection, and min/max brightness bounds.
- Built-in **Night / Reading / Work / Gaming / Day** presets plus custom multi-monitor profiles with local INI **Import / Export**.

### 5. Event-Driven Monitor & PC Power Manager (Control Center → Tab 3 & Tray Menu)
- **Independent simultaneous timers** for Monitors (all off via `SC_MONITORPOWER` or individual via `VCP 0xD6`) and PC (`Shutdown`, `Restart`, `Sleep`, `Hibernate`, `Lock Windows`).
- Quick presets (`5, 10, 15, 30, 60, 120, 180, 240 min`), custom `HH:MM` duration, specific clock schedules (optional daily recurring), and adaptive user-inactivity monitor off (zero 1-second polling!).
- Cancellable pre-shutdown/restart warning countdown (never force-closes apps by default) and sleep/resume safety.

### 6. Eco Mode (Ultra Low Resource Mode)
- Disables Acrylic backdrop composition, smooth fade timers, and automatic popup-open hardware sync while keeping full tray control, hotkeys, and scheduled power timers active at minimal footprint.

---

## Measured Performance (Release x64, Windows 11, 2 Monitors)

| Metric | Measured Result |
|---|---|
| Portable EXE (`dist/BrightnessMini.exe`) | **469 KB (0.458 MB)** — zero external DLLs |
| Per-User Installer (`dist/BrightnessMiniSetup.exe`) | **700 KB (0.684 MB)** — no admin required |
| Startup Time (5 trials) | **30.94 ms median** (30.05 ms min) |
| Idle Working Set (post-launch / 20s soak / post-5× Control Center) | **0.19 MB / 2.32 MB / 0.19 MB** |
| Private Bytes (post-launch / steady-state) | **1.84 MB / 4.82 MB** |
| Idle CPU (20s soak / Eco 5s soak) | **0.078% / 0.000%** |
| Idle GPU / Idle Disk I/O | **0.000% GPU / 0 bytes disk** |
| Unit Tests (`ctest`) | **95 / 95 passed** |

---

## Documentation

- [Build Instructions](docs/BUILD.md)
- [Architecture Documentation](docs/ARCHITECTURE.md)
- [Performance Benchmark Report](docs/BENCHMARKS.md)
- [Hardware Compatibility Report](docs/HARDWARE_COMPATIBILITY.md)
