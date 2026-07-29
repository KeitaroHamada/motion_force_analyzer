cmake_minimum_required(VERSION 3.20)
project(MotionForceAnalyzer LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# ---- 依存ライブラリ (vcpkg 経由) ----
# 事前に:
#   vcpkg install glfw3 imgui[core,glfw-binding,opengl3-binding] implot concurrentqueue
# CMake 呼び出し時:
#   cmake -B build -S . -DCMAKE_TOOLCHAIN_FILE=<vcpkg>/scripts/buildsystems/vcpkg.cmake
find_package(glfw3 CONFIG REQUIRED)
find_package(imgui CONFIG REQUIRED)
find_package(implot CONFIG REQUIRED)
find_package(glad CONFIG REQUIRED)
find_package(unofficial-concurrentqueue CONFIG QUIET)  # moodycamel
find_package(OpenGL REQUIRED)

# ---- NatNet SDK (手動でパス指定) ----
# 環境に合わせて変更すること
set(NATNET_ROOT "C:/Users/r04i28/Documents/NatNet_SDK_4.4_windows/NatNetSDK"
    CACHE PATH "Path to NatNet SDK root")
set(NATNET_INCLUDE "${NATNET_ROOT}/include")
set(NATNET_LIB_DIR "${NATNET_ROOT}/lib/x64")

# ---- 実行ファイル ----
add_executable(MotionForceAnalyzer
    src/main.cpp
    src/DataBus.cpp
    src/NatNetSource.cpp
    src/SerialSource.cpp
    src/Recorder.cpp
    src/Player.cpp
)

target_include_directories(MotionForceAnalyzer PRIVATE
    src
    "${NATNET_INCLUDE}"
)

target_link_libraries(MotionForceAnalyzer PRIVATE
    glfw
    imgui::imgui
    implot::implot
    glad::glad
    OpenGL::GL
    "${NATNET_LIB_DIR}/NatNetLib.lib"
)

# moodycamel が vcpkg で見つかればリンク、なければヘッダを src に置く
if(unofficial-concurrentqueue_FOUND)
    target_link_libraries(MotionForceAnalyzer PRIVATE unofficial::concurrentqueue::concurrentqueue)
endif()

# ---- NatNet DLL を出力ディレクトリにコピー ----
add_custom_command(TARGET MotionForceAnalyzer POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_if_different
        "${NATNET_LIB_DIR}/NatNetLib.dll"
        "$<TARGET_FILE_DIR:MotionForceAnalyzer>"
)

if(MSVC)
    target_compile_options(MotionForceAnalyzer PRIVATE /utf-8 /W3)
    target_compile_definitions(MotionForceAnalyzer PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
endif()
