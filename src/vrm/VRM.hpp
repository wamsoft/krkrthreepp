#ifndef KRKR_THREEPP_VRM_HPP
#define KRKR_THREEPP_VRM_HPP

// Phase 0 VRM runtime (pure C++, no ncbind).
// See docs/vrm_phase0_design.md. Depends on threepp + infosia/VRM.h + nlohmann.

#include <threepp/objects/Bone.hpp>
#include <threepp/objects/Group.hpp>
#include <threepp/objects/Mesh.hpp>
#include <threepp/math/Quaternion.hpp>
#include <threepp/math/Vector2.hpp>
#include <threepp/math/Vector3.hpp>
#include <threepp/loaders/GLTFLoader.hpp>

#include <cstddef>
#include <filesystem>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

#include "MToon.hpp"

namespace threepp { class Texture; class Material; }

namespace krkrvrm {

    /// VRM メタ情報 (ライセンス/作者等)。Phase0 は主要フィールドのみ。
    struct VRMMeta {
        std::string name;
        std::string version;
        std::vector<std::string> authors;
        std::string licenseUrl;
        std::string copyrightInformation;
    };

    /// Humanoid。Phase0 は raw ボーン (元モデルのボーンそのもの) の名前引きのみ。
    /// normalized/raw の二重リグは Phase1。
    class VRMHumanoid {
    public:
        /// VRM human bone 名 ("hips","spine",...,"leftUpperArm",...) -> 実 Bone。無ければ nullptr。
        [[nodiscard]] std::shared_ptr<threepp::Bone> getRawBoneNode(const std::string& humanBoneName) const;
        [[nodiscard]] bool has(const std::string& humanBoneName) const;
        [[nodiscard]] std::vector<std::string> boneNames() const;
        [[nodiscard]] std::size_t size() const { return rawBones_.size(); }

        // --- normalized rig (Phase1): アニメーション(VRMA)適用のための正規化スケルトン ---
        // 各 human bone に対応する正規化ノード(rest world 回転=identity)を持つ。
        // 正規化ノードの local 回転にポーズを与え、updateRig() で raw ボーンへ転写する。
        [[nodiscard]] std::shared_ptr<threepp::Object3D> getNormalizedBoneNode(const std::string& name) const;
        void resetNormalizedPose();///< 正規化ノードを rest(identity) に戻す
        void updateRig();          ///< 正規化ポーズを raw ボーンへ転写 (hips は位置も転写)
        [[nodiscard]] bool hasRig() const { return static_cast<bool>(rigRoot_); }
        /// 正規化リグ root を平行移動する。updateRig は hips を正規化リグ world 位置へ
        /// 置くため、これでキャラ全体を world 空間で動かせる。
        void setRootOffset(float x, float y, float z) { if (rigRoot_) rigRoot_->position.set(x, y, z); }

        /// 現在の正規化ポーズを rest として記録(素立ち復帰のクロスフェード先)。
        void captureRestPose();
        /// 各正規化ボーンを記録した rest へ slerp(t=1 で rest, 途中でクロスフェード)。
        void blendToRest(float t);

        // --- hips ルートモーション用 ---
        [[nodiscard]] bool hasHips() const { return hasHips_; }
        [[nodiscard]] float hipsRestWorldY() const { return hipsRestWorldY_; }///< raw hips の rest world Y
        [[nodiscard]] threepp::Vector3 hipsRestNormPos() const { return hipsRestNormPos_; }///< 正規化 hips の rest 位置

    private:
        std::unordered_map<std::string, std::shared_ptr<threepp::Bone>> rawBones_;

        struct RigBone {
            std::shared_ptr<threepp::Bone> raw;
            std::shared_ptr<threepp::Object3D> norm;
            threepp::Quaternion rawRestWorldRot;///< raw ボーンの rest world 回転
            std::string parent;                 ///< 親 human bone 名 ("" ならルート)
        };
        std::unordered_map<std::string, RigBone> rig_;
        std::vector<std::string> rigOrder_;///< 親→子の順
        std::shared_ptr<threepp::Group> rigRoot_;
        std::unordered_map<std::string, threepp::Quaternion> restNormPose_;///< rest の正規化姿勢
        bool hasHips_ = false;
        threepp::Vector3 hipsRestNormPos_;///< buildRig 時の正規化 hips 位置 (rest)
        float hipsRestWorldY_ = 0.f;      ///< raw hips の rest world Y (VRMA 高さスケール用)

        void buildRig();///< rawBones_ 確定後・scene の world 行列更新後に呼ぶ
        friend class VRMLoader;
    };

    /// 表情マネージャ (Phase1)。VRM の expression/blendShape を morph target 影響度へ反映する。
    /// Phase1 は morph bind のみ (material color / texture transform bind は Phase2/MToon 後)。
    class VRMExpressionManager {
    public:
        /// 表情ウェイトを設定 (0..1)。実際の反映は VRM::update()。
        void setValue(const std::string& name, float weight);
        [[nodiscard]] float getValue(const std::string& name) const;
        [[nodiscard]] bool has(const std::string& name) const;
        [[nodiscard]] std::vector<std::string> names() const;
        [[nodiscard]] std::size_t size() const { return expressions_.size(); }

        /// 全表情ウェイトを morph target 影響度 + textureTransform へ適用。
        /// override(block/blend) を考慮し、blink/mouth/lookAt グループの表情を抑制する。
        void applyToScene();

        /// lookAt override による抑制係数 (0..1)。VRMLookAt が視線適用量に掛ける。
        [[nodiscard]] float lookAtMultiplier() const { return lookAtMul_; }

        /// textureTransformBind の glTF material index を MToon マテリアルへ解決する
        /// (MToon 材生成後に VRMLoader が呼ぶ)。
        /// matByIdx = glTF material index → その material を使う全 primitive の MToon
        void resolveTexBinds(const std::unordered_map<int, std::vector<std::shared_ptr<MToonMaterial>>>& matByIdx);

    private:
        enum class Override { None, Block, Blend };
        struct MorphBind {
            std::shared_ptr<threepp::Mesh> mesh;
            int index;    ///< morph target index
            float weight; ///< この表情が全開(1.0)のときの目標ウェイト
        };
        // textureTransformBind: 表情ウェイトで材テクスチャの UV offset/scale を動かす(瞳移動等)。
        struct TexBindRaw {///< パース直後 (material は index)
            int matIndex;
            threepp::Vector2 offset{0.f, 0.f};
            threepp::Vector2 scale{1.f, 1.f};
        };
        struct TexBind {///< 解決後
            std::shared_ptr<MToonMaterial> material;
            threepp::Vector2 deltaOffset{0.f, 0.f};///< target.offset - initial(0)
            threepp::Vector2 deltaScale{0.f, 0.f}; ///< target.scale  - initial(1)
        };
        struct Expression {
            std::vector<MorphBind> morphBinds;
            std::vector<TexBindRaw> texBindsRaw;
            std::vector<TexBind> texBinds;
            bool isBinary = false;///< true なら 0.5 閾値で 0/1
            Override overrideBlink = Override::None;
            Override overrideLookAt = Override::None;
            Override overrideMouth = Override::None;
        };
        float lookAtMul_ = 1.f;///< applyToScene が更新する lookAt 抑制係数
        bool hasTexBinds_ = false;///< resolveTexBinds で texBind が1つでもあれば true
        std::unordered_map<std::string, Expression> expressions_;
        std::unordered_map<std::string, float> values_;
        friend class VRMLoader;
        friend class VRMLookAt;
    };

    /// 視線 (Phase1)。bone 方式のみ (leftEye/rightEye を回転)。expression 方式は今後。
    /// target(ワールド座標) を設定すると update() で頭からの方向を eye ボーンに反映する。
    class VRMLookAt {
    public:
        void setTarget(float x, float y, float z);///< ワールド座標の注視点
        void clearTarget();                       ///< 追従解除し eye を rest に戻す
        [[nodiscard]] bool hasTarget() const { return hasTarget_; }
        [[nodiscard]] bool valid() const {
            if (!head_) return false;
            return expressionMode_ ? (exprMgr_ != nullptr) : (leftEye_ || rightEye_);
        }
        void update();
        /// load 後(rest ポーズ・world 行列確定後・+Z 正面正規化後)に呼び、
        /// head の rest world 回転を捕捉する。視線空間の基準として使う。
        void captureRest();

    private:
        std::shared_ptr<threepp::Bone> head_, leftEye_, rightEye_;
        threepp::Vector3 offset_{0.f, 0.f, 0.f};   ///< 頭ボーンからの目位置オフセット(両目の間=基準点)
        threepp::Quaternion leftRest_, rightRest_; ///< eye ボーンの rest 回転
        threepp::Quaternion restHeadWorldQuat_{};  ///< rest 時 head world 回転(視線空間の基準)
        bool restCaptured_ = false;
        float inMaxH_ = 90.f, inMaxV_ = 90.f;      ///< 入力角の最大 (deg)
        float outH_ = 10.f, outVUp_ = 10.f, outVDown_ = 10.f;///< 出力スケール (bone=deg / expr=weight)
        threepp::Vector3 target_{0.f, 0.f, 0.f};
        bool hasTarget_ = false;
        // expression 方式 (type=="expression"): eye ボーンでなく lookLeft/Right/Up/Down 表情を駆動。
        // その表情に付いた textureTransformBind が瞳のテクスチャ UV を動かす。
        bool expressionMode_ = false;
        VRMExpressionManager* exprMgr_ = nullptr;
        friend class VRMLoader;
    };

    class VRMAnimation;// 前方宣言 (定義は下方)

    // === VRMC_springBone (揺れもの物理: 髪/服/しっぽ等) ==========================
    /// コライダー (球 or カプセル)。node のワールド行列 + offset に配置される。
    struct VRMSpringCollider {
        std::shared_ptr<threepp::Object3D> node;
        threepp::Vector3 offset{0.f, 0.f, 0.f};
        float radius = 0.f;
        bool capsule = false;
        threepp::Vector3 tail{0.f, 0.f, 0.f};///< capsule の他端 offset
    };

    /// spring joint (揺れボーン1個)。three-vrm の物理に準拠。
    struct VRMSpringJoint {
        std::shared_ptr<threepp::Object3D> bone;
        std::shared_ptr<threepp::Object3D> child;///< 無ければ nullptr (仮想 tail=7cm)
        std::shared_ptr<threepp::Object3D> center;///< center 空間の基準ノード (nullptr=world)
        float hitRadius = 0.f, stiffness = 1.f, gravityPower = 0.f, dragForce = 0.4f;
        threepp::Vector3 gravityDir{0.f, -1.f, 0.f};
        std::vector<int> colliderGroupIndices;///< この joint が衝突判定するグループ

        // 状態 (setInitState で初期化)
        threepp::Vector3 currentTail, prevTail, boneAxis, initialLocalChildPosition;
        threepp::Quaternion initialLocalRotation;
        threepp::Matrix4 initialLocalMatrix;
        float worldSpaceBoneLength = 0.f;
    };

    /// spring bone マネージャ。joints はチェーン順(親→子)に格納する。
    class VRMSpringBoneManager {
    public:
        std::vector<VRMSpringCollider> colliders;
        std::vector<std::vector<int>> colliderGroups;///< group -> collider index list
        std::vector<VRMSpringJoint> joints;
        /// コライダー半径の一律スケール (既定 1.0=忠実)。VRoid 系はコライダーが体にタイトで
        /// 胴体側面が手薄なため、>1 にすると髪が服に埋まりにくくなる (opt-in)。
        float colliderScale = 1.0f;

        [[nodiscard]] bool empty() const { return joints.empty(); }
        void setInitState();///< rest ポーズ(world 行列更新後)で捕捉
        void update(float dt);
        /// 揺れを止めて現在の姿勢で静止状態から再開する (ロード直後・服装替え・
        /// 大きな姿勢変更・セーブ復元の後に呼ぶ)。root は world 行列更新用。
        void reset(threepp::Object3D* root);
    private:
        void updateJoint(VRMSpringJoint& j, float dt);
        void collide(const VRMSpringJoint& j, threepp::Vector3& tail, const threepp::Vector3& head);
    };

    /// VRMC_node_constraint (roll / aim / rotation)。あるノードが別ノード(source)の
    /// 回転や向きを追従する。ツイスト/ロールボーン等に使われる。humanoid rig 転写後・
    /// 描画前に update() で適用する。式は three-vrm 実装に準拠。
    struct VRMNodeConstraint {
        enum class Type { Roll, Aim, Rotation };
        Type type = Type::Roll;
        std::shared_ptr<threepp::Object3D> dst;///< 制約を受けるノード
        std::shared_ptr<threepp::Object3D> src;///< 参照元ノード
        float weight = 1.0f;
        threepp::Vector3 axis{1.f, 0.f, 0.f};  ///< roll軸 / aim軸 (単位)

        // rest 状態 (setInitState で rest ポーズ時に捕捉)
        threepp::Quaternion dstRest;
        threepp::Quaternion invDstRest;
        threepp::Quaternion invSrcRest;
        threepp::Quaternion invSrcRestMulDstRest;

        void setInitState();///< rest ポーズ(ロード直後)で呼ぶ
        void update();      ///< 毎フレーム (src が更新済みの状態で呼ぶ)
    };

    /// VRM モデル 1 体。scene + humanoid(raw) + meta + expressionManager + lookAt。
    /// Phase2+ で springBoneManager を追加。
    class VRM {
    public:
        std::shared_ptr<threepp::Group> scene;///< GLTFResult.scene をそのまま。Scene に add して描画する
        VRMHumanoid humanoid;

        /// キャラ全体を world 空間で平行移動する。scene root だけでは rig が hips を
        /// 正規化リグ(原点)基準へ置くため動かないので、正規化リグ root も揃えて動かす。
        void setOffset(float x, float y, float z) {
            if (scene) scene->position.set(x, y, z);
            humanoid.setRootOffset(x, y, z);
        }
        void captureRestPose() { humanoid.captureRestPose(); }
        void blendToRest(float t) { humanoid.blendToRest(t); }

        // --- 生モーフ(ブレンドシェイプ)を名前で直接指定する層 ---
        // 表情(expression)より下の階層。update() で expression 適用の後に override 適用する。
        void setMorph(const std::string& name, float weight);   // 名前で個別モーフを設定
        void clearMorphs();                                     // 生モーフ指定を全解除(影響度も 0 へ)
        [[nodiscard]] std::size_t morphCount() const { return morphNames_.size(); }
        [[nodiscard]] std::string morphName(std::size_t i) const {
            return i < morphNames_.size() ? morphNames_[i] : std::string();
        }
        std::vector<std::string> morphNames_;   ///< 列挙用(短名)
        std::unordered_map<std::string, std::vector<std::pair<std::shared_ptr<threepp::Mesh>, int>>> morphMap_;
        std::unordered_map<std::string, float> rawMorphs_;   ///< override 指定
        void applyRawMorphs();   ///< expression 適用の後に呼ぶ
        VRMExpressionManager expressionManager;
        VRMLookAt lookAt;
        VRMMeta meta;
        std::vector<VRMNodeConstraint> constraints;///< VRMC_node_constraint (dependency 順)
        VRMSpringBoneManager springBone;           ///< VRMC_springBone (揺れもの)
        /// テクスチャの寿命保持 (MToon の params が持つ分とは別に、読み込み時に使ったもの)。
        std::vector<std::shared_ptr<threepp::Texture>> keepAliveTextures;

        /// MToon マテリアル (primitive 単位)。描画に依存しない定義 + 描画部の実体 (MToon.hpp)。
        std::vector<std::shared_ptr<MToonMaterial>> mtoonMaterials;
        /// threepp のマテリアル (surface / outline) から、それを持つ MToon を引く。無ければ nullptr
        [[nodiscard]] MToonMaterial* findMToon(const threepp::Material* m) const;

        /// MToon UV アニメーション (スクロール/回転)。update(dt) で uvOffset/uvRotPhase を更新。
        struct UVAnim {
            std::shared_ptr<MToonMaterial> material;
            float scrollX = 0.f, scrollY = 0.f, rotSpeed = 0.f;
        };
        std::vector<UVAnim> uvAnims;
        float uvAnimTime = 0.f;

        /// 毎フレーム更新 (ポーズ + 制約 + 表情 + 視線 + springBone)。
        /// deltaSec は springBone 物理積分に使う (0 だと揺れは止まる)。
        void update(float deltaSec = 0.0f);

        /// VRMC_node_constraint を全て適用 (humanoid rig 転写後・描画前)。
        void updateConstraints();

        /// springBone コライダー半径の一律スケール (既定 1.0)。VRoid 系で胴体側面が手薄で
        /// 髪が服に埋まる場合、1.2〜1.4 程度にすると改善する (opt-in、標準外)。
        void setColliderScale(float s) { springBone.colliderScale = s; }
        [[nodiscard]] float getColliderScale() const { return springBone.colliderScale; }
        /// 揺れものを現在の姿勢で静止させる (VRMSpringBoneManager::reset)。
        void resetSpringBones() { springBone.reset(scene.get()); }

        // --- マテリアル (glTF の material 単位) ---
        // 表示切替 (服の部品差分) と乗算色 (色替え・全体の暗さ)。
        // 実効色 = 元の色 × setMaterialColor の色 × setTint の色。
        struct MaterialEntry {
            std::string name;                                   ///< glTF material.name
            std::vector<std::shared_ptr<threepp::Mesh>> meshes; ///< この material を使う primitive
            threepp::Vector3 color{1.f, 1.f, 1.f};              ///< setMaterialColor の乗算色
            bool visible = true;
            std::vector<MToonMaterial*> mtoons;                 ///< 乗算色を掛ける MToon (mtoonMaterials が所有)
        };
        std::vector<MaterialEntry> materials_;
        threepp::Vector3 tint_{1.f, 1.f, 1.f};
        [[nodiscard]] std::size_t materialCount() const { return materials_.size(); }
        [[nodiscard]] std::string materialName(std::size_t i) const {
            return i < materials_.size() ? materials_[i].name : std::string();
        }
        /// name は完全一致を優先し、無ければ部分一致した全 material に適用。戻り値=適用数
        int setMaterialVisible(const std::string& name, bool visible);
        [[nodiscard]] bool getMaterialVisible(const std::string& name) const;
        int setMaterialColor(const std::string& name, float r, float g, float b);
        void setTint(float r, float g, float b);
        /// buildVRM の最後に呼ぶ。prims = (glTF material index, primitive mesh) の組。
        void collectMaterials(const std::vector<std::string>& gltfMaterialNames,
                              const std::vector<std::pair<int, std::shared_ptr<threepp::Mesh>>>& prims);
        void applyColors();

        /// VRM アニメーションを時刻 time(sec) で正規化ボーンへ適用する。
        /// 適用後 update() を呼ぶと raw へ転写される (update 内で updateRig)。
        // blend<1 のとき、各ボーンを現在姿勢から anim の姿勢へ slerp(クロスフェード)。
        void applyAnimation(const VRMAnimation& anim, float time, float blend = 1.f);
    };

    /// VRM ローダ。threepp GLTFLoader で読み、生 glTF JSON の VRMC_vrm 拡張を解釈して VRM を組む。
    class VRMLoader {
    public:
        /// 失敗時、または VRMC_vrm 拡張が無い場合は nullptr を返す (VRM 0.x は Phase3)。
        std::shared_ptr<VRM> load(const std::filesystem::path& path);
        /// メモリ上の VRM(GLB) バイト列から読む。吉里吉里ストリーム/アーカイブ経由用。
        std::shared_ptr<VRM> loadFromMemory(const unsigned char* data, std::size_t size);

    private:
        /// GLTFResult を VRM として解釈する共通処理 (load / loadFromMemory 兼用)。
        std::shared_ptr<VRM> buildVRM(std::optional<threepp::GLTFResult>& result,
                                      const std::string& srcLabel);
    };

    /// VRM アニメーション (.vrma / VRMC_vrm_animation)。モデル非依存のボーン回転トラック集合。
    /// Phase1 はヒューマノイドボーンの rotation のみ (hips translation / 表情 / 視線トラックは今後)。
    class VRMAnimation {
    public:
        [[nodiscard]] float duration() const { return duration_; }
        [[nodiscard]] std::size_t boneTrackCount() const { return boneRotations_.size(); }
        [[nodiscard]] bool has(const std::string& boneName) const { return boneRotations_.count(boneName) > 0; }

        [[nodiscard]] bool hasHipsTranslation() const { return hasHips_; }
        [[nodiscard]] std::size_t expressionTrackCount() const { return expressionTracks_.size(); }

    private:
        struct RotTrack {
            std::vector<float> times; ///< キー時刻 (sec)
            std::vector<float> values;///< クォータニオン xyzw を各キー分 (times.size()*4)
        };
        struct VecTrack {
            std::vector<float> times; ///< キー時刻 (sec)
            std::vector<float> values;///< xyz を各キー分 (times.size()*3)
        };
        struct ScalarTrack {
            std::vector<float> times;
            std::vector<float> values;///< 1 キー 1 値
        };
        std::unordered_map<std::string, RotTrack> boneRotations_;
        // hips ルートモーション: 正規化空間での hips 位置トラック (VRMA ローカル)
        bool hasHips_ = false;
        VecTrack hipsTranslation_;
        float vrmaHipsRestY_ = 0.f;      ///< VRMA の hips rest world Y (高さスケール用)
        threepp::Vector3 vrmaHipsRest_;  ///< VRMA hips ノードの rest ローカル位置 (offset 基準)
        // 表情トラック: 表情名 -> ウェイト時系列 (VRMA node.translation.x を採用)
        std::unordered_map<std::string, ScalarTrack> expressionTracks_;
        float duration_ = 0.f;
        friend class VRMAnimationLoader;
        friend class VRM;
    };

    class VRMAnimationLoader {
    public:
        /// .vrma を読み込む。VRMC_vrm_animation が無ければ nullptr。
        std::shared_ptr<VRMAnimation> load(const std::filesystem::path& path);
        /// メモリ上の .vrma(GLB) バイト列から読む。吉里吉里ストリーム/アーカイブ経由用。
        std::shared_ptr<VRMAnimation> loadFromMemory(const unsigned char* data, std::size_t size);

    private:
        std::shared_ptr<VRMAnimation> buildVRMA(std::optional<threepp::GLTFResult>& result,
                                                const std::string& srcLabel);
    };

    // pose シーケンスを VRMA(.gltf JSON + base64 バッファ)文字列に書き出す。
    // times[k]=キー時刻(秒), boneNames[b]=ボーン名, quats[b]=各キーの [x,y,z,w] 平坦列(size=times*4)。
    // hipsPos(任意, 空=ルートモーション無し)=各キーの hips rest からのオフセット [x,y,z] 平坦列
    // (size=times*3)。非空なら hips ノードに translation チャンネルを追加する。
    // exprNames(任意)=表情名列。exprWeights[e]=各キーの weight 平坦列(size=times)。非空なら
    // VRMC_vrm_animation.expressions + 表情ノードの translation.x=weight チャンネルを追加する。
    std::string buildVRMAGltf(const std::vector<float>& times,
                              const std::vector<std::string>& boneNames,
                              const std::vector<std::vector<float>>& quats,
                              const std::vector<float>& hipsPos = {},
                              const std::vector<std::string>& exprNames = {},
                              const std::vector<std::vector<float>>& exprWeights = {});

}// namespace krkrvrm

#endif// KRKR_THREEPP_VRM_HPP
