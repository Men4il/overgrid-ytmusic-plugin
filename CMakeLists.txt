cmake_minimum_required(VERSION 3.24)
project(ytmusic_plugin LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Statically link MSVC runtime (/MT) so the plugin DLL is 100% self-contained
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

file(TO_CMAKE_PATH "$ENV{USERPROFILE}/.nuget/packages/microsoft.web.webview2/1.0.3179.45/build/native" _DEFAULT_WEBVIEW2_NUGET_DIR)
set(WEBVIEW2_NUGET_DIR "${_DEFAULT_WEBVIEW2_NUGET_DIR}"
    CACHE PATH "Path to Microsoft.Web.WebView2 native directory")
set(OVERGRID_SDK_DIR "${CMAKE_CURRENT_SOURCE_DIR}/sdk"
    CACHE PATH "Path to Overgrid SDK directory")

add_library(ytmusic_plugin SHARED
    src/plugin_main.cpp
    src/settings.cpp
    src/artwork_cache.cpp
    src/browser_scanner.cpp
    src/ytm_engine.cpp
    src/widgets_ui.cpp
)

target_include_directories(ytmusic_plugin PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/src"
    "${OVERGRID_SDK_DIR}"
    "${WEBVIEW2_NUGET_DIR}/include"
)

target_compile_definitions(ytmusic_plugin PRIVATE
    UNICODE
    _UNICODE
    NOMINMAX
    WIN32_LEAN_AND_MEAN
    _CRT_SECURE_NO_WARNINGS
)

target_compile_options(ytmusic_plugin PRIVATE
    /utf-8
    /W3
    /EHsc
    /O2
)

target_link_libraries(ytmusic_plugin PRIVATE
    "${WEBVIEW2_NUGET_DIR}/x64/WebView2LoaderStatic.lib"
    user32
    gdi32
    gdiplus
    ole32
    oleaut32
    shell32
    shlwapi
    advapi32
    comctl32
    dwmapi
    uxtheme
    winhttp
    windowscodecs
    version
    uuid
)
