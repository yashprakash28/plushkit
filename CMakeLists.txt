cmake_minimum_required(VERSION 3.20)
project(PlushStudio LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# The animation logic that needs no Windows, Blender or language model has its own tests.
#   cmake -S . -B build-tests -DPLUSH_TESTS_ONLY=ON && cmake --build build-tests && ctest --test-dir build-tests
# builds only those, on any system. PLUSH_TESTS=ON adds them to the normal Windows build.
option(PLUSH_TESTS "Also build the animation unit tests" OFF)
option(PLUSH_TESTS_ONLY "Build only the animation unit tests (works on any system)" OFF)
if(PLUSH_TESTS OR PLUSH_TESTS_ONLY)
  enable_testing()
  add_executable(session_tests tests/animation/session_tests.cpp
    app/src/motion_session.cpp app/src/rig.cpp app/src/director.cpp app/src/player.cpp)
  target_include_directories(session_tests PRIVATE app/src third_party/single)
  add_test(NAME session_tests COMMAND session_tests)
endif()
if(PLUSH_TESTS_ONLY)
  return()
endif()
# Static C runtime: the exe runs on a PC with nothing installed.
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
if(MSVC)
  add_compile_options(/utf-8 /W3 /MP /D_CRT_SECURE_NO_WARNINGS /DNOMINMAX /DWIN32_LEAN_AND_MEAN)
endif()

set(GLFW_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(GLFW_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(GLFW_INSTALL OFF CACHE BOOL "" FORCE)
set(USE_MSVC_RUNTIME_LIBRARY_DLL OFF CACHE BOOL "" FORCE)
add_subdirectory(third_party/glfw EXCLUDE_FROM_ALL)

set(IMGUI third_party/imgui)
add_library(imgui STATIC
  ${IMGUI}/imgui.cpp ${IMGUI}/imgui_draw.cpp ${IMGUI}/imgui_tables.cpp ${IMGUI}/imgui_widgets.cpp
  ${IMGUI}/backends/imgui_impl_glfw.cpp ${IMGUI}/backends/imgui_impl_opengl3.cpp
  ${IMGUI}/misc/cpp/imgui_stdlib.cpp)
target_include_directories(imgui PUBLIC ${IMGUI} ${IMGUI}/backends ${IMGUI}/misc/cpp)
target_link_libraries(imgui PUBLIC glfw)

file(GLOB APP_SOURCES CONFIGURE_DEPENDS app/src/*.cpp app/src/*.h)
add_executable(PlushStudio ${APP_SOURCES} app/res/app.rc)
target_include_directories(PlushStudio PRIVATE app/src third_party/single third_party/glfw/deps)
target_link_libraries(PlushStudio PRIVATE imgui glfw opengl32 winhttp shlwapi mfplat mfreadwrite mfuuid ole32 comdlg32 propsys)
if(MSVC)
  # A windowed program (no console), but keep main() as the entry point.
  target_link_options(PlushStudio PRIVATE /SUBSYSTEM:WINDOWS /ENTRY:mainCRTStartup)
elseif(MINGW)
  # The same when cross-compiling with MinGW, and nothing to install next to the exe.
  target_link_options(PlushStudio PRIVATE -mwindows -static)
endif()
