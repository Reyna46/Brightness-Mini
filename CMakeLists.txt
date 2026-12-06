cmake_minimum_required(VERSION 3.20)
project(BrightnessMini VERSION 2.0.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(BM_BUILD_TESTS "Build Brightness Mini unit tests" ON)
option(BM_BUILD_INSTALLER "Build lightweight native Win32 installer" ON)

function(bm_apply_target_flags target)
    target_compile_definitions(${target} PRIVATE
        UNICODE
        _UNICODE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        WINVER=0x0A00
        _WIN32_WINNT=0x0A00
        NTDDI_VERSION=0x0A000008
    )

    if(MSVC)
        target_compile_options(${target} PRIVATE
            /W4 /permissive- /EHsc- /GR- /utf-8
            $<$<CONFIG:Release>:/O1 /Os /GL /Gw /Gy /DNDEBUG>
        )
        target_link_options(${target} PRIVATE
            $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF /INCREMENTAL:NO>
        )
    else()
        target_compile_options(${target} PRIVATE
            -Wall -Wextra -Wpedantic
            -fno-exceptions -fno-rtti
            -ffunction-sections -fdata-sections
            $<$<CONFIG:Release>:-Os -DNDEBUG>
        )
        target_link_options(${target} PRIVATE
            -static-libgcc
            -static-libstdc++
            -Wl,--gc-sections
            $<$<CONFIG:Release>:-s>
        )
    endif()
endfunction()

# Core logic library (config, profiles, capability cache, startup, single-instance, hotkeys, theme)
add_library(bm_core STATIC
    src/core/config.cpp
    src/core/startup.cpp
    src/core/single_instance.cpp
    src/ui/hotkeys.cpp
    src/ui/theme.cpp
)
target_include_directories(bm_core PUBLIC
    $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/resources>
)
bm_apply_target_flags(bm_core)
target_link_libraries(bm_core PUBLIC user32 advapi32 gdi32 dwmapi shcore uxtheme)

# Monitor detection, EDID, MCCS capability discovery, Dxva2, WMI, Windows Display APIs, and async worker
add_library(bm_monitor STATIC
    src/monitor/display_enum.cpp
    src/monitor/edid_parser.cpp
    src/monitor/mccs_capabilities.cpp
    src/monitor/monitor_db.cpp
    src/monitor/dxva_backend.cpp
    src/monitor/wmi_backend.cpp
    src/monitor/windows_display_control.cpp
    src/monitor/color_temp_engine.cpp
    src/monitor/overlay_dimmer.cpp
    src/monitor/monitor_worker.cpp
)
target_include_directories(bm_monitor PUBLIC
    $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/resources>
)
bm_apply_target_flags(bm_monitor)
target_link_libraries(bm_monitor PUBLIC
    bm_core
    dxva2
    ole32
    oleaut32
    wbemuuid
    user32
    gdi32
    shell32
    shcore
)

# Main Windows GUI executable
add_executable(BrightnessMini WIN32
    src/main.cpp
    src/power/power_manager.cpp
    src/ui/tray_icon.cpp
    src/ui/popup_window.cpp
    src/ui/control_center_window.cpp
    src/ui/app_controller.cpp
    resources/app.rc
)
target_include_directories(BrightnessMini PRIVATE
    $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/src>
    $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/resources>
)
bm_apply_target_flags(BrightnessMini)
if(NOT MSVC)
    target_link_options(BrightnessMini PRIVATE -municode)
endif()
target_link_libraries(BrightnessMini PRIVATE
    bm_core
    bm_monitor
    user32
    gdi32
    shell32
    comctl32
    comdlg32
    dwmapi
    uxtheme
    shcore
    advapi32
    ole32
    oleaut32
    dxva2
    wbemuuid
    powrprof
)

set(BM_DIST_EXE "${CMAKE_SOURCE_DIR}/dist/BrightnessMini.exe")
add_custom_command(
    OUTPUT "${BM_DIST_EXE}"
    COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_SOURCE_DIR}/dist"
    COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:BrightnessMini>" "${BM_DIST_EXE}"
    DEPENDS BrightnessMini
    COMMENT "Copying portable BrightnessMini.exe to dist/"
)
add_custom_target(BrightnessMiniDist ALL DEPENDS "${BM_DIST_EXE}")

if(BM_BUILD_TESTS)
    enable_testing()
    add_executable(BrightnessMiniTests
        tests/unit_tests.cpp
    )
    target_include_directories(BrightnessMiniTests PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/resources>
    )
    bm_apply_target_flags(BrightnessMiniTests)
    target_link_libraries(BrightnessMiniTests PRIVATE
        bm_core
        bm_monitor
        user32
        gdi32
        advapi32
        ole32
        oleaut32
        dxva2
        wbemuuid
        shell32
        shcore
    )
    add_test(NAME BrightnessMiniUnitTests COMMAND BrightnessMiniTests)
endif()

if(BM_BUILD_INSTALLER)
    set_source_files_properties(installer/setup.rc PROPERTIES OBJECT_DEPENDS "${BM_DIST_EXE}")
    add_executable(BrightnessMiniSetup WIN32
        installer/setup_main.cpp
        installer/setup.rc
    )
    add_dependencies(BrightnessMiniSetup BrightnessMiniDist)
    target_include_directories(BrightnessMiniSetup PRIVATE
        $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/src>
        $<$<COMPILE_LANGUAGE:CXX>:${CMAKE_CURRENT_SOURCE_DIR}/resources>
    )
    bm_apply_target_flags(BrightnessMiniSetup)
    if(NOT MSVC)
        target_link_options(BrightnessMiniSetup PRIVATE -municode)
    endif()
    target_link_libraries(BrightnessMiniSetup PRIVATE
        user32
        gdi32
        shell32
        ole32
        advapi32
        comctl32
        dwmapi
        uuid
    )
    add_custom_command(TARGET BrightnessMiniSetup POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "${CMAKE_SOURCE_DIR}/dist"
        COMMAND ${CMAKE_COMMAND} -E copy "$<TARGET_FILE:BrightnessMiniSetup>" "${CMAKE_SOURCE_DIR}/dist/BrightnessMiniSetup.exe"
    )
endif()
