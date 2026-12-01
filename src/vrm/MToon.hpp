#pragma once
// MToon マテリアルの定義 (描画部に依存しない)
//
// VRM ランタイムが持つのは «MToon のパラメーター» と «実行中に変わる値» だけで、
// それを実際の描画 (GL 版は threepp の ShaderMaterial + GLSL) へ反映するのは
// MToonRenderer の実装の役目。GL 版は MToonGL.cpp。将来の SDL_GPU 版の描画部は
// MToonMaterial を読んで自分のシェーダーへ渡す (本体 doc/CanvasGPU.md
// «krkrthreepp (VRM) の GPU 版»)。

#include <threepp/math/Color.hpp>
#include <threepp/math/Vector2.hpp>
#include <threepp/math/Vector3.hpp>
#include <threepp/constants.hpp>

#include <memory>

namespace threepp {
    class Texture;
    class Material;
}

namespace krkrvrm {

    /// 読み込み時に決まる MToon のパラメーター (VRM 1.0 VRMC_materials_mtoon / 0.x VRM/MToon から)
    struct MToonParams {
        threepp::Color litColor{1.f, 1.f, 1.f};
        threepp::Color shadeColor{1.f, 1.f, 1.f};
        float shadingShift = -0.05f;
        float shadingToony = 0.9f;
        std::shared_ptr<threepp::Texture> baseMap;
        threepp::Color emissive{0.f, 0.f, 0.f};
        std::shared_ptr<threepp::Texture> emissiveMap;
        threepp::Color rimColor{0.f, 0.f, 0.f};
        float rimPower = 5.f, rimLift = 0.f;
        std::shared_ptr<threepp::Texture> normalMap;
        float normalScale = 1.f;
        std::shared_ptr<threepp::Texture> matcapMap;///< 0.x _SphereAdd / 1.0 matcapTexture (加算)
        threepp::Color matcapColor{1.f, 1.f, 1.f};
        float opacity = 1.f, alphaTest = 0.f;
        bool transparent = false;
        threepp::Side side = threepp::Side::Front;

        /// 輪郭線 (反転ハル)。outlineWidth はオブジェクト空間の押し出し量
        bool hasOutline = false;
        threepp::Color outlineColor{0.f, 0.f, 0.f};
        float outlineWidth = 0.f;

        /// メッシュがモーフを持つか (描画部が頂点シェーダでモーフを有効にする)
        bool morphTargets = false;
        bool morphNormals = false;
    };

    /// 実行中に変わる値 (表情の textureTransformBind・UV アニメーション・乗算色)
    struct MToonState {
        threepp::Vector2 uvOffset{0.f, 0.f};///< uv = rot(uv) * uvScale + uvOffset
        threepp::Vector2 uvScale{1.f, 1.f};
        float uvRotPhase = 0.f;             ///< UV 回転 (中心まわり、ラジアン)
        /// 色の乗算 (setMaterialColor × setTint)。lit / shade / emissive / rim / matcap / outline に掛かる
        threepp::Vector3 colorMul{1.f, 1.f, 1.f};
    };

    class MToonMaterial;

    /// MToonMaterial を実際の描画へ反映する実体 (描画部ごとに実装する)
    class MToonRenderer {
    public:
        virtual ~MToonRenderer() = default;
        /// メッシュに付ける threepp のマテリアル (GL 版は ShaderMaterial)。輪郭線が無ければ outline は nullptr
        [[nodiscard]] virtual std::shared_ptr<threepp::Material> surface() const = 0;
        [[nodiscard]] virtual std::shared_ptr<threepp::Material> outline() const = 0;
        /// state を描画へ反映する
        virtual void sync(const MToonMaterial& m) = 0;
    };

    /// MToon マテリアル 1 つ (glTF の primitive 単位で作る)
    class MToonMaterial {
    public:
        MToonParams params;
        MToonState state;
        std::unique_ptr<MToonRenderer> renderer;

        /// state を変えたら呼ぶ
        void sync() {
            if (renderer) renderer->sync(*this);
        }
        /// threepp のマテリアルがこの MToon の surface / outline か
        [[nodiscard]] bool owns(const threepp::Material* m) const {
            return renderer && m && (renderer->surface().get() == m || renderer->outline().get() == m);
        }
    };

    /// 描画部の実体を作る (今は GL 版 = MToonGL.cpp)
    std::unique_ptr<MToonRenderer> createMToonRenderer(const MToonMaterial& m);

    /// MToon を対応表に載せる (VRM の読み込みが呼ぶ。surface / outline のマテリアルから引けるようにする)
    void registerMToon(const std::shared_ptr<MToonMaterial>& mt);

    /// threepp のマテリアル (MToon の surface / outline) から MToon を引く。MToon でなければ nullptr。
    /// GL 以外の描画部 (SDL_GPU 版) がメッシュのマテリアルから params / state を読むのに使う
    std::shared_ptr<MToonMaterial> findMToon(const threepp::Material* m, bool* isOutline = nullptr);

}// namespace krkrvrm
