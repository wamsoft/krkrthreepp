#pragma once
// VRM / glTF を SDL_GPU で描く描画部 (吉里吉里に依存しない)
//
// threepp の中核 (シーン・メッシュ・スキニング・モーフ) と VRM ランタイム (MToon の定義) は GL 版と
// 共通のまま、描画だけを SDL_GPU で行う。threepp の GLRenderer は使わない。対応する描画は VRM / glTF
// 表示に必要なものに絞る:
//   - MToon (MToon.hpp の MToonMaterial を findMToon で引き、params / state を読む) と輪郭線
//   - それ以外のマテリアルは色 + map だけの簡易表示 (MeshBasicMaterial は陰影なし)
//   - スキニング (骨の行列をストレージバッファで渡す) / モーフ (差分を初回だけ転送し、頂点シェーダーで
//     重みの大きい順に最大 32 個を足す)
//   - 不透明 → 半透明 (奥から) の順、MSAA (sampleCount)
// 呼ぶ側 (吉里吉里のバインド層など) がコマンドバッファと描画先を用意する。送信 (Submit) はしない。
// 設計は本体 doc/CanvasGPU.md «krkrthreepp (VRM) の GPU 版»。

#include <SDL3/SDL_gpu.h>

#include <threepp/math/Color.hpp>

#include <cstdint>
#include <memory>
#include <string>

namespace threepp {
    class Object3D;
    class Camera;
}// namespace threepp

namespace krkrvrm {

    class GpuRenderer {
    public:
        /// 描画先 (色)。premultiplied α のテクスチャを想定する
        struct Target {
            SDL_GPUTexture* texture = nullptr;
            SDL_GPUTextureFormat format = SDL_GPU_TEXTUREFORMAT_INVALID;
            uint32_t width = 0, height = 0;            ///< 描画に使う範囲 (左上から)
            uint32_t memoryWidth = 0, memoryHeight = 0;///< 実体の大きさ
        };

        /// 1 回の render の集計
        struct Stats {
            int meshes = 0;        ///< 描いたメッシュ
            int draws = 0;         ///< 描画呼び出し (輪郭線を含む)
            uint64_t uploadBytes = 0;///< このフレームに GPU へ送ったバイト数
            double prepareMs = 0;  ///< CPU: 描くものを集める (行列の更新・骨・リソースの用意)
            double uploadMs = 0;   ///< CPU: 転送の記録
            double recordMs = 0;   ///< CPU: 描画の記録
        };

        /// device は SDL_GPU のデバイス、formats は使えるシェーダー形式 (SDL_GetGPUShaderFormats)
        GpuRenderer(SDL_GPUDevice* device, SDL_GPUShaderFormat formats);
        ~GpuRenderer();
        GpuRenderer(const GpuRenderer&) = delete;
        GpuRenderer& operator=(const GpuRenderer&) = delete;

        [[nodiscard]] SDL_GPUDevice* device() const;

        /// 描く前に色を clearColor / clearAlpha で消す (false なら描画先の内容の上に描く)
        bool autoClear = true;
        threepp::Color clearColor{0.f, 0.f, 0.f};
        float clearAlpha = 0.f;

        /// MSAA のサンプル数 (1 / 2 / 4 / 8。使えない数は下げる)。autoClear が false のときは使わない
        void setSampleCount(int n);
        [[nodiscard]] int sampleCount() const;

        /// cmd に転送と描画を記録する (送信はしない)。描画先・シーン・カメラはこの呼び出しの間だけ使う
        bool render(SDL_GPUCommandBuffer* cmd, const Target& target, threepp::Object3D& scene, threepp::Camera& camera);

        /// 持っている GPU のリソース (メッシュ・テクスチャ・パイプライン) を全部手放す
        void releaseResources();

        [[nodiscard]] const std::string& lastError() const;
        [[nodiscard]] const Stats& lastStats() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

}// namespace krkrvrm
