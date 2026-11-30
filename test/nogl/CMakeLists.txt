# GL 抜き threepp + VRM ランタイムのビルド・リンク確認 (単独の CMake プロジェクト。プラグインのビルドには含めない)
#
# SDL_GPU 版の描画部 (GPU モード) は threepp の GL 描画を使わないので、threepp の中核と VRM
# ランタイムが GL 無しでビルド・リンク・実行できることをここで確かめる。MToon の描画部は
# GL を使わない仮実装 (main.cpp の NullMToon)。
#
#   Windows:
#     cmake -S test/nogl -B build/nogl -G Ninja -DCMAKE_BUILD_TYPE=Release
#     cmake --build build/nogl
#     build/nogl/nogl_vrm <file.vrm>
#   家庭用ゲーム機: その機種のツールチェーンを CMAKE_TOOLCHAIN_FILE に渡して同じく configure / build する
#     (GL 抜きの threepp は外部ライブラリに依存しないので vcpkg は要らない)
cmake_minimum_required(VERSION 3.16)
project(krkrthreepp_nogl CXX C)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
add_compile_options("$<$<CXX_COMPILER_ID:MSVC>:/utf-8;/bigobj;/Zc:__cplusplus>")
if (NOT MSVC)
    # threepp は dynamic_cast / std::any を使うので RTTI が要る。
    # 家庭用ゲーム機のツールチェーンは -fno-rtti が既定のことがある
    add_compile_options($<$<COMPILE_LANGUAGE:CXX>:-frtti>)
endif ()

set(KRKRTHREEPP_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../..")

set(THREEPP_WITH_GL OFF CACHE BOOL "" FORCE)
set(THREEPP_WITH_AUDIO OFF CACHE BOOL "" FORCE)
set(THREEPP_INSTALL OFF CACHE BOOL "" FORCE)
add_subdirectory(${KRKRTHREEPP_DIR}/external/threepp threepp)

add_executable(nogl_vrm main.cpp ${KRKRTHREEPP_DIR}/src/vrm/VRM.cpp)
target_include_directories(nogl_vrm PRIVATE
    ${KRKRTHREEPP_DIR}/src/vrm
    ${KRKRTHREEPP_DIR}/external/VRM/include
    ${KRKRTHREEPP_DIR}/external/threepp/src/external/nlohmann)
target_compile_definitions(nogl_vrm PRIVATE USE_VRMC_VRM_1_0)
target_link_libraries(nogl_vrm PRIVATE threepp)
