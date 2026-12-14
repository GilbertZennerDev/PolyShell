cmake_minimum_required(VERSION 3.16)
project(PolyShell CXX)

# Windows: link the C++ runtime into the exe, so the downloaded polyshell.exe starts on PCs
# without the Visual C++ redistributable (the website offers the exe as a ready-made download).
if(MSVC)
    cmake_policy(SET CMP0091 NEW)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(MSVC)
    add_compile_options(/W4 /utf-8)
else()
    add_compile_options(-Wall -Wextra)
endif()

add_executable(polyshell
    src/main.cpp
    src/Translator.cpp
    src/CommandMap.cpp
    src/NativeCommands.cpp
    src/Phrases.cpp
    src/Environment.cpp
    src/ShellBackend.cpp
    src/Config.cpp
    src/NewWindow.cpp
    src/DirIndex.cpp
    src/LineEditor.cpp
    src/Theme.cpp
    src/Friendly.cpp
    src/CommandClean.cpp
    src/CommandCompiler.cpp
    src/MappingConfig.cpp
    src/SyntaxDetect.cpp
    src/ScriptRunner.cpp
    src/LangGuide.cpp
    src/TypeAhead.cpp
    src/Jobs.cpp
    src/Next.cpp
    src/Tools.cpp
    src/Workdir.cpp
    src/Explain.cpp
    src/Explainer.cpp
    src/UpdateCheck.cpp
)

# Commit baked into the exe: the startup update check compares it with the source folder.
execute_process(COMMAND git -C "${CMAKE_SOURCE_DIR}" rev-parse HEAD
                OUTPUT_VARIABLE POLYSHELL_BUILD_COMMIT OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET)
if(NOT POLYSHELL_BUILD_COMMIT)
    set(POLYSHELL_BUILD_COMMIT "unknown")
endif()

target_include_directories(polyshell PRIVATE src)
target_compile_definitions(polyshell PRIVATE POLYSHELL_SOURCE_DIR="${CMAKE_SOURCE_DIR}" POLYSHELL_BUILD_COMMIT="${POLYSHELL_BUILD_COMMIT}")

add_executable(update_test tests/update_test.cpp src/UpdateCheck.cpp src/Theme.cpp src/Config.cpp)
target_include_directories(update_test PRIVATE src)
add_test(NAME update COMMAND update_test)

if(WIN32)
    target_link_libraries(polyshell PRIVATE)
endif()

# Corpus test for the per-line syntax detection: `ctest` or run detect_test.
add_executable(detect_test tests/detect_test.cpp src/SyntaxDetect.cpp)
target_include_directories(detect_test PRIVATE src)
enable_testing()
add_test(NAME detect COMMAND detect_test)

# DirIndex scans each drive on its own thread.
find_package(Threads REQUIRED)
target_link_libraries(polyshell PRIVATE Threads::Threads)

# Table-driven translation regression test (tests/translate_cases.txt).
add_executable(translate_test tests/translate_test.cpp src/Translator.cpp src/CommandMap.cpp src/NativeCommands.cpp src/Phrases.cpp src/MappingConfig.cpp src/Config.cpp)
target_include_directories(translate_test PRIVATE src)
add_test(NAME translate COMMAND translate_test ${CMAKE_SOURCE_DIR}/tests/translate_cases.txt)

# Colour theme + friendly error messages.
add_executable(ui_test tests/ui_test.cpp src/Theme.cpp src/Friendly.cpp src/Config.cpp src/LineEditor.cpp)
target_include_directories(ui_test PRIVATE src)
add_test(NAME ui COMMAND ui_test)

# Script calls by extension (x.ps1 -> pwsh ...).
add_executable(script_test tests/script_test.cpp src/ScriptRunner.cpp)
target_include_directories(script_test PRIVATE src)
add_test(NAME script COMMAND script_test)

# Language guide: same answers must always give the same, sensible recommendation.
add_executable(guide_test tests/guide_test.cpp src/LangGuide.cpp src/Theme.cpp src/Config.cpp)
target_include_directories(guide_test PRIVATE src)
add_test(NAME guide COMMAND guide_test)

# Automatic cleaning of typed/pasted commands (smart quotes, prompts, typos).
add_executable(clean_test tests/clean_test.cpp src/CommandClean.cpp)
target_include_directories(clean_test PRIVATE src)
add_test(NAME clean COMMAND clean_test)

# "next": suggestions from the last commands (rules only, no AI).
add_executable(next_test tests/next_test.cpp src/Next.cpp)
target_include_directories(next_test PRIVATE src)
add_test(NAME next COMMAND next_test ${CMAKE_SOURCE_DIR}/tests/workload)

# Small tools: lorem, pw, compare, rmnm.
add_executable(tools_test tests/tools_test.cpp src/Tools.cpp)
target_include_directories(tools_test PRIVATE src)
add_test(NAME tools COMMAND tools_test)

# Backend shell: exit status after the sentinel.
add_executable(backend_test tests/backend_test.cpp src/ShellBackend.cpp)
target_include_directories(backend_test PRIVATE src)
add_test(NAME backend COMMAND backend_test)

# Git branch, recent folders, title text.
add_executable(workdir_test tests/workdir_test.cpp src/Workdir.cpp)
target_include_directories(workdir_test PRIVATE src)
add_test(NAME workdir COMMAND workdir_test)

# explain: offline command explanation.
add_executable(explain_test tests/explain_test.cpp src/Explain.cpp)
target_include_directories(explain_test PRIVATE src)
add_test(NAME explain COMMAND explain_test)

# help menu: topics with examples + wizards (scripted answers).
add_executable(explainer_test tests/explainer_test.cpp src/Explainer.cpp src/Theme.cpp src/Config.cpp)
target_include_directories(explainer_test PRIVATE src)
add_test(NAME explainer COMMAND explainer_test)

add_executable(newwindow_test tests/newwindow_test.cpp src/NewWindow.cpp src/Config.cpp)
add_test(NAME newwindow_test COMMAND newwindow_test)

add_executable(lineeditor_test tests/lineeditor_test.cpp src/Theme.cpp src/Config.cpp src/LineEditor.cpp)
target_include_directories(lineeditor_test PRIVATE src)
add_test(NAME lineeditor COMMAND lineeditor_test)

# Window core without SDL: line routing, ANSI colours, input history.
add_executable(gui_core_test tests/gui_core_test.cpp src/LineRouter.cpp src/AnsiBuffer.cpp
    src/Translator.cpp src/CommandMap.cpp src/NativeCommands.cpp src/Phrases.cpp src/MappingConfig.cpp
    src/Config.cpp src/CommandClean.cpp src/SyntaxDetect.cpp)
target_include_directories(gui_core_test PRIVATE src)
add_test(NAME gui_core COMMAND gui_core_test)

# Thought map (tree + plain-language commands), no UI.
add_executable(mindmap_test tests/mindmap_test.cpp)
target_include_directories(mindmap_test PRIVATE src)
add_test(NAME mindmap COMMAND mindmap_test)
add_executable(mapcmd_test tests/mapcmd_test.cpp)
target_include_directories(mapcmd_test PRIVATE src)
add_test(NAME mapcmd COMMAND mapcmd_test)

# A terminal of the window against a real PowerShell, headless.
add_executable(session_test tests/session_test.cpp src/TerminalSession.cpp src/LineRouter.cpp src/AnsiBuffer.cpp
    src/ShellBackend.cpp src/Translator.cpp src/CommandMap.cpp src/NativeCommands.cpp src/Phrases.cpp
    src/MappingConfig.cpp src/Config.cpp src/CommandClean.cpp src/SyntaxDetect.cpp)
target_include_directories(session_test PRIVATE src)
target_compile_definitions(session_test PRIVATE POLYSHELL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
add_dependencies(session_test polyshell)
target_link_libraries(session_test PRIVATE Threads::Threads)
add_test(NAME session COMMAND session_test)
set_tests_properties(session PROPERTIES TIMEOUT 240)

# Own window with tiled terminals + suggestion sidebar (Dear ImGui + SDL2).
# Off by default (downloads SDL2/ImGui): cmake -DPOLYSHELL_GUI=ON ..
option(POLYSHELL_GUI "Build polyshell-gui" OFF)
if(POLYSHELL_GUI)
    include(FetchContent)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(SDL2 GIT_REPOSITORY https://github.com/libsdl-org/SDL GIT_TAG release-2.30.9 GIT_SHALLOW TRUE)
    FetchContent_Declare(imgui GIT_REPOSITORY https://github.com/ocornut/imgui GIT_TAG v1.91.5 GIT_SHALLOW TRUE)
    FetchContent_MakeAvailable(SDL2 imgui)
    add_executable(polyshell-gui WIN32
        gui/main_gui.cpp
        src/ShellBackend.cpp src/Translator.cpp src/CommandMap.cpp src/NativeCommands.cpp
        src/Phrases.cpp src/MappingConfig.cpp src/Config.cpp src/Next.cpp
        src/LineRouter.cpp src/AnsiBuffer.cpp src/CommandClean.cpp src/SyntaxDetect.cpp
        src/TerminalSession.cpp src/Workdir.cpp
        ${imgui_SOURCE_DIR}/imgui.cpp ${imgui_SOURCE_DIR}/imgui_draw.cpp ${imgui_SOURCE_DIR}/imgui_tables.cpp
        ${imgui_SOURCE_DIR}/imgui_widgets.cpp ${imgui_SOURCE_DIR}/backends/imgui_impl_sdl2.cpp
        ${imgui_SOURCE_DIR}/backends/imgui_impl_sdlrenderer2.cpp)
    target_include_directories(polyshell-gui PRIVATE src ${imgui_SOURCE_DIR} ${imgui_SOURCE_DIR}/backends)
    target_compile_definitions(polyshell-gui PRIVATE POLYSHELL_SOURCE_DIR="${CMAKE_SOURCE_DIR}")
    target_link_libraries(polyshell-gui PRIVATE SDL2::SDL2-static SDL2::SDL2main Threads::Threads)
    # Real window with the dummy video driver: types lines, checks the output.
    add_test(NAME gui_selftest COMMAND polyshell-gui --selftest)
    set_tests_properties(gui_selftest PROPERTIES TIMEOUT 120
        ENVIRONMENT "SDL_VIDEODRIVER=dummy;SDL_RENDER_DRIVER=software")
endif()
