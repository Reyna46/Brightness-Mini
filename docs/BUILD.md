# Brightness Mini — Build Instructions

## Prerequisites

- **OS**: Windows 10 (1809+) or Windows 11 (x64)
- **CMake**: 3.20 or newer
- **Build generator**: Ninja (recommended) or Visual Studio MSBuild
- **C++20 Compiler** (any of the following):
  - **LLVM-MinGW (UCRT, Clang)** — recommended for smallest zero-dependency portable EXE (`clang++` + `llvm-windres`)
  - **MSVC (Visual Studio 2022 / Build Tools with C++ Desktop Workload)**
  - **WinLibs MinGW-w64 (UCRT)**

All required Windows SDK headers and import libraries (`dxva2`, `dwmapi`, `wbemuuid`, `uxtheme`, `shcore`, `comctl32`, `powrprof`, `ole32`, `oleaut32`, `shell32`, `user32`, `gdi32`, `advapi32`) are included with both LLVM-MinGW and the Windows 10/11 SDK.

---

## 1. Release Build with LLVM-MinGW (Clang + Ninja)

```powershell
cmake -S . -B build-clang -G Ninja `
  -DCMAKE_BUILD_TYPE=Release `
  -DCMAKE_CXX_COMPILER=clang++ `
  -DCMAKE_RC_COMPILER=llvm-windres

cmake --build build-clang
```

Outputs:
- Portable EXE: `dist\BrightnessMini.exe`
- Per-user native installer: `dist\BrightnessMiniSetup.exe`
- Unit test runner: `build-clang\BrightnessMiniTests.exe`

---

## 2. Release Build with Visual Studio (MSVC)

```powershell
cmake -S . -B build-msvc -G "Visual Studio 17 2022" -A x64
cmake --build build-msvc --config Release
```

Outputs:
- Portable EXE: `dist\BrightnessMini.exe`
- Per-user native installer: `dist\BrightnessMiniSetup.exe`
- Unit test runner: `build-msvc\Release\BrightnessMiniTests.exe`

---

## 3. Running Unit Tests & Read-Only Hardware Probe

```powershell
ctest --test-dir build-clang --output-on-failure
# Or run directly for full hardware diagnostic output:
.\build-clang\BrightnessMiniTests.exe
```

---

## 4. Build Options

| CMake Option | Default | Description |
|---|---|---|
| `BM_BUILD_TESTS` | `ON` | Build `BrightnessMiniTests.exe` and register with CTest |
| `BM_BUILD_INSTALLER` | `ON` | Build `BrightnessMiniSetup.exe` embedding `dist/BrightnessMini.exe` |

---

## 5. Optional Inno Setup Installer

If you have Inno Setup 6 (`iscc`) installed and prefer a classic wizard installer in addition to the built-in zero-dependency `BrightnessMiniSetup.exe`:

```powershell
iscc installer\BrightnessMini.iss
```
