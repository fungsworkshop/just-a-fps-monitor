cmake_minimum_required(VERSION 3.16)
project(just-a-fps-monitor VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(WIN32)
    add_executable(just-a-fps-monitor WIN32
        src/main.cpp
        src/config.cpp
        src/metrics.cpp
        src/win_util.cpp
        src/hwinfo_shm.cpp
        src/fps_monitor.cpp
        src/sys_monitor.cpp
        src/gpu_monitor.cpp
        src/ui/overlay.cpp
        src/ui/tray.cpp
        src/ui/options.cpp
        src/ui/app.cpp
        resources/app.rc
    )

    target_compile_definitions(just-a-fps-monitor PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)

    if(MSVC)
        set_property(TARGET just-a-fps-monitor PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
        target_compile_definitions(just-a-fps-monitor PRIVATE _CRT_SECURE_NO_WARNINGS _HAS_EXCEPTIONS=0)
        target_compile_options(just-a-fps-monitor PRIVATE /W4 /O1 /GL /utf-8 /EHs-c- /GR- /Zc:threadSafeInit-)
        target_link_options(just-a-fps-monitor PRIVATE /LTCG /OPT:REF /OPT:ICF /MANIFEST:NO)
    else()
        target_compile_options(just-a-fps-monitor PRIVATE -Wall -Wextra -Os -fno-exceptions -fno-rtti -fno-threadsafe-statics -fno-ident -fmerge-all-constants -ffunction-sections -fdata-sections -municode)
        target_link_options(just-a-fps-monitor PRIVATE -municode -mwindows -s -Wl,--gc-sections -static-libgcc)
    endif()

    target_link_libraries(just-a-fps-monitor PRIVATE
        user32 gdi32 shell32 comctl32 advapi32
    )
endif()

add_executable(unit_tests
    tests/unit_tests.cpp
    src/config.cpp
    src/metrics.cpp
    src/fps_monitor.cpp
    $<$<BOOL:${WIN32}>:src/win_util.cpp>
)
if(WIN32)
    target_compile_definitions(unit_tests PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX _WIN32_WINNT=0x0A00)
    target_link_libraries(unit_tests PRIVATE user32 advapi32 shell32)
endif()
if(MSVC)
    target_compile_definitions(unit_tests PRIVATE _CRT_SECURE_NO_WARNINGS _HAS_EXCEPTIONS=0)
    target_compile_options(unit_tests PRIVATE /W4 /utf-8 /EHs-c- /GR- /UNDEBUG)
else()
    target_compile_options(unit_tests PRIVATE -Wall -Wextra -Werror -fno-exceptions -fno-rtti -UNDEBUG)
endif()
