# Just a FPS monitor

An ultra-lightweight, portable Windows real-time FPS & hardware monitor — **99 KB single `.exe`**, **~2–10 MB RAM**, zero installation.

## Download

- **[Download `just-a-fps-monitor.exe` — v0.9 (Windows 10/11 x64, 99 KB)](https://github.com/fungsworkshop/just-a-fps-monitor/raw/main/dist/just-a-fps-monitor.exe)** — single portable file, no installer or extra runtimes needed ([view all releases](https://github.com/fungsworkshop/just-a-fps-monitor/releases)).

### Quick Start
1. Double-click `just-a-fps-monitor.exe` — no installation required.
2. If you see **Enable Game FPS** in the status box, click it once to grant Windows' built-in frame-monitoring permission (you won't get repeated Admin popups afterward).
3. Check the stats you want to see, press **`Ctrl + Shift + O`** anytime to show or hide the overlay, or click **Minimize to Tray**.

## Features

### How Lightweight Is It?
Built natively for Windows as one tiny portable `.exe` — no Electron/Chromium browser engine, no .NET runtime, and no background installer services.

| Metric | Just a FPS monitor | Afterburner + RTSS |
|---|---|---|
| **File / Install Size** | **99 KB** single `.exe` *(205 KB Visual Studio build)* | ~50 – 100 MB installed *(two apps)* |
| **Typical RAM Usage** | **~2 – 10 MB** *(~2 MB FPS-only; scales with enabled sensors)* | ~20 – 50 MB *(combined)* |
| **Background Processes** | **1** *(runs on Efficiency cores with low RAM priority)* | **2** *(Afterburner + RTSS hook server)* |
| **Setup & Dependencies** | **None** *(100% portable, no installer or extra downloads)* | Installer + VC++ runtime + plugins |
| **Game Hooking / Drivers** | **None** *(reads Windows frame events safely, no kernel drivers)* | Installs kernel driver + injects into games |
| **When Overlay Is Hidden** | Pauses FPS tracking & frees overlay memory automatically | Keeps hook server & sensor polling running |

- **Anti-Cheat Safe Real-Time Game FPS, 1% Low & Frame Time**
  - Tracks real in-game FPS across DirectX 9/11/12 and Vulkan games using Windows' built-in frame events instead of modifying or injecting into your game, with optional **1% Low FPS** (highlights stutters) and **Frame Time (`ms`)** (shows frame smoothness).
  - Never touches game files or memory and only asks for one-time **Enable Game FPS** permission once — giving you accurate in-game FPS and stutter visibility in competitive online games with peace of mind.

- **CPU, GPU, RAM, VRAM & Temperatures at a Glance**
  - Displays CPU usage & temperature, GPU usage & temperature, GPU memory (VRAM), and System RAM across NVIDIA, AMD, and Intel graphics cards with clean, steady number alignment.
  - Only turns on the hardware sensors you actually check (unloading GPU monitoring completely if you only want FPS), runs on Windows Efficiency cores with low memory priority, and installs zero kernel drivers — so your games keep full CPU and RAM priority.

- **Clean, Click-Through Multi-Monitor Overlay**
  - Stays neatly on top of borderless and windowed-fullscreen games without ever blocking mouse clicks, with a large color-coded FPS readout, optional `1% Low` / `ms` line, adjustable **Zoom (`1.0x–4.0x`)** and **Background Opacity (`0%–100%`)**, and an instant **`Ctrl + Shift + O`** toggle.
  - Anchor the overlay to any corner on your **Primary Monitor**, a specific display, or **Follow Active Game** automatically across multiple monitors — or unlock and drag it anywhere — while only redrawing when a visible number changes so your frame rate stays untouched.

- **Tiny 99 KB Portable App & Quiet System Tray**
  - Everything lives inside one **99 KB** `.exe` with a clean Windows 11 Options window, optional **Start Minimized to Tray** and **Run at Windows Startup**, and automatic settings saving.
  - No installer, no background updaters, and zero internet traffic — drop it in any folder, set it up once in seconds, and delete the `.exe` anytime to leave nothing behind.

## Uninstallation
Just a FPS monitor is a portable single-file executable and does not install system services or drivers. To uninstall:
1. Exit the application from the system tray and delete `just-a-fps-monitor.exe`.
2. *(Optional)* Delete the saved settings registry key `HKCU\Software\JustAFpsMonitor` (and uncheck **Run at Windows Startup** first if you enabled it).

## Building from Source (For Developers)

### On Windows
```bat
build.bat
```
Works with either **MinGW-w64 (`g++`/`gcc`)** or **Visual Studio MSVC (`cl.exe`)**, or via CMake:
```powershell
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
```

### Cross-Compiling on Linux (MinGW-w64)
```bash
make test     # Run C++20 unit tests on host
make windows  # Build 99 KB Windows x64 dist/just-a-fps-monitor.exe
```

### Command-Line Flags
- `--minimized` / `-m`: Start minimized directly to the system tray.

<!--
## Code signing policy
Free code signing provided by [SignPath.io](https://signpath.io/), certificate by [SignPath Foundation](https://signpath.org/).

- **Committers and reviewers**: [@fungsworkshop](https://github.com/fungsworkshop)
- **Approvers**: [@fungsworkshop](https://github.com/fungsworkshop)

**Privacy policy**: This program will not transfer any information to other networked systems unless specifically requested by the user or the person installing or operating it. All hardware telemetry is read locally on your machine.
-->

## License
Licensed under the [MIT License](LICENSE).
