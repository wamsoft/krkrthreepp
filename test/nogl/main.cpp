// GL 抜き threepp + VRM ランタイムのリンク・実行確認 (CMakeLists.txt 参照)
//
//   nogl_vrm <file.vrm>
//
// VRM を読み込み、表情 happy を付けて 120 フレーム (1/60 秒刻み) 進め、ボーン数・MToon 数・
// メッシュ数と、描画部へ届いた sync() の回数を出す。MToon の描画部は GL を使わない仮実装。

#include "VRM.hpp"

#include <threepp/materials/MeshBasicMaterial.hpp>
#include <threepp/objects/SkinnedMesh.hpp>

#include <iostream>

#ifndef THREEPP_NO_GL
#error "THREEPP_WITH_GL=OFF の threepp とリンクすること"
#endif

namespace krkrvrm {

    /// GL を使わない MToon 描画部の仮実装 (threepp のマテリアルは置き場として MeshBasicMaterial を持つだけ)
    class NullMToonRenderer: public MToonRenderer {
    public:
        explicit NullMToonRenderer(const MToonMaterial& m) {
            surface_ = threepp::MeshBasicMaterial::create();
            if (m.params.hasOutline) outline_ = threepp::MeshBasicMaterial::create();
        }
        [[nodiscard]] std::shared_ptr<threepp::Material> surface() const override { return surface_; }
        [[nodiscard]] std::shared_ptr<threepp::Material> outline() const override { return outline_; }
        void sync(const MToonMaterial&) override { ++syncCount; }

        static inline int syncCount = 0;

    private:
        std::shared_ptr<threepp::Material> surface_, outline_;
    };

    std::unique_ptr<MToonRenderer> createMToonRenderer(const MToonMaterial& m) {
        return std::make_unique<NullMToonRenderer>(m);
    }

}// namespace krkrvrm

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "usage: nogl_vrm <file.vrm>\n";
        return 2;
    }
    krkrvrm::VRMLoader loader;
    auto vrm = loader.load(argv[1]);
    if (!vrm) {
        std::cout << "[nogl] FAILED: load\n";
        return 1;
    }
    vrm->expressionManager.setValue("happy", 1.0f);
    for (int i = 0; i < 120; ++i) vrm->update(1.0f / 60.0f);

    int meshes = 0, skinned = 0;
    vrm->scene->traverse([&](threepp::Object3D& o) {
        if (o.as<threepp::Mesh>()) ++meshes;
        if (o.as<threepp::SkinnedMesh>()) ++skinned;
    });
    std::cout << "[nogl] OK bones=" << vrm->humanoid.size() << " mtoon=" << vrm->mtoonMaterials.size()
              << " meshes=" << meshes << " skinned=" << skinned
              << " syncs=" << krkrvrm::NullMToonRenderer::syncCount << "\n";
    return 0;
}
