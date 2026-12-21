# Just a FPS monitor

An ultra-lightweight, zero-dependency native Windows real-time FPS & hardware telemetry monitor written in **C++20** (pure Win32 API + GDI + Common Controls v6) — **104–208 KB single `.exe`**, **~2–10 MB RAM**.

## Download

- **[Download `just-a-fps-monitor.exe` — v0.1.0 (Windows x64)](https://github.com/fungsworkshop/just-a-fps-monitor/raw/main/dist/just-a-fps-monitor.exe)** — standalone native Windows executable (zero external DLLs or runtime installers required; [view file in repo](dist/just-a-fps-monitor.exe)).

## Features

### How Lightweight Is It?
Built natively in C++20 directly on standard Windows APIs with zero C++ STL runtime bloat — a single portable `.exe` with no Electron/Chromium UI, no .NET runtime, and no background service or installer.

| Metric | Just a FPS monitor | Afterburner + RTSS |
|---|---|---|
| **Binary / Install Size** | **104 KB** *(MinGW)* – **208 KB** *(MSVC `/MT`)*, single `.exe` | ~50 – 100 MB installed *(two apps)* |
| **Typical RAM Usage** | **~2 – 10 MB** *(~2 MB FPS-only; scales with active sensors)* | ~20 – 50 MB *(combined)* |
| **Running Processes** | **1** *(EcoQoS E-cores, low memory priority, 8 KB FPS ring)* | **2** *(Afterburner + RTSS hook server)* |
| **Dependencies & Install** | **0** external deps *(7 built-in Windows DLLs, 100% portable)* | Installer + VC++ runtime + plugins |
| **Game Hooking / Drivers** | **None** *(read-only ETW, zero kernel drivers)* | Installs kernel driver + injects DirectX/Vulkan hooks |
| **Idle / Hidden Overhead** | Auto-throttles to **2,000 ms**, pauses FPS trace, frees buffers | Keeps RTSS hook server & sensor polling running |

- **Anti-Cheat Safe Real-Time Game FPS, 1% Low & Frame Time**
  - Tracks DirectX 9/11/12 and Vulkan frame rates passively through Windows' built-in Event Tracing (`ETW`), with optional **1% Low FPS** and **Frame Time (`ms`)** readouts — all with zero DLL injection or game hooking.
  - Never touches game files, memory, or graphics hooks, and needs only a one-click **Enable Game FPS** permission once (adding your account to Windows' `Performance Log Users` group so you never get repeated Admin popups) — giving you true in-game FPS, stutter visibility (`1% Low`), and frame pacing (`ms`) with full peace of mind in competitive online games.

- **Essential Hardware Telemetry (CPU, GPU, RAM, VRAM & Temps)**
  - Displays CPU usage & temp, System RAM (`GB / GB`), GPU usage & temp, and GPU VRAM (`GB / GB`) across NVIDIA, AMD, and Intel GPUs — with steady alignment even for 2-digit VRAM cards (e.g. `14 / 32 GB`) and 100+ GB RAM PCs (`24 / 128 GB`).
  - Lazy-loads telemetry DLLs (`nvml.dll`, `dxgi.dll`, `atiadlxx.dll`, `pdh.dll`, `ole32.dll`, `oleaut32.dll`) only when their metrics are checked — unloading GPU backends when unchecked, throttling temperature polling to once per second (**1,000 ms**), opting into Windows Efficiency Mode (**EcoQoS** E-cores + low memory priority), and installing **zero** kernel drivers so games keep P-cores and RAM priority.

- **Clean, Click-Through Multi-Monitor HUD Overlay**
  - Always-on-top transparent overlay with a 2× large color-coded FPS readout, optional `1% Low` / `ms` sub-row, independent **Zoom (`1.0x–4.0x`, `0.1x` step)** and **Background Opacity (`0%–100%`, `5%` step)**, **Multi-Monitor Anchoring** (`Primary Monitor`, `Follow Active Game`, or any specific display) with corner presets or drag-to-move (`Pos X/Y`), and instant **`Ctrl + Shift + O`** toggle.
  - Redraws only when a visible number actually changes, caches its rounded backdrop and fonts, uses a 100% stack-allocated layout and 20-entry draw buffer with zero per-frame heap allocations, and frees its drawing surfaces the moment you hide it — delivering crisp, distraction-free stats that never block mouse clicks, never jitter in width, and leave your frame rate untouched.

- **Portable Single-File App & Quiet System Tray**
  - Runs directly from a single **104 KB** `.exe` with a clean Windows 11 Options window, optional **Start Minimized** and **Run at Windows Startup**, and automatic settings persistence.
  - No installer, no background updater, no internet traffic, and tray tooltip updates are throttled to every **2,500 ms** — drop it in any folder, configure it once in seconds, and delete the `.exe` anytime to leave zero clutter behind.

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
