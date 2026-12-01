cmake_minimum_required(VERSION 3.16)

# UTF-8 source
add_compile_options("$<$<AND:$<C_COMPILER_ID:MSVC>,$<COMPILE_LANGUAGE:C>>:/utf-8>")
add_compile_options("$<$<AND:$<CXX_COMPILER_ID:MSVC>,$<COMPILE_LANGUAGE:CXX>>:/utf-8>")
add_compile_options("$<$<AND:$<CXX_COMPILER_ID:MSVC>,$<COMPILE_LANGUAGE:CXX>>:/Zc:__cplusplus>")
add_compile_options("$<$<CXX_COMPILER_ID:MSVC>:/bigobj>")

project(dummy)

set(TPSTUB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/../tp_stub CACHE PATH "Path to tp_stub directory")
include(${TPSTUB_DIR}/krkrz.cmake)

option(THREEPP_BUILD_EXAMPLES "Build examples" OFF)
option(THREEPP_BUILD_TESTS "Build test suite" OFF)
option(THREEPP_WITH_SVG "Build with SVGLoader" ON)
option(THREEPP_WITH_AUDIO "Build with Audio" OFF)
option(THREEPP_WITH_GENERIC "Build with Generic frontend (user-provided interface)" ON)
# threepp の SDK 配布用 install ルールを抑止する (プラグインの配布物は DLL だけ。
# ON のままだと make install で include/threepp や threepp.lib が bin/ に混入する)
option(THREEPP_INSTALL "Generate threepp install rules" OFF)

add_subdirectory(external/threepp)

# VRM ロード検証用スタンドアロン exe (GLES/kirikiri 不要)。既定 OFF。
option(BUILD_VRM_SMOKE_TEST "Build standalone VRM load smoke test" OFF)
if(BUILD_VRM_SMOKE_TEST)
    add_executable(vrm_smoke test/vrm_smoke.cpp src/vrm/VRM.cpp src/vrm/MToonGL.cpp)
    target_include_directories(vrm_smoke PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src/vrm
        ${CMAKE_CURRENT_SOURCE_DIR}/external/VRM/include
        ${CMAKE_CURRENT_SOURCE_DIR}/external/threepp/src/external/nlohmann)
    target_compile_definitions(vrm_smoke PRIVATE USE_VRMC_VRM_1_0)
    target_link_libraries(vrm_smoke PRIVATE threepp)
endif()

# GPU モード (本体の SDL_GPU 版 Canvas) 用の描画部 src/gpu/ (Threepp.GPURenderer)。
# SDL3 を使う本体 (KRKRZ_VARIANT=SDL) の中でビルドするときは既定 ON で、GL 版の本体でも同じ DLL が
# 動く (GPU モードでなければ GPURenderer が作れないだけ)。本体と同じ SDL3 (SDL3::SDL3) をリンクする。
# macOS (Metal) はシェーダーの形式 (MSL) が未対応なので外す。
# シェーダー (src/gpu/shaders/) を変えたら src/gpu/shaders/ で .inc を作り直す:
#   python <src/core>/common/visual/gpu/gpushaderc.py builtin --raw --prefix VRMGpu -o ../VRMGpuShaders.inc shaders.json
#   python <src/core>/common/visual/gpu/gpushaderc.py builtin --raw --target dxil --symbol VRMGpuShaderPackDXIL -o ../VRMGpuShadersDXIL.inc shaders.json
if (DEFINED KRKRZ_VARIANT AND KRKRZ_VARIANT STREQUAL "SDL" AND NOT APPLE AND NOT ANDROID AND NOT EMSCRIPTEN)
    set(_KRKRTHREEPP_GPU_DEFAULT ON)
else ()
    set(_KRKRTHREEPP_GPU_DEFAULT OFF)
endif ()
option(KRKRTHREEPP_GPU "Build the SDL_GPU renderer (Threepp.GPURenderer)" ${_KRKRTHREEPP_GPU_DEFAULT})

set(KRKRTHREEPP_SOURCES
    src/main.cpp
    src/LicensesGen.cpp
    src/vrm/VRM.cpp
    src/vrm/MToonGL.cpp)
set(KRKRTHREEPP_DEFINITIONS USE_VRMC_VRM_1_0)
set(KRKRTHREEPP_LIBRARIES threepp)
if (KRKRTHREEPP_GPU)
    list(APPEND KRKRTHREEPP_SOURCES src/gpu/VRMGpuRenderer.cpp)
    list(APPEND KRKRTHREEPP_DEFINITIONS KRKRTHREEPP_GPU)
    list(APPEND KRKRTHREEPP_LIBRARIES SDL3::SDL3)
endif ()

krkrz_plugin(krkrthreepp
    NCBIND
    SOURCES
        ${KRKRTHREEPP_SOURCES}
    INCLUDES
        ${CMAKE_CURRENT_SOURCE_DIR}/src/vrm
        ${CMAKE_CURRENT_SOURCE_DIR}/src/gpu
        ${CMAKE_CURRENT_SOURCE_DIR}/external/VRM/include
        ${CMAKE_CURRENT_SOURCE_DIR}/external/threepp/src/external/nlohmann
        ${CMAKE_CURRENT_SOURCE_DIR}/external/threepp/src/external/glad
    DEFINITIONS
        ${KRKRTHREEPP_DEFINITIONS}
    LIBRARIES
        ${KRKRTHREEPP_LIBRARIES}
)