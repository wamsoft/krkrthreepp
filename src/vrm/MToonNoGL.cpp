// MToon の描画部の実体: GL を使わない版 (GL の無い本体向け。GL 版は MToonGL.cpp)
//
// GL の無い本体では VRM を SDL_GPU 版の描画部 (src/gpu/VRMGpuRenderer.cpp) で描く。そちらは
// findMToon でメッシュのマテリアルから MToonMaterial を引いて params / state を直接読むので、
// ここで作る threepp のマテリアルは «メッシュに付ける目印» と «描画の設定 (透明・不透明度・
// 面の向き・モーフ)» を運ぶだけ (GL 版の ShaderMaterial と同じ値を持たせる)。sync は何もしない。

#include "MToon.hpp"

#include <threepp/materials/MeshBasicMaterial.hpp>

namespace krkrvrm {

    namespace {

        std::shared_ptr<threepp::MeshBasicMaterial> makeSurface(const MToonParams& p) {
            auto mat = threepp::MeshBasicMaterial::create();
            mat->transparent = p.transparent;
            mat->opacity = p.opacity;
            mat->side = p.side;
            if (p.morphTargets) {
                mat->morphTargets = true;
                if (p.morphNormals) mat->morphNormals = true;
            }
            return mat;
        }

        std::shared_ptr<threepp::MeshBasicMaterial> makeOutline(const MToonParams&) {
            auto mat = threepp::MeshBasicMaterial::create();
            mat->side = threepp::Side::Back;// 反転ハル (GL 版と同じ)
            return mat;
        }

        class MToonNoGL : public MToonRenderer {
        public:
            explicit MToonNoGL(const MToonMaterial& m)
                : surface_(makeSurface(m.params)),
                  outline_(m.params.hasOutline ? makeOutline(m.params) : nullptr) {}

            [[nodiscard]] std::shared_ptr<threepp::Material> surface() const override { return surface_; }
            [[nodiscard]] std::shared_ptr<threepp::Material> outline() const override { return outline_; }
            void sync(const MToonMaterial&) override {}

        private:
            std::shared_ptr<threepp::MeshBasicMaterial> surface_;
            std::shared_ptr<threepp::MeshBasicMaterial> outline_;
        };

    }// namespace

    std::unique_ptr<MToonRenderer> createMToonRenderer(const MToonMaterial& m) {
        return std::make_unique<MToonNoGL>(m);
    }

}// namespace krkrvrm
