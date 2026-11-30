cmake_minimum_required(VERSION 3.20)
project(Orbit VERSION 0.2.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_executable(Orbit WIN32
    src/main.cpp
    src/Config.cpp
    src/Theme.cpp
    src/Prompt.cpp
    src/Acrylic.cpp
    src/AppLibrary.cpp
    src/HotCorner.cpp
    src/SessionAware.cpp
    src/SearchEngine.cpp
    src/WindowsSearch.cpp
    src/DesktopLabel.cpp
    src/SpotlightWindow.cpp
    src/IconCache.cpp
    src/OverlayWindow.cpp
    src/PopupMenu.cpp
    src/BrandAssets.cpp
    src/ShellIntegration.cpp
    resources/Orbit.rc
)

target_include_directories(Orbit PRIVATE src)

target_compile_definitions(Orbit PRIVATE
    UNICODE
    _UNICODE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
)

if(MSVC)
    target_compile_options(Orbit PRIVATE /utf-8 /W4 /permissive- /EHsc)
endif()

target_link_libraries(Orbit PRIVATE
    d2d1
    dwrite
    windowscodecs
    dwmapi
    shell32
    ole32
    oleaut32
    uuid
    comctl32
    comdlg32
    shlwapi
    gdi32
    user32
    advapi32
    uxtheme
)

add_custom_command(TARGET Orbit POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/config.default.ini"
        "$<TARGET_FILE_DIR:Orbit>/config.default.ini"
    COMMAND ${CMAKE_COMMAND} -E make_directory
        "$<TARGET_FILE_DIR:Orbit>/assets"
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${CMAKE_SOURCE_DIR}/assets/orbit-icon.png"
        "$<TARGET_FILE_DIR:Orbit>/assets/orbit-icon.png"
)
