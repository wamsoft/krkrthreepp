# VRM 対応状況

krkrthreepp の VRM 実装が three-vrm / VRM 仕様のどこまで対応しているかの詳細一覧。
凡例: ✅ 対応 / ⚠️ 部分対応・近似 / ❌ 未対応。

- 実装: `src/vrm/VRM.cpp` `src/vrm/VRM.hpp`、TJS バインド: `src/main.cpp`、擬似コード API: `manual.tjs`
- 参照実装: three-vrm (`D:\test\three-vrm`)、VRM 仕様サンプル (vrm-c/vrm-specification)
- 検証: 実機 (krkrz64 + REPL) で確認済みのものは「実機✓」と記載

---

## 総括

VRM 0.x / 1.0 の**読込・humanoid・表情・視線・アニメ(VRMA)・揺れ物・制約・MToon**が
一通り動作する。同一モデルの 0.x / 1.0 両版がほぼ同一に描画されることを確認済み。
未対応の主なものは FirstPerson / VRMUtils / materialColorBind / scene ライティング。

---

## 読み込み (Loading)

| 項目 | 状況 | 備考 |
|---|---|---|
| VRM 0.x (`VRM` 拡張) | ✅ | 180°Y 回転で +Z 正面へ正規化 |
| VRM 1.0 (`VRMC_vrm`) | ✅ | |
| GLB / glTF | ✅ | マジックバイト "glTF" 判定(.vrm 拡張子対応, threepp fork) |
| メモリ/バイト列ロード | ✅ | `loadFromMemory` |
| 吉里吉里ストレージ/アーカイブ | ✅ | `loadStorage` (TVPCreateStream→memory) |
| sparse アクセサ (morph) | ✅ | threepp fork。表情 morph が sparse を使うため必須 |
| 全テクスチャ eager ロード | ✅ | 未参照テクスチャ(matcap 等)も解決(threepp fork) |

## Humanoid

| 項目 | 状況 | 備考 |
|---|---|---|
| raw ボーン名前引き | ✅ | `getBoneNode` |
| 正規化リグ + リタゲ | ✅ | rest world 回転を identity 化した正規化スケルトン |
| hips ルートモーション | ✅ | 正規化 hips の位置も raw へ転写 |
| 指ボーン | ✅ | rig 対象 (2026-10-09)。VRMA・ポーズの指が反映される。0.x の親指は 1.0 名へ読み替え (Proximal→Metacarpal / Intermediate→Proximal) |
| pose get/set | ⚠️ | 最小(正規化ノードへの直接アクセスのみ) |

## 表情 (Expression / BlendShape)

| 項目 | 状況 | 備考 |
|---|---|---|
| morph target bind | ✅ | preset + custom。**MeshToonMaterial に morph mixin 追加で描画反映**(threepp fork) |
| isBinary | ✅ | 0.5 閾値 |
| override (block/blend) | ✅ | blink/mouth/lookAt グループ抑制。実機✓(block) |
| isBinary × override 相互作用 | ✅ | override 側=binary 値使用、被 override かつ isBinary=effect>0 で完全抑制(spec 準拠) |
| textureTransformBind | ✅ | 材テクスチャ UV offset/scale を weight で駆動(瞳移動)。実機✓(seed) |
| materialColorBind | ❌ | 検証アセット無し(手元 VRM は全て morph 表情)。VroidStudio 標準出力では付かない |
| material 単位の表示切替・乗算色 | ✅ | 標準外。`setMaterialVisible` / `setMaterialColor` / `setTint` (2026-10-09)。服の部品差分・色替え・全体の暗さ用 |

## 視線 (LookAt)

| 項目 | 状況 | 備考 |
|---|---|---|
| bone 方式 | ✅ | leftEye/rightEye を回転 |
| expression 方式 | ✅ | lookLeft/Right/Up/Down 表情を rangeMap で駆動→textureTransformBind で瞳移動。実機✓(seed) |
| rangeMap (Horizontal/Vertical) | ✅ | Outer レンジのみ(Inner は Outer で近似) |
| lookAt applier の world/head 空間 | ✅ | head ローカル空間で yaw/pitch 算出 |

## アニメーション (VRMA / VRMC_vrm_animation)

| 項目 | 状況 | 備考 |
|---|---|---|
| humanoid ボーン回転トラック | ✅ | nlerp 補間。**rest が単位回転でない VRMA (Blender の VRM Add-on 出力) は three-vrm と同じく 親 rest ワールド回転 × q × 自 rest ワールド回転⁻¹ で正規化** (2026-10-09。未対応時は Hips が 82° 倒れていた) |
| hips translation (ルートモーション) | ✅ | 高さスケール補正 + offset 方式。親のワールド行列で写してから適用。実機✓ |
| expression トラック | ⚠️ | パース・適用実装済。**顔トラック付き VRMA が手元に無く未検証** |
| lookAt トラック | ❌ | 未実装(rotation → 視線) |

## 揺れ物 (SpringBone)

| 項目 | 状況 | 備考 |
|---|---|---|
| 1.0 VRMC_springBone | ✅ | 慣性+剛性+重力→長さ拘束→衝突→回転(three-vrm 準拠) |
| 0.x secondaryAnimation | ✅ | boneGroups から joint チェーン再帰構築。実機✓ |
| 球 / カプセルコライダー | ✅ | |
| colliderGroups | ✅ | |
| center 空間 | ✅ | tail を center ローカルで保持、慣性を center 空間で計算(three-vrm 準拠) |
| コライダー半径スケール | ✅ | opt-in・標準外(`setColliderScale`)。VRoid の胴体側面手薄対策 |
| リセット | ✅ | `resetSpringBones()` で現在の姿勢のまま静止させる (2026-10-09) |
| VRM0.x のメッシュ衝突 | ❌ | VRM 仕様に無し(コライダーは球/カプセルのみ) |

## 制約 (VRMC_node_constraint)

| 項目 | 状況 | 備考 |
|---|---|---|
| roll / aim / rotation | ✅ | three-vrm 式に準拠。依存順 topo ソート。実機✓(ツイストボーン) |

## MToon (VRMC_materials_mtoon)

独自の lights 対応 ShaderMaterial で実装(MeshToonMaterial 近似は廃止)。

| 項目 | 状況 | 備考 |
|---|---|---|
| lit / shade トゥーン陰影 | ✅ | shadingShift/shadingToony の linearstep ランプ(three-vrm 準拠) |
| 0.x _ShadeShift/_ShadeToony 変換 | ✅ | three-vrm VRMMaterialsV0CompatPlugin と同一式 |
| shadeMultiplyTexture | ✅ | baseColorTexture 共有(VRM 一般ケース) |
| normalMap | ✅ | tangent 無し向けに画面微分で接空間構築(perturbNormal) |
| emissive / emissiveMap | ✅ | |
| parametric rim | ✅ | フレネルリム(シェーダ統合) |
| matcap (_SphereAdd / matcapTexture) | ✅ | viewDir 相対の球 UV(three-vrm 準拠)。実機✓ |
| 輪郭線 outline | ✅ | 反転ハル。同一メッシュ 2 マテリアル+geometry group、オブジェクト空間オフセット、alpha discard。実機✓ |
| UV アニメーション (scroll/rotation) | ✅ | 回転→scroll 順(three-vrm 準拠)。実機✓(uvtest) |
| cutout / transparent (α) | ✅ | 0.x は `_BlendMode`、1.0 は glTF alphaMode。不透明材は α=1 固定 |
| rimMultiplyTexture | ❌ | 検証モデル未使用 |
| shadingShiftTexture | ❌ | 同上 |
| rimLightingMix / outlineLightingMix | ❌ | 多くのモデルで 0。未対応 |
| **シーンライティング** | ⚠️ | **固定カメラ相対キーライト**(scene の Directional/Ambient 非使用)。three-vrm 厳密一致には強度/π/色空間の整合が必要=高リスク。キャラビューアとしては妥当 |

## メタ情報 (Meta)

| 項目 | 状況 | 備考 |
|---|---|---|
| name / version / authors / licenseUrl | ⚠️ | 主要フィールドのみ(`getMetaName` 等) |
| thumbnail | ❌ | |
| ライセンス全項目 | ❌ | |

## その他

| 項目 | 状況 | 備考 |
|---|---|---|
| FirstPerson (一人称/三人称メッシュ注釈) | ❌ | 三人称ビューアでは頭を隠す程度で優先度低 |
| VRMUtils (dispose / skeleton 結合 等) | ❌ | 非視覚ユーティリティ |

## 描画基盤 (three-vrm には不要な吉里吉里/GLES 連携)

| 項目 | 状況 | 備考 |
|---|---|---|
| GLES(ANGLE) 上で threepp 描画 | ✅ | glad を GLES 化、捕捉 FBO へ描画、シェーダ 300 es |
| MSAA (縁 AA) | ✅ | `setSampleCount`。内部マルチサンプル FBO→resolve |
| premultiplied 縁補正 | ✅ | gles.dll `unpremultiply`(opt-in) |
| 吉里吉里レイヤ合成 | ✅ | dest.type=ltAlpha |
| SDL_GPU (GPU モード) 版の描画 | 🟡 | 試作 (2026-12-01): `Threepp.GPURenderer` (`src/gpu/`)。MToon・輪郭線・スキニング・モーフ・表情の UV 移動・乗算色。MToon 以外は固定ライトの簡易表示。下記 |

### GPU モード対応の方針 (2026-11-27 決定)

本体の GPU モード (`KRKRZ_CANVAS_GPU`、家庭用ゲーム機を含む) でも VRM を表示する。threepp の中核と
VRM ランタイムは共通のまま、VRM / glTF 表示に絞った描画部を SDL_GPU で別に書く (threepp の
`GLRenderer` や threepp 本体の Vulkan / WebGPU 描画は使わない)。着手は本体がプラグインへ GPU を
渡す口を決めてから。SSOT = 本体 `doc/CanvasGPU.md` «krkrthreepp (VRM) の GPU 版»。

GL 版の開発で今から守ること:

- `src/vrm/` から GL を直接呼ばない (GL の呼び出しは描画部とバインド層 `src/main.cpp` に閉じる)
- MToon は «マテリアルの定義 (パラメーター)» と «GLSL の実装» を分けておく
  (2026-11-28 に分離済み: 定義 = `src/vrm/MToon.hpp` の `MToonMaterial` (`MToonParams` + 実行中の値
  `MToonState`)、GL 版 = `src/vrm/MToonGL.cpp`。VRM ランタイムは uniform を名前で触らず、
  `state` を書いて `sync()` する。分離前後で 9 通りの描画 (VRM 0.x / 1.0・表情の UV 移動・
  UV アニメーション・乗算色・輪郭線) がバイト一致することを確認)

GL 抜きのビルド (2026-11-30 確認): threepp (fork) の `THREEPP_WITH_GL=OFF` で GLRenderer・`renderers/gl`・
canvas・glad と GL 前提の部品 (CubeCamera / LidarSensor / Reflector / RendererFactory) を外せる
(`THREEPP_NO_GL` が公開定義される)。`test/nogl/` は GL 抜き threepp + VRM ランタイム + GL を使わない仮の
MToon 描画部をリンクする単独の CMake プロジェクトで、Windows では VRM 0.x / 1.0 を読んで 120 フレーム
動かし、表情の UV 移動が描画部の `sync()` まで届くことを確認した。家庭用ゲーム機 2 機種の
ツールチェーンでもビルドが通る (1 機種は実行ファイルまでリンク、もう 1 機種はアプリ側が用意する
メモリ確保とエントリポイント以外は解決)。家庭用ゲーム機向けの注意:

- threepp は `dynamic_cast` / `std::any` を使うので RTTI (`-frtti`) が要る (ツールチェーン既定が
  `-fno-rtti` のことがある)
- `std::filesystem` の操作関数 (`exists` 等) を持たない標準ライブラリがある。threepp の CMake が
  判定し、無ければ `FileSystemCompat.hpp` の代用 (`ifstream` で存在確認) を使う。VRM はメモリから
  読むので影響しない

プラグインの GL 抜きビルド (2026-12-02): CMake の `KRKRTHREEPP_GL` (本体が `KRKRZ_USE_OPENGL=OFF` のとき
既定 OFF) を OFF にすると、threepp を `THREEPP_WITH_GL=OFF` でビルドし、`Threepp.GLRenderer` と `Reflector` を
出さず、MToon の実体は GL を使わない `src/vrm/MToonNoGL.cpp` になる (GPU 版の描画部は `params` / `state` を
直接読むので、threepp のマテリアルは透明・不透明度・面の向き・モーフの設定だけを運ぶ)。GL の無い本体
(家庭用ゲーム機、Windows の GPU モード専用ビルド) ではこれで GPU 版だけのプラグインになる。

- Windows の GPU モード専用ビルドで、GL 込みと GL 抜きのプラグインの GPU 描画 5 通り (VRM 0.x / 1.0・
  表情・輪郭線) がバイト一致
- 家庭用ゲーム機 (PS5) の本体へ静的プラグインとして組み込み、実機で表示を確認 (2026-12-02)。シェーダーは
  機種専用形式のパックがビルド時に作られ、デバイスは PRIVATE で描く。VRM 0.x / 1.0・表情・輪郭線の 3 通りを
  `GLCompositor.capture` で読み戻し、Windows (Vulkan) と 4 画素おきに比べて 25600 点中の差は縁の 1〜4 点だけ
- 静的リンクでは他のライブラリと名前がぶつかりうる: threepp の stb_image は `STB_IMAGE_STATIC` で
  `ImageLoader.cpp` の中に閉じた (`RGBELoader.cpp` はラッパー経由)。同じく stb_image を抱える別の
  静的プラグインと同居したときに重複定義になっていた

### SDL_GPU 版の描画部 (2026-12-01 試作)

`src/gpu/VRMGpuRenderer.{hpp,cpp}` (`krkrvrm::GpuRenderer`、吉里吉里に依存しない) が SDL_GPU で描き、
`src/main.cpp` の `Threepp.GPURenderer` が本体の «プラグインへ GPU を渡す口» で描画先とコマンドバッファを
借りて渡す。CMake の `KRKRTHREEPP_GPU` (SDL3 を使う本体の中でビルドするとき既定 ON) で組み込み、GL 版と
同じ DLL に両方が入る (GPU モードでない本体では `Threepp.GPURenderer.isAvailable()` が false)。

- 呼び方は `GLRenderer` と同じ: `GLCompositor.capture` のコールバックの中で `onBeginScene` / `render(scene, camera)` /
  `onEndScene` (前後は何もしない)。Texture / Offscreen へ直接描く `renderTo(target, scene, camera)` もある。
  `setClearColor` / `autoClear` / `setSampleCount` (MSAA。`autoClear` が false のときは使わない)、確認用に
  `drawCount` / `meshCount` / `lastError` / `statsText` (CPU 時間と転送量)。`data/viewer.tjs` は GPU モードなら自動でこちらを使う
- 描くもの: MToon (`findMToon` でメッシュのマテリアルから `MToonMaterial` を引き、`params` / `state` を
  シェーダーへ渡す。GL 版 `MToonGL.cpp` と同じ計算・同じ固定キーライト) と輪郭線 (反転ハル)。
  スキニングは `bindMatrixInverse * boneMatrix * bindMatrix` をストレージバッファで渡す。モーフは
  全ターゲットの差分 (位置・法線) を初回だけストレージバッファへ転送し、毎フレームは重みの大きい順に
  最大 32 個の (番号, 重み) を uniform で渡して頂点シェーダーで足す。不透明 → 半透明 (奥から) の順。
  頂点・インデックス・テクスチャは初回だけ転送し、毎フレームの転送は骨の行列だけ (転送用バッファは使い回す)
- MToon 以外のマテリアルは色・map・emissive だけの簡易表示 (固定ライト。MeshBasicMaterial は陰影なし)。
  metalness / roughness は見ないので、metallic が高い PBR 材は GL 版 (物理ベースで暗く出る) より明るく出る。
  map の UV 変換 (glTF の KHR_texture_transform の offset / scale) は反映する (2026-12-04。回転は未対応)。
  シーンのライト・PBR (metalness / roughness)・影・環境マップは使わない
- シェーダーは `src/gpu/shaders/` の `#version 450` を gpushaderc.py で SPIR-V / DXIL のパック
  (`VRMGpuShaders.inc` / `VRMGpuShadersDXIL.inc`) にしたもの。作り直し方は `CMakeLists.txt` のコメント。
  機種専用形式 (SDL_GPU の PRIVATE。PS5 等) のパックは、本体の組み込みシェーダーと同じく機種側のビルドが作る:
  CMake の `KRKRTHREEPP_GPU_PRIVATE_VS_CMD` / `KRKRTHREEPP_GPU_PRIVATE_FS_CMD` に機種のコンパイラのコマンド
  (gpushaderc.py の `--hlsl-compile-vs` / `-fs` と同じ書式) を渡すと、ビルド時に `VRMGpuShadersPrivate.inc` を
  作って組み込み (`KRKRTHREEPP_GPU_PRIVATE`)、デバイスが PRIVATE を受け付けるときはそれを使う。本体を
  krkrz_dev の配置 (`src/core`) 以外に置くビルドは `KRKRTHREEPP_GPUSHADERC` で gpushaderc.py の場所も渡す。
  骨の行列はストレージバッファを `vec4` の配列として読む (機種のコンパイラが spirv-cross の出す行列の
  `asfloat` を受け付けないため。メモリの並びは `mat4` の配列と同じ)
- 確認 (Windows、GPU モードの本体): 分離確認と同じ 9 通り (VRM 0.x / 1.0・表情・乗算色・90 フレームの
  アニメーション) を GL 版と並べて見比べ、MToon の部分は同じ見た目。表情の UV 移動 (背中側の
  画面の顔) と VRMA のアニメーション付きの viewer も確認。Vulkan と D3D12 の結果は画素差 1 以内。
  GPU の描画部を組み込んだ GL 版の DLL で、GL 版の 9 通りが変更前とバイト一致
- `renderTo` (2026-12-02 確認): GPUDrawDevice の `onDraw` で Offscreen へ `renderTo` → `drawTexture` で
  画面へ出す形で、`render` (capture 経由) と GL 版と同じ画になる
- 速度 (2026-12-02、Windows Vulkan、800x800・MSAA 4・vsync 無し・表情とアニメーション付きの VRM 1 体、
  1000 フレームの平均): GPUDrawDevice の `onDraw` の中で直接 `render` ≈ 700 fps (render の CPU 時間
  ≈ 0.85 ms)、Offscreen へ `renderTo` ≈ 650 fps、`GLCompositor.capture` (読み戻し) ≈ 220 fps。GL 版は
  それぞれ ≈ 900 / 960 / 440 fps。CPU 時間の大半は描画の記録 (21 回で約 0.45 ms)。D3D12 は直接で ≈ 650 fps。
  毎フレーム動かす表示は capture ではなく直接か Offscreen の形を使う
- 速度の見直し (2026-12-03): 上の CPU 時間の大半は、本体が SDL_GPU のデバイスを Release でもデバッグモードで
  作っていた (SDL の既定が有効) ための検証レイヤーだった。本体側で直したあと、同じ条件 (seed.vrm・31 回の描画) で
  直接 ≈ 2200 fps (render の CPU 時間 ≈ 0.15 ms: 用意 0.08 / 転送 0.02 / 記録 0.06)、Offscreen ≈ 2100 fps、
  capture ≈ 190 fps (読み戻しが律速)。描画部でも、不透明の描画を同じパイプラインごとにまとめる (表面と輪郭線が
  交互だと SDL_GPU がリソースの組を描画ごとに作り直す) のと、同じインデックスバッファを付け直さないようにした
  (画は変更前とバイト一致)
- 家庭用ゲーム機・Steam Deck での速度 (2026-12-03、vsync 有りで 60 fps に張り付く。render の CPU 時間):
  PS5 (1920x1080) ≈ 0.18 ms、Steam Deck (640x640、MSAA 4) ≈ 0.40 ms、もう 1 機種 (640x640) ≈ 0.9 ms。どれも余裕がある
- 家庭用ゲーム機 2 機種のツールチェーンで描画部 (`VRMGpuRenderer.cpp`) のコンパイルを確認 (2026-12-02。
  リンク・実機は未確認)。SPIR-V を使う機種は今のパックのまま、PRIVATE の機種は上の機種専用形式のパック
  (機種のコンパイラで 2 組とも変換できることと、それを組み込んだ描画部のコンパイルまで確認)
- 家庭用ゲーム機 (PS5) の本体へ組み込み (静的プラグイン・GL 抜き・機種専用形式のシェーダー)、実機で
  Windows と同じ画になることを確認 (2026-12-02。上の «プラグインの GL 抜きビルド»)
- もう 1 機種 (Vulkan・SPIR-V) の本体へも静的プラグインとして組み込み (シェーダーは今の SPIR-V のパックのまま)、
  実機で 3 通りが Windows と同じ画になることを確認 (2026-12-03。縮小 160x160 で差は縁の 1〜3 点。render の CPU 時間 ≈ 0.9 ms、
  vsync で 60 fps)
- Linux: GPU モードの本体 (`-DKRKRZ_CANVAS_GPU=ON -DKRKRZ_USE_OPENGL=OFF`) を sniper の Docker 環境でビルドし
  (glibc 2.30 まで・GLIBCXX 依存なし)、Steam Deck の実機で VRM 0.x / 1.0・表情・輪郭線の 3 通りが Windows と
  同じ画になることを確認 (2026-12-03。差は縁の数画素)
- 未対応・未確認: macOS (MSL)、
  materialColorBind、同じ BufferGeometry をモーフの違う複数メッシュで共有する場合

同じ glTF material を複数の primitive が使うとき、textureTransformBind が最後に作った primitive の
MToon にしか効かなかった問題は 2026-11-29 に修正 (material index → 全 primitive の MToon を引くようにした)。

---

## 既知の非対応・今後の候補 (優先度順の目安)

1. **VRMA 顔トラック** — expression トラック検証(顔付き VRMA 入手待ち) + lookAt トラック実装
2. **materialColorBind** — 実装は three-vrm `VRMExpressionMaterialColorBind` 参照で可能。検証アセット待ち
3. **シーンライティング** — 固定ライト→scene ライト。高リスク大工事
4. **MToon 細部** — rimMultiplyTexture / shadingShiftTexture / rimLightingMix / outlineLightingMix
5. **FirstPerson / VRMUtils** — 低優先

## 関連ドキュメント

- 揺れ物コライダーと「髪が服に埋まる」現象: [`vrm_springbone_collider_notes.md`](vrm_springbone_collider_notes.md)
- 初期の実現性調査・Phase0 設計(歴史的資料): [`history/`](history/)
