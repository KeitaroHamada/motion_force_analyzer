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

# ---- GL7000 SDK (床反力計をUSB直結で収録する場合、手動でパス指定) ----
# gtcusbr.dll は 64bit 版に import lib (.lib) が同梱されていないため、
# GL7000Source.cpp 内で LoadLibrary/GetProcAddress により動的ロードする。
# ここではビルド後に DLL を出力先へコピーするためだけにパスを使う。
set(GL7000_SDK_ROOT "${CMAKE_SOURCE_DIR}/GL7000_SDK"
    CACHE PATH "Path to GL7000 SDK root (USB/64bit DLL/gtcusbr.dll を含む)")
set(GL7000_USB_DLL "${GL7000_SDK_ROOT}/USB/64bit DLL/gtcusbr.dll")

# ---- 実行ファイル ----
add_executable(MotionForceAnalyzer
    src/main.cpp
    src/DataBus.cpp
    src/NatNetSource.cpp
    src/GL7000Source.cpp
    src/Recorder.cpp
    src/Player.cpp
    src/Metronome.cpp
    src/Sync.cpp
    src/ImpactAnalysis.cpp
    src/CprAnalysis.cpp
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
    winmm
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

# ---- gtcusbr.dll (GL7000 USB通信用) を出力ディレクトリにコピー ----
if(EXISTS "${GL7000_USB_DLL}")
    add_custom_command(TARGET MotionForceAnalyzer POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${GL7000_USB_DLL}"
            "$<TARGET_FILE_DIR:MotionForceAnalyzer>"
    )
else()
    message(WARNING "GL7000_USB_DLL が見つかりません: ${GL7000_USB_DLL}"
        " (GL7000Source::start() は実行時に gtcusbr.dll のロードに失敗します)")
endif()

if(MSVC)
    target_compile_options(MotionForceAnalyzer PRIVATE /utf-8 /W3)
    target_compile_definitions(MotionForceAnalyzer PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
endif()

# ---- ハードウェア不要の自己テスト (記録/再生/同期計算) ----
# 実行: build/Release/MotionForceAnalyzerTests.exe  または  ctest -C Release
enable_testing()
add_executable(MotionForceAnalyzerTests
    tests/selftest.cpp
    src/DataBus.cpp
    src/GL7000Source.cpp
    src/Recorder.cpp
    src/Player.cpp
    src/Sync.cpp
    src/ImpactAnalysis.cpp
    src/CprAnalysis.cpp
)
target_include_directories(MotionForceAnalyzerTests PRIVATE src)
if(MSVC)
    target_compile_options(MotionForceAnalyzerTests PRIVATE /utf-8 /W3)
    target_compile_definitions(MotionForceAnalyzerTests PRIVATE _CRT_SECURE_NO_WARNINGS NOMINMAX)
endif()
add_test(NAME selftest COMMAND MotionForceAnalyzerTests)
