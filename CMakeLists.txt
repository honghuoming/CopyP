cmake_minimum_required(VERSION 3.20)
project(CopyP LANGUAGES CXX)

if(NOT WIN32)
    message(FATAL_ERROR "CopyP is a Windows-only application.")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE Release CACHE STRING "" FORCE)
endif()

# Static CRT keeps the binary self-contained and small.
if(MSVC)
    add_compile_options(/W4 /permissive- /utf-8 /Zc:__cplusplus)
    add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    add_link_options($<$<CONFIG:Release>:/OPT:REF> $<$<CONFIG:Release>:/OPT:ICF>)
else()
    add_compile_options(-Wall -Wextra -Wpedantic -municode)
    add_compile_definitions(UNICODE _UNICODE NOMINMAX WIN32_LEAN_AND_MEAN)
    add_link_options(-municode -static -static-libgcc -static-libstdc++)
endif()

set(COPYP_SOURCES
    src/main.cpp
    src/App.cpp
    src/core/HistoryStore.cpp
    src/core/Settings.cpp
    src/core/TagStore.cpp
    src/platform/ClipboardMonitor.cpp
    src/platform/HotkeyManager.cpp
    src/platform/Paster.cpp
    src/ui/MainWindow.cpp
    src/ui/SettingsWindow.cpp
    src/util/Utf.cpp
    src/util/Time.cpp
)

set(COPYP_HEADERS
    src/App.h
    src/core/ClipItem.h
    src/core/HistoryStore.h
    src/core/Settings.h
    src/core/TagStore.h
    src/platform/ClipboardMonitor.h
    src/platform/HotkeyManager.h
    src/platform/Paster.h
    src/ui/MainWindow.h
    src/ui/SettingsWindow.h
    src/ui/Theme.h
    src/util/Utf.h
    src/util/Time.h
)

add_executable(CopyP WIN32
    ${COPYP_SOURCES}
    ${COPYP_HEADERS}
    res/app.rc
)

target_include_directories(CopyP PRIVATE src)

# Win32 libs we touch.
target_link_libraries(CopyP PRIVATE
    user32 gdi32 shell32 ole32 uuid comctl32 comdlg32 advapi32 shlwapi
)

set_target_properties(CopyP PROPERTIES
    OUTPUT_NAME "CopyP"
)
