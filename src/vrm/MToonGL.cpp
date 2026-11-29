// MToon の GL 版の描画部 (threepp の ShaderMaterial + GLSL)
//
// MToon.hpp の MToonMaterial を、threepp の GLRenderer で描ける ShaderMaterial (MToon 本体と
// 輪郭線) にする。シェーダーは threepp の chunk (skinning / morph) を #include する GLSL。
// 実行中の値 (UV・乗算色) は sync() で uniform へ反映する。

#include "MToon.hpp"

#include <threepp/materials/ShaderMaterial.hpp>
#include <threepp/textures/DataTexture.hpp>
#include <threepp/core/Uniform.hpp>

#include <vector>

namespace krkrvrm {

    namespace {

        // sampler uniform に null Texture* を渡すと threepp がバインド時にクラッシュするため、
        // テクスチャの無いスロット用に 1x1 白ダミーを共有で用意する。
        std::shared_ptr<threepp::Texture> whiteDummyTexture() {
            static std::shared_ptr<threepp::Texture> tex;
            if (!tex) {
                std::vector<unsigned char> px{255, 255, 255, 255};
                auto t = threepp::DataTexture::create<unsigned char>(4, 1, 1);
                t->image().setData(threepp::ImageData(std::move(px)));
                t->needsUpdate();
                tex = t;
            }
            return tex;
        }

        threepp::Texture* texOrDummy(const std::shared_ptr<threepp::Texture>& t) {
            return t ? t.get() : whiteDummyTexture().get();
        }

        threepp::Vector3 v3(const threepp::Color& c) { return threepp::Vector3(c.r, c.g, c.b); }

        threepp::Vector3 mul(const threepp::Color& c, const threepp::Vector3& m) {
            return threepp::Vector3(c.r * m.x, c.g * m.y, c.b * m.z);
        }

        // MToon outline (反転ハル法)。法線方向に outlineWidth 押し出した back-face のみを
        // 描いてモデル背後にはみ出させ輪郭線にする。スキニング対応(SkinnedMesh でも変形追従)。
        std::shared_ptr<threepp::ShaderMaterial> makeOutlineMaterial(const MToonParams& p) {
            auto mat = threepp::ShaderMaterial::create();
            // three-vrm 準拠: オブジェクト空間で objectNormal に沿ってオフセットし、
            // z を僅かに奥へ押して z-fight を防ぐ。view 空間 push は鋭いエッジで
            // 反転ハルが裏返り大きなフラップとして飛び出すため使わない。
            mat->vertexShader = R"(
#include <common>
#include <morphtarget_pars_vertex>
#include <skinning_pars_vertex>
uniform float outlineWidth;
varying vec2 vUvO;
void main() {
    vUvO = uv;
    #include <beginnormal_vertex>
    #include <morphnormal_vertex>
    #include <skinbase_vertex>
    #include <skinnormal_vertex>
    #include <begin_vertex>
    #include <morphtarget_vertex>
    #include <skinning_vertex>
    vec3 tNormal = normalMatrix * objectNormal;
    vec3 outlineOffset = outlineWidth * length( tNormal ) * objectNormal;
    gl_Position = projectionMatrix * modelViewMatrix * vec4( outlineOffset + transformed, 1.0 );
    gl_Position.z += 1e-6 * gl_Position.w;
}
)";
            // surface と同じアルファ discard を行う。これをしないとフリル(レース)等の
            // 透明部分まで outline が単色で塗られ、透明三角が△として飛び出す。
            mat->fragmentShader = R"(
uniform vec3 outlineColor;
uniform sampler2D baseMap;
uniform int hasBaseMap;
uniform float alphaCutoff;
varying vec2 vUvO;
void main() {
    if ( hasBaseMap != 0 && alphaCutoff > 0.0 ) {
        if ( texture2D( baseMap, vUvO ).a < alphaCutoff ) discard;
    }
    gl_FragColor = vec4( outlineColor, 1.0 );
}
)";
            mat->uniforms = threepp::UniformMap{
                    {"outlineWidth", threepp::Uniform(p.outlineWidth)},
                    {"outlineColor", threepp::Uniform(v3(p.outlineColor))},
                    {"baseMap", threepp::Uniform(texOrDummy(p.baseMap))},
                    {"hasBaseMap", threepp::Uniform(p.baseMap ? 1 : 0)},
                    {"alphaCutoff", threepp::Uniform(p.alphaTest)}};
            mat->side = threepp::Side::Back;// 反転ハル(front cull)
            mat->lights = false;
            return mat;
        }

        // MToon 本体 (lights 有効の ShaderMaterial)。lit/shade トゥーン陰影を
        // shadingShift/shadingToony のランプで表現し、rim(フレネル)/emissive を統合する。
        // shade は baseColorTexture を共有し shadeColorFactor で tint する(VRM の一般ケース)。
        // skinning は SkinnedMesh で自動有効、morph は params.morphTargets で有効にする。
        std::shared_ptr<threepp::ShaderMaterial> makeMToonMaterial(const MToonParams& p) {
            auto mat = threepp::ShaderMaterial::create();
            mat->vertexShader = R"(
#include <common>
#include <morphtarget_pars_vertex>
#include <skinning_pars_vertex>
varying vec2 vMUv;
varying vec3 vMNormal;
varying vec3 vMViewPos;
void main() {
    vMUv = uv;
    #include <beginnormal_vertex>
    #include <morphnormal_vertex>
    #include <skinbase_vertex>
    #include <skinnormal_vertex>
    #include <begin_vertex>
    #include <morphtarget_vertex>
    #include <skinning_vertex>
    vec4 mvPosition = modelViewMatrix * vec4( transformed, 1.0 );
    vMViewPos = -mvPosition.xyz;
    vMNormal  = normalize( normalMatrix * objectNormal );
    gl_Position = projectionMatrix * mvPosition;
}
)";
            mat->fragmentShader = R"(
uniform vec3 litFactor;
uniform vec3 shadeFactor;
uniform float shadingShift;
uniform float shadingToony;
uniform float opacity;
uniform float alphaCutoff;
uniform int opaqueMode;        // 1=不透明(αを1に固定)。テクスチャαを無視する
uniform vec3 emissiveFactor;
uniform vec3 rimFactor;
uniform float rimPower;
uniform float rimLift;
uniform vec3 keyLightDir;    // view 空間の主光源方向 (面→光源)
uniform vec3 keyLightColor;
uniform vec3 ambientColor;
uniform vec3 matcapColor;
uniform float normalScale;
uniform vec2 uvOffset;         // textureTransformBind / UVアニメ scroll: uv = rot(vMUv)*uvScale + uvOffset
uniform vec2 uvScale;
uniform float uvRotPhase;      // UVアニメ回転 (中心まわり, ラジアン)
uniform sampler2D baseMap;     uniform int hasBaseMap;
uniform sampler2D emissiveMap; uniform int hasEmissiveMap;
uniform sampler2D normalMap;   uniform int hasNormalMap;
uniform sampler2D matcapMap;   uniform int hasMatcap;
varying vec2 vMUv;
varying vec3 vMNormal;
varying vec3 vMViewPos;
float linstep( float a, float b, float t ) { return clamp( ( t - a ) / max( 1e-4, b - a ), 0.0, 1.0 ); }
// tangent 属性が無い VRM 向け: 画面微分から接空間を組んで法線マップを適用 (three.js perturbNormal2Arb 相当)
vec3 perturbNormal( vec3 N, vec3 pos, vec2 uv, vec3 mapN ) {
    vec3 q0 = dFdx( pos ); vec3 q1 = dFdy( pos );
    vec2 st0 = dFdx( uv ); vec2 st1 = dFdy( uv );
    vec3 S = normalize( q0 * st1.t - q1 * st0.t );
    vec3 T = normalize( -q0 * st1.s + q1 * st0.s );
    return normalize( mat3( S, T, N ) * mapN );
}
void main() {
    vec2 uv = vMUv;
    if ( uvRotPhase != 0.0 ) {              // UVアニメ回転 (中心まわり)
        float c = cos( uvRotPhase ), s = sin( uvRotPhase );
        uv = mat2( c, -s, s, c ) * ( uv - 0.5 ) + 0.5;
    }
    uv = uv * uvScale + uvOffset;          // textureTransformBind / UVアニメ scroll
    vec4 tex = ( hasBaseMap != 0 ) ? texture2D( baseMap, uv ) : vec4( 1.0 );
    vec3 lit   = litFactor   * tex.rgb;
    vec3 shade = shadeFactor * tex.rgb;
    float alpha = opacity * tex.a;
    if ( alphaCutoff > 0.0 && alpha < alphaCutoff ) discard;// cutout
    if ( opaqueMode != 0 ) alpha = 1.0;                    // 不透明材はαを無視(背景が透けるのを防ぐ)
    vec3 pos = -vMViewPos;                 // view 空間の面位置 (= mvPosition.xyz)
    vec3 N = normalize( vMNormal );
    if ( hasNormalMap != 0 ) {
        vec3 mapN = texture2D( normalMap, uv ).xyz * 2.0 - 1.0;
        mapN.xy *= normalScale;
        N = perturbNormal( N, pos, uv, mapN );
    }
    vec3 V = normalize( vMViewPos );
    float dotNL = dot( N, normalize( keyLightDir ) );
    float sh = linstep( -1.0 + shadingToony, 1.0 - shadingToony, dotNL + shadingShift );
    vec3 col = mix( shade, lit, sh ) * keyLightColor;
    col += lit * ambientColor;                       // ambient/GI は lit 全開扱い
    col += emissiveFactor * ( ( hasEmissiveMap != 0 ) ? texture2D( emissiveMap, uv ).rgb : vec3( 1.0 ) );
    float f = clamp( 1.0 - max( 0.0, dot( N, V ) ) + rimLift, 0.0, 1.0 );
    col += rimFactor * pow( f, max( 0.001, rimPower ) );
    if ( hasMatcap != 0 ) {                // matcap (0.x _SphereAdd 相当): three-vrm 準拠の球UVで加算
        vec3 mx = normalize( vec3( V.z, 0.0, -V.x ) );
        vec3 my = cross( V, mx );
        vec2 muv = 0.5 + 0.5 * vec2( dot( mx, N ), -dot( my, N ) );
        col += matcapColor * texture2D( matcapMap, muv ).rgb;
    }
    gl_FragColor = vec4( col, alpha );
}
)";
            mat->uniforms = threepp::UniformMap{
                    {"litFactor", threepp::Uniform(v3(p.litColor))},
                    {"shadeFactor", threepp::Uniform(v3(p.shadeColor))},
                    {"shadingShift", threepp::Uniform(p.shadingShift)},
                    {"shadingToony", threepp::Uniform(p.shadingToony)},
                    {"opacity", threepp::Uniform(p.opacity)},
                    {"alphaCutoff", threepp::Uniform(p.alphaTest)},
                    {"opaqueMode", threepp::Uniform(p.transparent ? 0 : 1)},
                    {"emissiveFactor", threepp::Uniform(v3(p.emissive))},
                    {"rimFactor", threepp::Uniform(v3(p.rimColor))},
                    {"rimPower", threepp::Uniform(p.rimPower)},
                    {"rimLift", threepp::Uniform(p.rimLift)},
                    {"matcapColor", threepp::Uniform(v3(p.matcapColor))},
                    {"normalScale", threepp::Uniform(p.normalScale)},
                    {"uvOffset", threepp::Uniform(threepp::Vector2(0.f, 0.f))},
                    {"uvScale", threepp::Uniform(threepp::Vector2(1.f, 1.f))},
                    {"uvRotPhase", threepp::Uniform(0.f)},
                    {"baseMap", threepp::Uniform(texOrDummy(p.baseMap))},
                    {"hasBaseMap", threepp::Uniform(p.baseMap ? 1 : 0)},
                    {"emissiveMap", threepp::Uniform(texOrDummy(p.emissiveMap))},
                    {"hasEmissiveMap", threepp::Uniform(p.emissiveMap ? 1 : 0)},
                    {"normalMap", threepp::Uniform(texOrDummy(p.normalMap))},
                    {"hasNormalMap", threepp::Uniform(p.normalMap ? 1 : 0)},
                    {"matcapMap", threepp::Uniform(texOrDummy(p.matcapMap))},
                    {"hasMatcap", threepp::Uniform(p.matcapMap ? 1 : 0)},
                    // 固定キーライト(view 空間・カメラ相対)。threepp lights=true の ShaderMaterial は
                    // renderer 側 uniform 前提で不安定なため、自前の単一ライトで MToon 陰影を出す。
                    {"keyLightDir", threepp::Uniform(threepp::Vector3(0.25f, 0.40f, 1.0f))},
                    {"keyLightColor", threepp::Uniform(threepp::Vector3(0.7f, 0.7f, 0.7f))},
                    {"ambientColor", threepp::Uniform(threepp::Vector3(0.3f, 0.3f, 0.32f))}};
            mat->lights = false;
            mat->transparent = p.transparent;
            mat->opacity = p.opacity;
            mat->side = p.side;
            if (p.morphTargets) {
                mat->morphTargets = true;
                if (p.morphNormals) mat->morphNormals = true;
            }
            return mat;
        }

        class MToonGL : public MToonRenderer {
        public:
            explicit MToonGL(const MToonMaterial& m)
                : surface_(makeMToonMaterial(m.params)),
                  outline_(m.params.hasOutline ? makeOutlineMaterial(m.params) : nullptr) {}

            [[nodiscard]] std::shared_ptr<threepp::Material> surface() const override { return surface_; }
            [[nodiscard]] std::shared_ptr<threepp::Material> outline() const override { return outline_; }

            void sync(const MToonMaterial& m) override {
                const MToonParams& p = m.params;
                const MToonState& s = m.state;
                auto& u = surface_->uniforms;
                u.at("litFactor").setValue(mul(p.litColor, s.colorMul));
                u.at("shadeFactor").setValue(mul(p.shadeColor, s.colorMul));
                u.at("emissiveFactor").setValue(mul(p.emissive, s.colorMul));
                u.at("rimFactor").setValue(mul(p.rimColor, s.colorMul));
                u.at("matcapColor").setValue(mul(p.matcapColor, s.colorMul));
                u.at("uvOffset").setValue(s.uvOffset);
                u.at("uvScale").setValue(s.uvScale);
                u.at("uvRotPhase").setValue(s.uvRotPhase);
                surface_->uniformsNeedUpdate = true;
                if (outline_) {
                    outline_->uniforms.at("outlineColor").setValue(mul(p.outlineColor, s.colorMul));
                    outline_->uniformsNeedUpdate = true;
                }
            }

        private:
            std::shared_ptr<threepp::ShaderMaterial> surface_;
            std::shared_ptr<threepp::ShaderMaterial> outline_;
        };

    }// namespace

    std::unique_ptr<MToonRenderer> createMToonRenderer(const MToonMaterial& m) {
        return std::make_unique<MToonGL>(m);
    }

}// namespace krkrvrm
