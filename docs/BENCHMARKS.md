# Brightness Mini v2.0 — Performance Benchmark Report

All metrics below were measured directly on the Release x64 build of `BrightnessMini.exe` (v2.0 Monitor Control Center with MCCS Capability Engine, Dynamic Virtual Remote, Windows Display Control, Profiles, Eco Mode, and Independent Monitor/PC Power Manager).

## Test Environment

| Property | Value |
|---|---|
| OS | Microsoft Windows 11 Pro (`10.0.26300`, x64) |
| GPU / Driver | NVIDIA GeForce GTX 1080 (`32.0.15.8278`) |
| Connected Displays | 2 physical DDC/CI monitors (`AOC Q27G42ZE` 2560×1440@240Hz + `HP LA2205wg` 1680×1050@59Hz) |
| Compiler / Flags | LLVM-MinGW UCRT `clang++ 23.1.4` (`-std=c++20 -Os -fno-exceptions -fno-rtti -Wl,--gc-sections -s`) |

---

## 1. Binary Sizes & Dependencies

| Artifact | Measured Size | Target | Result |
|---|---:|---|---|
| `dist/BrightnessMini.exe` (Portable) | **480,256 bytes (469.00 KB / 0.458 MB)** | Small (< 3 MB) | **6.5× under budget** |
| `dist/BrightnessMiniSetup.exe` (Per-User Installer) | **716,800 bytes (700.00 KB / 0.684 MB)** | Lightweight | Self-contained + uninstaller |
| `BrightnessMini.caps.ini` (Local Capability Cache) | **1,452 bytes** | Minimal disk | Created lazily on first Remote open |

PE Imports verified via `objdump -p`: strictly built-in Windows system DLLs (`USER32`, `GDI32`, `SHELL32`, `COMCTL32`, `comdlg32`, `UxTheme`, `ADVAPI32`, `POWRPROF`, `KERNEL32`, `dwmapi`, `SHCORE`, `ole32`, `OLEAUT32`, `dxva2`, and Windows 10/11 system UCRT). Zero third-party DLLs.

---

## 2. Startup Time (5 Consecutive Trials)

Measured from `Start-Process` until `BrightnessMini_HostWnd` is created and ready:

| Trial | Elapsed Time |
|---|---:|
| Trial 1 (cold after link) | 85.93 ms |
| Trial 2 (warm) | 30.05 ms |
| Trial 3 (warm) | 30.46 ms |
| Trial 4 (warm) | 30.94 ms |
| Trial 5 (warm) | 31.56 ms |
| **Min / Median / Max** | **30.05 ms / 30.94 ms / 85.93 ms** |

---

## 3. Lifecycle Memory, Handle, GDI & USER Object Profile (2 Monitors)

### Tray Popup Lifecycle & Extended 20-Second Idle Soak

| Phase | Working Set | Private Bytes | Threads | OS Handles | GDI | USER | Disk Read / Write |
|---|---:|---:|---:|---:|---:|---:|---|
| Post-launch idle (1.0 s) | **0.19 MB** | **1.84 MB** | 7 | 140 | 7 | 7 | 0 B / 0 B |
| Post handle-release idle (4.0 s) | **0.19 MB** | **1.84 MB** | 7 | 140 | 7 | 7 | 0 B / 0 B |
| Tray popup open (Acrylic) | 22.83 MB | 5.29 MB | 12 | 370 | 49 | 52 | 60 B / 0 B |
| After popup closed | **0.82 MB** | **4.82 MB** | 12 | 370 | 42 | 48 | 60 B / 0 B |
| After 5 repeated popup cycles | **1.96 MB** | **4.82 MB** | 12 | 370 | 42 | 48 | 60 B / 0 B |
| After 20-second idle soak | **2.32 MB** | **4.82 MB** | 12 | 370 | 42 | 48 | **0 B / 0 B delta** |

### Extended 20-Second Idle CPU, GPU & Disk Soak

| Resource | Measured Value (20.01 s soak) | Target | Status |
|---|---:|---|---|
| Idle CPU Delta | **0.0156 s (`0.0781%` of 1 core)** | ~0% | **Met** |
| Idle GPU Utilization (`\GPU Engine(pid_*)\Utilization Percentage`) | **`0.0000%`** | ~0% | **Met** |
| Idle Disk Activity (`GetProcessIoCounters` delta) | **0 bytes read / 0 bytes written** | ~0 | **Met** |
| Idle Working Set | **2.32 MB** | 3–8 MB | **Met (under target)** |

---

## 4. Repeated Control Center Open/Close Leak Test (5 Full Cycles)

Each cycle opened the tray popup, clicked **Control Center**, ran MCCS capability discovery / dynamic VCP widget generation (18 live VCP sliders/combos on `Q27G42ZE`), and closed the window via `WM_CLOSE`:

| Phase | Working Set | Private Bytes | Threads | OS Handles | GDI | USER |
|---|---:|---:|---:|---:|---:|---:|
| Before Control Center | **0.19 MB** | **1.80 MB** | 7 | 140 | 7 | 7 |
| Control Center open (Cycle 1, live probe) | 8.46 MB | 5.07 MB | 12 | 376 | 58 | 63 |
| Control Center closed (Cycle 1) | **2.23 MB** | **5.07 MB** | 12 | 376 | 54 | 50 |
| Control Center open (Cycle 5, cached) | 5.41 MB | 5.09 MB | 12 | 376 | 67 | 109 |
| Control Center closed (Cycle 5) | **0.19 MB** | **5.09 MB** | 12 | 376 | 54 | 50 |

**Zero-Leak Confirmation**: Between Cycle 1 Closed and Cycle 5 Closed, OS Handles (`376 → 376`), GDI Objects (`54 → 54`), USER Objects (`50 → 50`), and Threads (`12 → 12`) were identically flat, and Private Bytes stayed flat (`5.07 MB → 5.09 MB`).

---

## 5. Eco Mode (Ultra Low Resource Mode)

| Phase | Working Set | Private Bytes | Threads | OS Handles | GDI | USER |
|---|---:|---:|---:|---:|---:|---:|
| Eco Mode post-launch (1.0 s) | **0.19 MB** | **1.82 MB** | 7 | 138 | 7 | 6 |
| Eco Mode popup open (solid, no Acrylic) | 22.48 MB | 5.23 MB | 12 | 371 | 42 | 51 |
| Eco Mode after popup closed | **2.84 MB** | **4.82 MB** | 12 | 371 | 42 | 48 |
| Eco Mode 5-second idle CPU delta | **`0.0000 s (0.0000%)`** | — | — | — | — | — |

---

## 6. Multi-Monitor Scaling Notes

- **Tested live hardware configuration**: **2 physical monitors** (`AOC Q27G42ZE` + `HP LA2205wg`).
- **Expected delta for 1 vs. 3 monitors** *(architectural estimate — single- and triple-monitor physical setups were not attached to this test host)*:
  - Each additional monitor adds ~1 KB of `MonitorInfo` + ~1.5 KB of cached `MonitorCapabilitySet` in RAM and ~120 KB of temporary offscreen DIB memory **only while the tray popup is visible** (freed immediately on hide). Idle memory and idle CPU remain unchanged across 1, 2, or 3 monitors because physical monitor handles are released after 2.5 seconds of inactivity.

---

## 7. Automated Test Suite

- `BrightnessMiniTests.exe` (`ctest`): **95 / 95 passed** (EDID parser, MCCS capabilities parser on real AOC/HP/malformed strings, brightness limits & normalization, multi-VCP coalescer, profiles/INI round-trip, clock & inactivity scheduling math, single-instance mutex, and read-only live hardware probe).
