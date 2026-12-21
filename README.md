# Just a FPS monitor

An ultra-lightweight, zero-dependency native Windows real-time FPS & hardware telemetry monitor written in **C++20** (pure Win32 API + GDI + Common Controls v6) for minimal RAM, CPU, and binary footprint while gaming.

## Download

- **[Download `just-a-fps-monitor.exe` — v0.1.0 (Windows x64)](https://github.com/fungsworkshop/just-a-fps-monitor/raw/main/dist/just-a-fps-monitor.exe)** — standalone statically-linked native Windows executable (no external DLLs or runtime required; [view file in repo](dist/just-a-fps-monitor.exe)).

## Features

- **Real-Time Game FPS**:
  - Windows ETW (`Microsoft-Windows-DXGI`, `Microsoft-Windows-D3D9`, `Microsoft-Windows-DxgKrnl`) Present event tracing using raw kernel QPC timestamps (`PROCESS_TRACE_MODE_RAW_TIMESTAMP`, `ClientContext = 1`), `DXGI_PRESENT_TEST` filtering, and per-swapchain tracking. 100% read-only and anti-cheat safe (no DLL injection or API hooking).
  - **One-Time Permission**: Runs as a standard user (`asInvoker`) with zero forced UAC prompts. If Windows blocks ETW, the overlay shows `-- FPS` and Options/Tray offer a one-click **Enable Game FPS** setup that adds your account to Windows' built-in `Performance Log Users` group so no future Admin prompts are needed.
- **CPU %, CPU Temp (°C), System RAM (GB / GB)**:
  - `GetSystemTimes` + `GlobalMemoryStatusEx` + zero-driver temperature chain (HWiNFO64 Shared Memory `Global\HWiNFO_SENS_SM2` -> lazy PDH Thermal Zones -> native COM WMI).
- **GPU %, GPU VRAM (GB / GB), GPU Temp (°C)**:
  - Dynamically loaded NVIDIA NVML (`nvml.dll`), AMD ADL (`atiadlxx.dll` PMLog + OverdriveN), and universal DXGI + zero-allocation PDH WDDM 2.0+ fallback.
  - Ready for 2-digit VRAM cards (e.g. `14 / 32 GB`) and `≥100 GB` system RAM (`24 / 128 GB`) with steady column alignment.
- **Always-on-Top Click-Through HUD Overlay**:
  - Per-pixel alpha (`UpdateLayeredWindow`) with cached rounded-rect SDF backdrop, zero-alloc `HudKey` dirty-check, `GetTextMetricsW` baseline-aligned labels & numbers, 2x hero FPS readout, and automatic surface release when hidden.
  - Independent **Zoom (`1.0x–4.0x`, `0.1x` step)** and **BG Opacity (`0%–100%`, `5%` step)** with sliders, `-`/`+` buttons, and editable textboxes.
  - **Position**: Unlock drag-to-move, Anchor presets, and Pos X/Y (`-20`/`+20` + editable textboxes). Press **Enter** or **Tab** in any textbox to apply immediately.
  - Global hotkey **`Ctrl + Shift + O`** toggles overlay visibility at any time.
- **Lightweight Win32 Options Window & System Tray**:
  - Clean 4-card Windows 11 layout (`Monitored Metrics`, `Overlay & Appearance`, `Position`, `System & Status`) with cached GDI resources, automatic Registry persistence (`HKCU\Software\JustAFpsMonitor`), hidden-overlay polling throttle (`2000 ms`), and native Win32 `SRWLOCK` / `CONDITION_VARIABLE` worker thread (`256 KB` stack).

## Building

### On Windows (One-Click)
```bat
build.bat
```
Works with either **MinGW-w64 (`g++`)** or **Visual Studio MSVC (`cl.exe`)**, or via CMake:
```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

### Cross-Compiling on Linux (MinGW-w64)
```bash
make test     # Run C++20 unit tests on host
make windows  # Cross-compile static Windows x64 dist/just-a-fps-monitor.exe
```

## Command-Line Flags
- `--minimized` / `-m`: Start minimized directly to the system tray.

## Uninstallation
Just a FPS monitor is a portable single-file executable and does not install system services or drivers. To uninstall:
1. Exit the application from the system tray and delete `just-a-fps-monitor.exe`.
2. *(Optional)* Delete the saved settings registry key `HKCU\Software\JustAFpsMonitor` (and remove any startup entry if you enabled **Start with Windows**).

## Code signing policy
Free code signing provided by [SignPath.io](https://signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).

- **Committers and reviewers**: [@fungsworkshop](https://github.com/fungsworkshop)
- **Approvers**: [@fungsworkshop](https://github.com/fungsworkshop)

**Privacy policy**: This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it. All hardware telemetry is read locally on your machine.

## License
Licensed under the [MIT License](LICENSE).
