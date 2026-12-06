# Brightness Mini — Hardware Compatibility Report (v2.0)

## Verified Test Hardware

| Component | Details |
|---|---|
| Operating System | Microsoft Windows 11 Pro (`10.0.26300`, x64) |
| Graphics Adapter | NVIDIA GeForce GTX 1080 (Driver `32.0.15.8278`) |
| Monitor 0 (Primary) | **AOC `Q27G42ZE`** (`AOCB458`, Serial `[REDACTED]`, Week 14 / 2026, DisplayPort, `2560×1440 @ 240 Hz`, 208 modes, HDR Supported, DPI `100%`) |
| Monitor 1 (Secondary) | **HP Compaq `LA2205wg`** (`HWP2848`, Serial `[REDACTED]`, Week 27 / 2011, DVI, `1680×1050 @ 59 Hz`, 18 modes, HDR Unsupported, DPI `100%`) |
| Internal Laptop Panel (WMI) | Not present on desktop test host (WMI query gracefully returned 0 instances; lazy WMI skipped at startup) |

---

## Live EDID + MCCS/VCP Capability Discovery Verification (Read-Only)

Measured directly via `BrightnessMiniTests.exe` (`DiscoverMonitorCapabilities` + `QueryWindowsDisplaySettings`):

| Monitor | EDID Mfg / Serial / Date | MCCS / Firmware | Verified Writable VCPs | Read-Only VCPs | Unverified | Skipped Vendor Tokens | HDR |
|---|---|---|---:|---:|---:|---:|---|
| **AOC `Q27G42ZE`** | `AOC` / `[REDACTED]` / W14 2026 | `2.2` / `N/A` | **18** (`04, 05, 08, 10, 12, 14, 16, 18, 1A, 60, 62, 86, 87, 8D, CA, CC, D6, DC`) | **1** (`DF`) | 0 | **17** (`E2A006`, `F8E111`, …) | **Supported (Off)** |
| **HP `LA2205wg`** | `HWP` / `[REDACTED]` / W27 2011 | `2.2` / `3.20 (0x0314)` | **16** (`04, 05, 08, 10, 12, 14, 16, 18, 1A, 60, 6C, 6E, 70, CA, CC, D6`) | **2** (`C9`, `DF`) | 0 | **6** (`FA..FF`) | **Unsupported** (auto-disabled) |

### Key Real-World Hardware Compatibility Findings

1. **Zero-Valued Physical Monitor Handles (`HANDLE(0)`)**:
   - `dxva2.dll` issues 0-based indices cast to `HANDLE`; the primary monitor handle is literally `HANDLE(0)`. All Dxva2 code paths check `INVALID_HANDLE_VALUE` rather than `nullptr`.
2. **Firmware Typos & Extended Vendor Tokens**:
   - `HP LA2205wg` transmits `port(monitor)` instead of `prot(monitor)` in its MCCS capabilities string.
   - `AOC Q27G42ZE` embeds 6-hex-digit vendor tokens (`E2A006(00 01 02 03)`, `F8E111(...)`) directly inside `vcp(...)` and reports `max=3` on `VCP 0x60` despite `cur=0x0F`.
   - The recursive-descent MCCS parser handles both anomalies safely, records and skips vendor tokens without blindly writing to them, and populates discrete NC controls strictly from parsed capability value lists.
3. **Dynamic Remote Adaptation**:
   - On `Q27G42ZE`, the Virtual Remote automatically exposes Speaker Volume (`0x62`), Audio Mute (`0x8D`), Sharpness (`0x87`), Display Scaling (`0x86`), and AOC Picture/Gaming Modes (`0xDC`), plus DisplayPort/HDMI 1/HDMI 2 (`0x60`) and HDR toggle.
   - On `LA2205wg`, unsupported Audio, Sharpness, Gaming Mode, and HDR controls are automatically hidden/disabled, while RGB Black Levels/Offsets (`0x6C`, `0x6E`, `0x70`) and VGA/DVI/DP inputs (`0x60`) are automatically exposed.

---

## Feature & Protocol Compatibility Matrix

| Feature / Protocol | Mechanism | Verified Status | Notes |
|---|---|---|---|
| External Brightness, Contrast, Sharpness, RGB Gain/Offset, Color Temp, Volume, Mute, Input, Power, OSD, Modes | Dxva2 High-Level + MCCS 2.2A Low-Level VCP | **Live hardware verified** on AOC & HP | Per-monitor capability discovery + local cache (`BrightnessMini.caps.ini`) |
| Monitor Identification (Model, Serial, Mfg Date, Native Timing) | Read-only EDID Registry + `QueryDisplayConfig` | **Live hardware verified** on AOC & HP | Zero admin required |
| Resolution, Refresh Rate, Orientation, Primary Display | `EnumDisplaySettingsExW` / `ChangeDisplaySettingsExW` | **Live mode enumeration verified** (208 + 18 modes) | Pre-tested with `CDS_TEST` + 15-second auto-rollback confirmation |
| HDR Toggle | Documented `DISPLAYCONFIG_DEVICE_INFO_GET/SET_ADVANCED_COLOR_INFO/STATE` | **Live detection verified** (`AOC`: Supported, `HP`: Unsupported) | Disabled cleanly when unsupported |
| Windows DPI Scaling | Documented `GetDpiForMonitor` + `ms-settings:display` | **Live readback verified** (`100%`) | Intentionally avoids undocumented private DisplayConfig structs |
| Internal Laptop Panel Brightness | Lazy WMI `ROOT\WMI` (`WmiMonitorBrightness`) | Unit-tested + graceful no-op on desktop | Requires physical laptop eDP panel for OEM backlight curve testing |
| Monitor Power-Off (All / Individual) | `SC_MONITORPOWER` + `VCP 0xD6` | `VCP 0xD6` verified on both monitors | Individual `VCP 0xD6` hardware off warns that some monitors require physical wake button |
| PC Power Actions (Shutdown, Restart, Sleep, Hibernate, Lock) | `ExitWindowsEx` (non-forced), `SetSuspendState`, `LockWorkStation` | API & hibernate probe verified | Never uses `EWX_FORCE` by default; pre-action countdown warning included |
| Future Extensibility | `ExternalControlProtocol` (`UsbHidMonitorVcp`, `HdmiCecAdapter`) + `monitor_db.cpp` | Architecture hook ready | Standard DDC/CI + MCCS prioritized first; no blind vendor probing |
