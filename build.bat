@echo off
setlocal EnableExtensions

cd /d "%~dp0"

echo ============================================================================
echo  Just a FPS monitor (C++20 / Native Win32) - Windows Build Script
echo ============================================================================
echo.

if not exist build mkdir build
if not exist dist mkdir dist

REM 1. Prefer MinGW-w64 g++ + gcc if on PATH
where g++ >nul 2>&1
if not errorlevel 1 (
    echo [INFO] Found g++ on PATH. Building with MinGW-w64 ^(zero libstdc++^)...
    if not exist build\ui mkdir build\ui
    windres -I resources -I src -i resources\app.rc -o build\app_rc.o -O coff
    if errorlevel 1 goto :fail
    for %%F in (main config metrics win_util hwinfo_shm fps_monitor sys_monitor gpu_monitor) do (
        g++ -std=c++20 -Os -Wall -Wextra -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-ident -fmerge-all-constants -ffunction-sections -fdata-sections ^
            -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0A00 ^
            -c src\%%F.cpp -o build\%%F.o
        if errorlevel 1 goto :fail
    )
    for %%F in (overlay tray options app) do (
        g++ -std=c++20 -Os -Wall -Wextra -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-ident -fmerge-all-constants -ffunction-sections -fdata-sections ^
            -DUNICODE -D_UNICODE -DWIN32_LEAN_AND_MEAN -DNOMINMAX -D_WIN32_WINNT=0x0A00 ^
            -c src\ui\%%F.cpp -o build\ui\%%F.o
        if errorlevel 1 goto :fail
    )
    gcc build\main.o build\config.o build\metrics.o build\win_util.o build\hwinfo_shm.o ^
        build\fps_monitor.o build\sys_monitor.o build\gpu_monitor.o ^
        build\ui\overlay.o build\ui\tray.o build\ui\options.o build\ui\app.o ^
        build\app_rc.o -municode -mwindows -s -Wl,--gc-sections -static-libgcc ^
        -luser32 -lgdi32 -lshell32 -lcomctl32 -ladvapi32 ^
        -o dist\just-a-fps-monitor.exe
    if errorlevel 1 goto :fail
    goto :done
)

REM 2. Try MSVC via vswhere
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
)
if defined VSDIR (
    if exist "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" (
        echo [INFO] Loading MSVC x64 toolchain...
        call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
    )
)

where cl >nul 2>&1
if errorlevel 1 (
    echo [ERROR] No C++ compiler found ^(cl.exe or MinGW g++^).
    echo Install Visual Studio Build Tools ^(Desktop development with C++^) or MSYS2 MinGW-w64.
    goto :fail
)

echo [INFO] Compiling Win32 resources with rc.exe...
rc /nologo /I resources /I src /fo build\app.res resources\app.rc
if errorlevel 1 goto :fail

echo [INFO] Compiling Just a FPS monitor with MSVC...
cl /nologo /std:c++20 /O1 /GL /MT /EHs-c- /GR- /Zc:threadSafeInit- /W4 /utf-8 ^
   /DUNICODE /D_UNICODE /DWIN32_LEAN_AND_MEAN /DNOMINMAX /D_WIN32_WINNT=0x0A00 /D_CRT_SECURE_NO_WARNINGS /D_HAS_EXCEPTIONS=0 ^
   /Fobuild\ /Fedist\just-a-fps-monitor.exe ^
   src\main.cpp src\config.cpp src\metrics.cpp src\win_util.cpp src\hwinfo_shm.cpp ^
   src\fps_monitor.cpp src\sys_monitor.cpp src\gpu_monitor.cpp ^
   src\ui\overlay.cpp src\ui\tray.cpp src\ui\options.cpp src\ui\app.cpp ^
   build\app.res ^
   /link /SUBSYSTEM:WINDOWS /LTCG /OPT:REF /OPT:ICF /MANIFEST:NO ^
   user32.lib gdi32.lib shell32.lib comctl32.lib advapi32.lib
if errorlevel 1 goto :fail

:done
copy /Y dist\just-a-fps-monitor.exe just-a-fps-monitor.exe >nul
echo.
echo [SUCCESS] Built dist\just-a-fps-monitor.exe
exit /b 0

:fail
echo.
echo [FAILED] Build failed.
pause
exit /b 1
