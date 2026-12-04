// VRM / glTF を SDL_GPU で描く描画部 (VRMGpuRenderer.hpp 参照)
//
// シェーダーは shaders/ の #version 450 GLSL を gpushaderc.py で SPIR-V / DXIL / MSL のパックにしたもの
// (VRMGpuShaders.inc / VRMGpuShadersDXIL.inc / VRMGpuShadersMSL.inc)。作り直し方は CMakeLists.txt のコメント。
// 機種専用形式 (SDL_GPU の PRIVATE) のパックはビルド時に作る (KRKRTHREEPP_GPU_PRIVATE。CMakeLists.txt)。

#include "VRMGpuRenderer.hpp"

#include <SDL3/SDL_timer.h>

#include "GpuShaderPack.h"
#include "VRMGpuShaders.inc"
#include "VRMGpuShadersDXIL.inc"
#include "VRMGpuShadersMSL.inc"
#ifdef KRKRTHREEPP_GPU_PRIVATE
#include "VRMGpuShadersPrivate.inc"
#endif

#include "MToon.hpp"

#include <threepp/cameras/Camera.hpp>
#include <threepp/core/BufferGeometry.hpp>
#include <threepp/materials/MeshBasicMaterial.hpp>
#include <threepp/materials/interfaces.hpp>
#include <threepp/math/Matrix3.hpp>
#include <threepp/math/Matrix4.hpp>
#include <threepp/math/Vector3.hpp>
#include <threepp/objects/Mesh.hpp>
#include <threepp/objects/Skeleton.hpp>
#include <threepp/objects/SkinnedMesh.hpp>
#include <threepp/textures/Texture.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace krkrvrm {

    namespace {

        /// 頂点 (シェーダーの location 0..4 と同じ並び)
        struct Vertex {
            float pos[3];
            float nrm[3];
            float uv[2];
            float skinIndex[4];
            float skinWeight[4];
        };
        static_assert(sizeof(Vertex) == 64, "Vertex layout");

        /// vrm.vert の VSParams (std140)
        struct VSParams {
            float modelView[16];
            float proj[16];
            float normalMat[16];
            float params[4];// x=スキニング y=輪郭線 z=輪郭線の幅
            float morphInfo[4];// x=頂点数 y=効いているモーフの数 z=法線の差分あり
            float morph[64];   // (番号, 重み) x 32
        };
        constexpr int MaxActiveMorphs = 32;

        /// mtoon.frag の FSParams (std140)
        struct MToonFSParams {
            float litFactor[4];
            float shadeFactor[4];
            float emissiveFactor[4];
            float rimFactor[4];
            float matcapColor[4];
            float shading[4];
            float uvXform[4];
            float flags[4];
            float keyLightDir[4];
            float keyLightColor[4];
            float ambientColor[4];
        };

        /// outline.frag の FSParams (std140)
        struct OutlineFSParams {
            float outlineColor[4];
            float flags[4];
        };

        void set4(float* d, float a, float b, float c, float e) {
            d[0] = a;
            d[1] = b;
            d[2] = c;
            d[3] = e;
        }

        enum Program { ProgMToon = 0, ProgOutline = 1, ProgCount };

        /// パイプラインの組み合わせ
        struct PipelineKey {
            Program program;
            SDL_GPUTextureFormat color;
            SDL_GPUSampleCount samples;
            SDL_GPUCullMode cull;
            bool blend;
            bool depthWrite;
            bool depthTest;
            bool operator==(const PipelineKey& o) const {
                return program == o.program && color == o.color && samples == o.samples && cull == o.cull &&
                       blend == o.blend && depthWrite == o.depthWrite && depthTest == o.depthTest;
            }
        };
        struct PipelineKeyHash {
            size_t operator()(const PipelineKey& k) const {
                size_t h = (size_t) k.program;
                h = h * 131 + (size_t) k.color;
                h = h * 131 + (size_t) k.samples;
                h = h * 131 + (size_t) k.cull;
                h = h * 8 + (k.blend ? 4 : 0) + (k.depthWrite ? 2 : 0) + (k.depthTest ? 1 : 0);
                return h;
            }
        };

        /// GL の射影行列 (深度 -1..1) を SDL_GPU (0..1) に直す: z' = 0.5 z + 0.5 w
        void toGpuProjection(const threepp::Matrix4& p, float* out) {
            for (int i = 0; i < 16; i++) out[i] = p.elements[i];
            for (int c = 0; c < 4; c++) out[c * 4 + 2] = 0.5f * p.elements[c * 4 + 2] + 0.5f * p.elements[c * 4 + 3];
        }

        SDL_GPUFilter toFilter(threepp::Filter f) {
            switch (f) {
                case threepp::Filter::Nearest:
                case threepp::Filter::NearestMipmapNearest:
                case threepp::Filter::NearestMipmapLinear:
                    return SDL_GPU_FILTER_NEAREST;
                default:
                    return SDL_GPU_FILTER_LINEAR;
            }
        }

        SDL_GPUSamplerAddressMode toAddress(threepp::TextureWrapping w) {
            switch (w) {
                case threepp::TextureWrapping::Repeat: return SDL_GPU_SAMPLERADDRESSMODE_REPEAT;
                case threepp::TextureWrapping::MirroredRepeat: return SDL_GPU_SAMPLERADDRESSMODE_MIRRORED_REPEAT;
                default: return SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            }
        }

        bool usesMipmap(threepp::Filter f) {
            return f != threepp::Filter::Nearest && f != threepp::Filter::Linear;
        }

    }// namespace

    // -----------------------------------------------------------------------
    struct GpuRenderer::Impl {
        SDL_GPUDevice* dev = nullptr;
        SDL_GPUShaderFormat shaderFormat = SDL_GPU_SHADERFORMAT_INVALID;
        tvpgpu::ShaderPack pack;
        SDL_GPUShader* vs[ProgCount] = {};
        SDL_GPUShader* fs[ProgCount] = {};
        bool shadersTried = false;

        std::unordered_map<PipelineKey, SDL_GPUGraphicsPipeline*, PipelineKeyHash> pipelines;

        SDL_GPUTextureFormat depthFormat = SDL_GPU_TEXTUREFORMAT_INVALID;
        SDL_GPUTexture* depth = nullptr;
        uint32_t depthW = 0, depthH = 0;
        SDL_GPUSampleCount depthSamples = SDL_GPU_SAMPLECOUNT_1;

        SDL_GPUTexture* msaa = nullptr;
        uint32_t msaaW = 0, msaaH = 0;
        SDL_GPUTextureFormat msaaFormat = SDL_GPU_TEXTUREFORMAT_INVALID;
        SDL_GPUSampleCount msaaSamples = SDL_GPU_SAMPLECOUNT_1;

        int requestedSamples = 1;

        // --- メッシュ (BufferGeometry 単位) ---
        struct GeometryEntry {
            std::weak_ptr<threepp::BufferGeometry> geo;// 寿命の確認用 (lock できなくなったら手放す)
            SDL_GPUBuffer* vb = nullptr;
            SDL_GPUBuffer* ib = nullptr;
            uint32_t vertexCount = 0;
            uint32_t indexCount = 0;
            SDL_GPUBuffer* morphs = nullptr;// モーフの差分 (位置・法線。読み込み時に 1 回だけ転送)
            uint32_t morphTargets = 0;
            bool morphNormals = false;
            bool hasSkin = false;
            SDL_GPUBuffer* bones = nullptr;// スキニングの行列 (毎フレーム転送)
            uint32_t boneCapacity = 0;
            unsigned int attributesVersion = 0;
        };
        std::unordered_map<const threepp::BufferGeometry*, GeometryEntry> geometries;

        // --- テクスチャ ---
        struct TextureEntry {
            std::weak_ptr<threepp::Texture> tex;
            SDL_GPUTexture* gpu = nullptr;
            unsigned int version = 0;
            bool mipmapped = false;
        };
        std::unordered_map<const threepp::Texture*, TextureEntry> textures;

        // --- サンプラー ---
        std::unordered_map<uint32_t, SDL_GPUSampler*> samplers;

        SDL_GPUTexture* white = nullptr;     // テクスチャの無いスロット用 1x1 白
        bool whiteUploaded = false;
        SDL_GPUBuffer* identityBones = nullptr;// スキニング無しのメッシュ用 (行列 1 つ)
        bool identityUploaded = false;

        std::string error;
        Stats stats;

        // ---------------------------------------------------------------
        ~Impl() { releaseAll(); }

        void releaseAll() {
            if (!dev) return;
            for (auto& p: pipelines) SDL_ReleaseGPUGraphicsPipeline(dev, p.second);
            pipelines.clear();
            for (int i = 0; i < ProgCount; i++) {
                if (vs[i]) SDL_ReleaseGPUShader(dev, vs[i]);
                if (fs[i]) SDL_ReleaseGPUShader(dev, fs[i]);
                vs[i] = fs[i] = nullptr;
            }
            shadersTried = false;
            if (depth) SDL_ReleaseGPUTexture(dev, depth);
            depth = nullptr;
            depthW = depthH = 0;
            if (msaa) SDL_ReleaseGPUTexture(dev, msaa);
            msaa = nullptr;
            msaaW = msaaH = 0;
            for (auto& g: geometries) releaseGeometry(g.second);
            geometries.clear();
            for (auto& t: textures)
                if (t.second.gpu) SDL_ReleaseGPUTexture(dev, t.second.gpu);
            textures.clear();
            for (auto& s: samplers) SDL_ReleaseGPUSampler(dev, s.second);
            samplers.clear();
            if (white) SDL_ReleaseGPUTexture(dev, white);
            white = nullptr;
            whiteUploaded = false;
            if (identityBones) SDL_ReleaseGPUBuffer(dev, identityBones);
            identityBones = nullptr;
            identityUploaded = false;
            if (uploadTB) SDL_ReleaseGPUTransferBuffer(dev, uploadTB);
            uploadTB = nullptr;
            uploadCap = 0;
        }

        void releaseGeometry(GeometryEntry& g) {
            if (g.vb) SDL_ReleaseGPUBuffer(dev, g.vb);
            if (g.ib) SDL_ReleaseGPUBuffer(dev, g.ib);
            if (g.bones) SDL_ReleaseGPUBuffer(dev, g.bones);
            if (g.morphs) SDL_ReleaseGPUBuffer(dev, g.morphs);
            g.vb = g.ib = g.bones = g.morphs = nullptr;
            g.morphTargets = 0;
        }

        /// 消えた threepp のオブジェクトに対応するリソースを手放す
        void purgeExpired() {
            for (auto it = geometries.begin(); it != geometries.end();) {
                if (it->second.geo.expired()) {
                    releaseGeometry(it->second);
                    it = geometries.erase(it);
                } else ++it;
            }
            for (auto it = textures.begin(); it != textures.end();) {
                if (it->second.tex.expired()) {
                    if (it->second.gpu) SDL_ReleaseGPUTexture(dev, it->second.gpu);
                    it = textures.erase(it);
                } else ++it;
            }
        }

        // ---------------------------------------------------------------
        // シェーダー・パイプライン
        // ---------------------------------------------------------------
        SDL_GPUShader* createShader(const tvpgpu::ShaderPack::Entry& e, bool vertex) {
            SDL_GPUShaderCreateInfo ci{};
            ci.code = vertex ? e.vs : e.fs;
            ci.code_size = vertex ? e.vsSize : e.fsSize;
            // spirv-cross は MSL のエントリポイントを main0 に改名する
            ci.entrypoint = shaderFormat == SDL_GPU_SHADERFORMAT_MSL ? "main0" : "main";
            ci.format = shaderFormat;
            ci.stage = vertex ? SDL_GPU_SHADERSTAGE_VERTEX : SDL_GPU_SHADERSTAGE_FRAGMENT;
            const auto& c = vertex ? e.vsCounts : e.fsCounts;
            ci.num_samplers = c.samplers;
            ci.num_storage_textures = c.storageTextures;
            ci.num_storage_buffers = c.storageBuffers;
            ci.num_uniform_buffers = c.uniformBuffers;
            return SDL_CreateGPUShader(dev, &ci);
        }

        bool ensureShaders() {
            if (vs[ProgMToon]) return true;
            if (shadersTried) return false;
            shadersTried = true;
            const char* const vsSrc[ProgCount] = {VRMGpuVS_mtoon, VRMGpuVS_outline};
            const char* const fsSrc[ProgCount] = {VRMGpuFS_mtoon, VRMGpuFS_outline};
            for (int i = 0; i < ProgCount; i++) {
                const auto* e = pack.Find(tvpgpu::ProgramKey(vsSrc[i], fsSrc[i]));
                if (!e) {
                    error = "shader not found in pack";
                    return false;
                }
                vs[i] = createShader(*e, true);
                fs[i] = createShader(*e, false);
                if (!vs[i] || !fs[i]) {
                    error = std::string("cannot create shader: ") + SDL_GetError();
                    return false;
                }
            }
            return true;
        }

        SDL_GPUGraphicsPipeline* pipeline(const PipelineKey& k) {
            auto it = pipelines.find(k);
            if (it != pipelines.end()) return it->second;

            SDL_GPUVertexBufferDescription vbd{};
            vbd.slot = 0;
            vbd.pitch = sizeof(Vertex);
            vbd.input_rate = SDL_GPU_VERTEXINPUTRATE_VERTEX;
            SDL_GPUVertexAttribute attrs[5]{};
            const SDL_GPUVertexElementFormat fmts[5] = {
                    SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT3,
                    SDL_GPU_VERTEXELEMENTFORMAT_FLOAT2, SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4,
                    SDL_GPU_VERTEXELEMENTFORMAT_FLOAT4};
            const uint32_t offs[5] = {offsetof(Vertex, pos), offsetof(Vertex, nrm), offsetof(Vertex, uv),
                                      offsetof(Vertex, skinIndex), offsetof(Vertex, skinWeight)};
            for (int i = 0; i < 5; i++) {
                attrs[i].location = (Uint32) i;
                attrs[i].buffer_slot = 0;
                attrs[i].format = fmts[i];
                attrs[i].offset = offs[i];
            }

            SDL_GPUColorTargetDescription ctd{};
            ctd.format = k.color;
            if (k.blend) {
                // GL 版 (threepp の NormalBlending, premultipliedAlpha=false) と同じ。
                // premultiplied の描画先へ重ねると結果も premultiplied になる
                ctd.blend_state.enable_blend = true;
                ctd.blend_state.src_color_blendfactor = SDL_GPU_BLENDFACTOR_SRC_ALPHA;
                ctd.blend_state.dst_color_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                ctd.blend_state.color_blend_op = SDL_GPU_BLENDOP_ADD;
                ctd.blend_state.src_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE;
                ctd.blend_state.dst_alpha_blendfactor = SDL_GPU_BLENDFACTOR_ONE_MINUS_SRC_ALPHA;
                ctd.blend_state.alpha_blend_op = SDL_GPU_BLENDOP_ADD;
            }

            SDL_GPUGraphicsPipelineCreateInfo pci{};
            pci.vertex_shader = vs[k.program];
            pci.fragment_shader = fs[k.program];
            pci.vertex_input_state.vertex_buffer_descriptions = &vbd;
            pci.vertex_input_state.num_vertex_buffers = 1;
            pci.vertex_input_state.vertex_attributes = attrs;
            pci.vertex_input_state.num_vertex_attributes = 5;
            pci.primitive_type = SDL_GPU_PRIMITIVETYPE_TRIANGLELIST;
            pci.rasterizer_state.fill_mode = SDL_GPU_FILLMODE_FILL;
            pci.rasterizer_state.cull_mode = k.cull;
            pci.rasterizer_state.front_face = SDL_GPU_FRONTFACE_COUNTER_CLOCKWISE;
            pci.multisample_state.sample_count = k.samples;
            pci.depth_stencil_state.enable_depth_test = k.depthTest;
            pci.depth_stencil_state.enable_depth_write = k.depthWrite;
            pci.depth_stencil_state.compare_op = SDL_GPU_COMPAREOP_LESS_OR_EQUAL;
            pci.target_info.color_target_descriptions = &ctd;
            pci.target_info.num_color_targets = 1;
            pci.target_info.has_depth_stencil_target = true;
            pci.target_info.depth_stencil_format = depthFormat;
            SDL_GPUGraphicsPipeline* p = SDL_CreateGPUGraphicsPipeline(dev, &pci);
            if (!p) {
                error = std::string("cannot create pipeline: ") + SDL_GetError();
                return nullptr;
            }
            pipelines.emplace(k, p);
            return p;
        }

        // ---------------------------------------------------------------
        // 描画先まわり (深度・MSAA)
        // ---------------------------------------------------------------
        SDL_GPUSampleCount pickSamples(SDL_GPUTextureFormat color) {
            SDL_GPUSampleCount want = SDL_GPU_SAMPLECOUNT_1;
            if (requestedSamples >= 8) want = SDL_GPU_SAMPLECOUNT_8;
            else if (requestedSamples >= 4) want = SDL_GPU_SAMPLECOUNT_4;
            else if (requestedSamples >= 2) want = SDL_GPU_SAMPLECOUNT_2;
            while (want != SDL_GPU_SAMPLECOUNT_1) {
                if (SDL_GPUTextureSupportsSampleCount(dev, color, want) &&
                    SDL_GPUTextureSupportsSampleCount(dev, depthFormat, want)) break;
                want = (SDL_GPUSampleCount) ((int) want - 1);
            }
            return want;
        }

        bool ensureDepth(uint32_t w, uint32_t h, SDL_GPUSampleCount samples) {
            if (depth && depthW == w && depthH == h && depthSamples == samples) return true;
            if (depth) SDL_ReleaseGPUTexture(dev, depth);
            SDL_GPUTextureCreateInfo ci{};
            ci.type = SDL_GPU_TEXTURETYPE_2D;
            ci.format = depthFormat;
            ci.usage = SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET;
            ci.width = w;
            ci.height = h;
            ci.layer_count_or_depth = 1;
            ci.num_levels = 1;
            ci.sample_count = samples;
            depth = SDL_CreateGPUTexture(dev, &ci);
            depthW = w;
            depthH = h;
            depthSamples = samples;
            if (!depth) error = std::string("cannot create depth texture: ") + SDL_GetError();
            return depth != nullptr;
        }

        bool ensureMsaa(uint32_t w, uint32_t h, SDL_GPUTextureFormat fmt, SDL_GPUSampleCount samples) {
            if (msaa && msaaW == w && msaaH == h && msaaFormat == fmt && msaaSamples == samples) return true;
            if (msaa) SDL_ReleaseGPUTexture(dev, msaa);
            SDL_GPUTextureCreateInfo ci{};
            ci.type = SDL_GPU_TEXTURETYPE_2D;
            ci.format = fmt;
            ci.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
            ci.width = w;
            ci.height = h;
            ci.layer_count_or_depth = 1;
            ci.num_levels = 1;
            ci.sample_count = samples;
            msaa = SDL_CreateGPUTexture(dev, &ci);
            msaaW = w;
            msaaH = h;
            msaaFormat = fmt;
            msaaSamples = samples;
            if (!msaa) error = std::string("cannot create msaa texture: ") + SDL_GetError();
            return msaa != nullptr;
        }

        // ---------------------------------------------------------------
        // 転送
        // ---------------------------------------------------------------
        /// バッファへの転送をまとめて 1 つの転送バッファで送る
        struct BufferUpload {
            SDL_GPUBuffer* dst;
            uint32_t offset;// staging 内の位置
            uint32_t size;
        };
        std::vector<uint8_t> staging;
        std::vector<BufferUpload> bufferUploads;
        SDL_GPUTransferBuffer* uploadTB = nullptr;// バッファ転送用 (使い回す。map は cycle で前のフレームを待たない)
        uint32_t uploadCap = 0;

        void queueBuffer(SDL_GPUBuffer* dst, const void* data, uint32_t size) {
            if (!dst || size == 0) return;
            const uint32_t off = (uint32_t) staging.size();
            staging.resize(staging.size() + size);
            memcpy(staging.data() + off, data, size);
            bufferUploads.push_back({dst, off, size});
        }

        /// テクスチャは大きいので 1 枚ずつ転送バッファを作る
        struct TextureUpload {
            SDL_GPUTexture* dst;
            uint32_t w, h;
            std::vector<uint8_t> rgba;
            bool mipmapped;
        };
        std::vector<TextureUpload> textureUploads;

        SDL_GPUBuffer* createBuffer(SDL_GPUBufferUsageFlags usage, uint32_t size) {
            SDL_GPUBufferCreateInfo ci{};
            ci.usage = usage;
            ci.size = size;
            SDL_GPUBuffer* b = SDL_CreateGPUBuffer(dev, &ci);
            if (!b) error = std::string("cannot create buffer: ") + SDL_GetError();
            return b;
        }

        void flushUploads(SDL_GPUCommandBuffer* cmd) {
            if (bufferUploads.empty() && textureUploads.empty()) return;
            SDL_GPUCopyPass* cp = SDL_BeginGPUCopyPass(cmd);
            if (!bufferUploads.empty()) {
                if (!uploadTB || uploadCap < staging.size()) {
                    if (uploadTB) SDL_ReleaseGPUTransferBuffer(dev, uploadTB);
                    SDL_GPUTransferBufferCreateInfo tci{};
                    tci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
                    tci.size = (Uint32) std::max<size_t>(staging.size(), 256 * 1024);
                    uploadTB = SDL_CreateGPUTransferBuffer(dev, &tci);
                    uploadCap = uploadTB ? tci.size : 0;
                }
                SDL_GPUTransferBuffer* tb = uploadTB;
                if (tb) {
                    void* p = SDL_MapGPUTransferBuffer(dev, tb, true);
                    memcpy(p, staging.data(), staging.size());
                    SDL_UnmapGPUTransferBuffer(dev, tb);
                    for (const auto& u: bufferUploads) {
                        SDL_GPUTransferBufferLocation src{tb, u.offset};
                        SDL_GPUBufferRegion dst{u.dst, 0, u.size};
                        SDL_UploadToGPUBuffer(cp, &src, &dst, false);
                    }
                    stats.uploadBytes += staging.size();
                } else {
                    error = std::string("cannot create transfer buffer: ") + SDL_GetError();
                }
            }
            for (const auto& t: textureUploads) {
                SDL_GPUTransferBufferCreateInfo tci{};
                tci.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
                tci.size = (Uint32) t.rgba.size();
                SDL_GPUTransferBuffer* tb = SDL_CreateGPUTransferBuffer(dev, &tci);
                if (!tb) continue;
                void* p = SDL_MapGPUTransferBuffer(dev, tb, false);
                memcpy(p, t.rgba.data(), t.rgba.size());
                SDL_UnmapGPUTransferBuffer(dev, tb);
                SDL_GPUTextureTransferInfo src{};
                src.transfer_buffer = tb;
                src.pixels_per_row = t.w;
                src.rows_per_layer = t.h;
                SDL_GPUTextureRegion dst{};
                dst.texture = t.dst;
                dst.w = t.w;
                dst.h = t.h;
                dst.d = 1;
                SDL_UploadToGPUTexture(cp, &src, &dst, false);
                SDL_ReleaseGPUTransferBuffer(dev, tb);
                stats.uploadBytes += t.rgba.size();
            }
            SDL_EndGPUCopyPass(cp);
            for (const auto& t: textureUploads)
                if (t.mipmapped) SDL_GenerateMipmapsForGPUTexture(cmd, t.dst);
            staging.clear();
            bufferUploads.clear();
            textureUploads.clear();
        }

        // ---------------------------------------------------------------
        // テクスチャ
        // ---------------------------------------------------------------
        SDL_GPUTexture* createTexture(uint32_t w, uint32_t h, bool mipmapped) {
            uint32_t levels = 1;
            if (mipmapped) {
                uint32_t m = std::max(w, h);
                while (m > 1) {
                    m >>= 1;
                    ++levels;
                }
            }
            SDL_GPUTextureCreateInfo ci{};
            ci.type = SDL_GPU_TEXTURETYPE_2D;
            ci.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
            ci.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER | (levels > 1 ? SDL_GPU_TEXTUREUSAGE_COLOR_TARGET : 0);
            ci.width = w;
            ci.height = h;
            ci.layer_count_or_depth = 1;
            ci.num_levels = levels;
            return SDL_CreateGPUTexture(dev, &ci);
        }

        SDL_GPUTexture* whiteTexture() {
            if (!white) white = createTexture(1, 1, false);
            if (white && !whiteUploaded) {
                textureUploads.push_back({white, 1, 1, {255, 255, 255, 255}, false});
                whiteUploaded = true;
            }
            return white;
        }

        /// threepp の Texture を GPU へ (初回と version が変わったときに転送)。使えなければ白
        SDL_GPUTexture* texture(const std::shared_ptr<threepp::Texture>& t) {
            if (!t) return whiteTexture();
            auto& e = textures[t.get()];
            const auto& img = t->image();
            if (e.gpu && e.version == t->version()) return e.gpu;
            const uint32_t w = img.width(), h = img.height();
            const int ch = img.channels();
            if (w == 0 || h == 0 || img.isFloat() || ch < 1 || ch > 4) {
                e.tex = t;
                e.version = t->version();
                return whiteTexture();
            }
            const bool mip = usesMipmap(t->minFilter) && (w > 1 || h > 1);
            if (!e.gpu || e.mipmapped != mip) {
                if (e.gpu) SDL_ReleaseGPUTexture(dev, e.gpu);
                e.gpu = createTexture(w, h, mip);
                e.mipmapped = mip;
            }
            e.tex = t;
            e.version = t->version();
            if (!e.gpu) {
                error = std::string("cannot create texture: ") + SDL_GetError();
                return whiteTexture();
            }
            const auto& src = img.data<unsigned char>();
            TextureUpload u{e.gpu, w, h, {}, mip};
            u.rgba.resize((size_t) w * h * 4);
            const size_t n = (size_t) w * h;
            for (size_t i = 0; i < n; i++) {
                const unsigned char* s = src.data() + i * ch;
                unsigned char* d = u.rgba.data() + i * 4;
                switch (ch) {
                    case 1: d[0] = d[1] = d[2] = s[0]; d[3] = 255; break;
                    case 2: d[0] = d[1] = d[2] = s[0]; d[3] = s[1]; break;
                    case 3: d[0] = s[0]; d[1] = s[1]; d[2] = s[2]; d[3] = 255; break;
                    default: memcpy(d, s, 4); break;
                }
            }
            textureUploads.push_back(std::move(u));
            return e.gpu;
        }

        SDL_GPUSampler* sampler(const threepp::Texture* t, bool clamp) {
            SDL_GPUSamplerAddressMode u = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE, v = u;
            SDL_GPUFilter mag = SDL_GPU_FILTER_LINEAR, min = SDL_GPU_FILTER_LINEAR;
            bool mip = false;
            if (t) {
                if (!clamp) {
                    u = toAddress(t->wrapS);
                    v = toAddress(t->wrapT);
                }
                mag = toFilter(t->magFilter);
                min = toFilter(t->minFilter);
                auto it = textures.find(t);
                mip = it != textures.end() && it->second.mipmapped;
            }
            const uint32_t key = (uint32_t) u | ((uint32_t) v << 4) | ((uint32_t) mag << 8) | ((uint32_t) min << 10) | (mip ? 1u << 12 : 0);
            auto it = samplers.find(key);
            if (it != samplers.end()) return it->second;
            SDL_GPUSamplerCreateInfo ci{};
            ci.min_filter = min;
            ci.mag_filter = mag;
            ci.mipmap_mode = SDL_GPU_SAMPLERMIPMAPMODE_LINEAR;
            ci.address_mode_u = u;
            ci.address_mode_v = v;
            ci.address_mode_w = SDL_GPU_SAMPLERADDRESSMODE_CLAMP_TO_EDGE;
            ci.min_lod = 0.f;
            ci.max_lod = mip ? 1000.f : 0.f;
            SDL_GPUSampler* s = SDL_CreateGPUSampler(dev, &ci);
            samplers.emplace(key, s);
            return s;
        }

        // ---------------------------------------------------------------
        // メッシュ
        // ---------------------------------------------------------------
        /// 頂点を組み立てる (モーフ適用前)
        static void buildVertices(const threepp::BufferGeometry& geo, std::vector<Vertex>& out, bool& hasSkin) {
            auto* g = const_cast<threepp::BufferGeometry*>(&geo);
            auto* pos = g->getAttribute<float>("position");
            auto* nrm = g->getAttribute<float>("normal");
            auto* uv = g->getAttribute<float>("uv");
            auto* si = g->getAttribute<float>("skinIndex");
            auto* sw = g->getAttribute<float>("skinWeight");
            const int n = pos ? pos->count() : 0;
            hasSkin = si && sw && si->itemSize() == 4 && sw->itemSize() == 4;
            out.assign((size_t) n, Vertex{});
            for (int i = 0; i < n; i++) {
                Vertex& v = out[(size_t) i];
                const auto& pa = pos->array();
                const int ps = pos->itemSize();
                v.pos[0] = pa[(size_t) i * ps];
                v.pos[1] = ps > 1 ? pa[(size_t) i * ps + 1] : 0.f;
                v.pos[2] = ps > 2 ? pa[(size_t) i * ps + 2] : 0.f;
                if (nrm && nrm->itemSize() >= 3) {
                    const auto& na = nrm->array();
                    for (int k = 0; k < 3; k++) v.nrm[k] = na[(size_t) i * nrm->itemSize() + k];
                } else {
                    v.nrm[2] = 1.f;
                }
                if (uv && uv->itemSize() >= 2) {
                    const auto& ua = uv->array();
                    v.uv[0] = ua[(size_t) i * uv->itemSize()];
                    v.uv[1] = ua[(size_t) i * uv->itemSize() + 1];
                }
                if (hasSkin) {
                    const auto& ia = si->array();
                    const auto& wa = sw->array();
                    for (int k = 0; k < 4; k++) {
                        v.skinIndex[k] = ia[(size_t) i * 4 + k];
                        v.skinWeight[k] = wa[(size_t) i * 4 + k];
                    }
                }
            }
        }

        /// モーフの差分を GPU 用に並べる: (target * 頂点数 + 頂点) * 2 + 0 = 位置、+ 1 = 法線 (vec4)。
        /// glTF は相対 (差分) だが、絶対値のモーフは基準との差に直す
        static uint32_t buildMorphDeltas(const threepp::BufferGeometry& geo, const std::vector<Vertex>& base,
                                         std::vector<float>& out, bool& withNormals) {
            auto* g = const_cast<threepp::BufferGeometry*>(&geo);
            auto* posList = g->getMorphAttribute("position");
            auto* nrmList = g->getMorphAttribute("normal");
            const uint32_t targets = posList ? (uint32_t) posList->size() : 0;
            withNormals = nrmList && !nrmList->empty();
            const size_t nv = base.size();
            out.assign((size_t) targets * nv * 8, 0.f);
            const bool relative = geo.morphTargetsRelative;
            auto fill = [&](std::vector<std::shared_ptr<threepp::BufferAttribute>>* list, int slot) {
                if (!list) return;
                for (uint32_t m = 0; m < targets && m < list->size(); m++) {
                    auto* attr = dynamic_cast<threepp::TypedBufferAttribute<float>*>((*list)[m].get());
                    if (!attr) continue;
                    const auto& a = attr->array();
                    const int is = attr->itemSize();
                    const size_t n = std::min(nv, (size_t) attr->count());
                    for (size_t i = 0; i < n; i++) {
                        float* d = &out[(((size_t) m * nv + i) * 2 + slot) * 4];
                        const float* b = slot == 0 ? base[i].pos : base[i].nrm;
                        for (int k = 0; k < 3 && k < is; k++) {
                            const float t = a[i * is + k];
                            d[k] = relative ? t : (t - b[k]);
                        }
                    }
                }
            };
            fill(posList, 0);
            if (withNormals) fill(nrmList, 1);
            return targets;
        }

        GeometryEntry* geometry(const std::shared_ptr<threepp::BufferGeometry>& geo) {
            auto& e = geometries[geo.get()];
            if (e.vb && e.attributesVersion == geo->attributesVersion()) return &e;
            releaseGeometry(e);
            e.geo = geo;
            e.attributesVersion = geo->attributesVersion();
            std::vector<Vertex> verts;
            buildVertices(*geo, verts, e.hasSkin);
            e.vertexCount = (uint32_t) verts.size();
            if (e.vertexCount == 0) return nullptr;
            e.vb = createBuffer(SDL_GPU_BUFFERUSAGE_VERTEX, e.vertexCount * sizeof(Vertex));
            if (!e.vb) return nullptr;
            queueBuffer(e.vb, verts.data(), e.vertexCount * sizeof(Vertex));
            e.indexCount = 0;
            if (geo->hasIndex()) {
                const auto& idx = geo->getIndex()->array();
                e.indexCount = (uint32_t) idx.size();
                if (e.indexCount) {
                    e.ib = createBuffer(SDL_GPU_BUFFERUSAGE_INDEX, e.indexCount * sizeof(uint32_t));
                    if (!e.ib) return nullptr;
                    queueBuffer(e.ib, idx.data(), e.indexCount * sizeof(uint32_t));
                }
            }
            std::vector<float> deltas;
            e.morphTargets = buildMorphDeltas(*geo, verts, deltas, e.morphNormals);
            if (e.morphTargets) {
                const uint32_t size = (uint32_t) (deltas.size() * sizeof(float));
                e.morphs = createBuffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, size);
                if (e.morphs) queueBuffer(e.morphs, deltas.data(), size);
                else e.morphTargets = 0;
            }
            return &e;
        }

        /// 効いているモーフ (重み 0 以外) を最大 32 個、重みの大きい順に選んで VSParams へ
        static void fillMorphs(const GeometryEntry& e, const std::vector<float>& inf, VSParams& p) {
            set4(p.morphInfo, (float) e.vertexCount, 0.f, e.morphNormals ? 1.f : 0.f, 0.f);
            if (!e.morphTargets) return;
            std::vector<std::pair<float, uint32_t>> act;
            for (uint32_t i = 0; i < e.morphTargets && i < inf.size(); i++)
                if (inf[i] != 0.f) act.emplace_back(inf[i], i);
            if (act.size() > (size_t) MaxActiveMorphs) {
                std::partial_sort(act.begin(), act.begin() + MaxActiveMorphs, act.end(),
                                  [](const auto& a, const auto& b) { return std::fabs(a.first) > std::fabs(b.first); });
                act.resize(MaxActiveMorphs);
            }
            for (size_t i = 0; i < act.size(); i++) {
                p.morph[i * 2] = (float) act[i].second;
                p.morph[i * 2 + 1] = act[i].first;
            }
            p.morphInfo[1] = (float) act.size();
        }

        /// スキニングの行列 (bindMatrixInverse * boneMatrix * bindMatrix) を転送する
        SDL_GPUBuffer* bones(GeometryEntry& e, threepp::SkinnedMesh& sm) {
            auto& sk = *sm.skeleton;
            const uint32_t n = (uint32_t) sk.bones.size();
            if (n == 0) return nullptr;
            if (!e.bones || e.boneCapacity < n) {
                if (e.bones) SDL_ReleaseGPUBuffer(dev, e.bones);
                e.bones = createBuffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, n * 64);
                e.boneCapacity = n;
                if (!e.bones) return nullptr;
            }
            std::vector<float> mats((size_t) n * 16);
            threepp::Matrix4 b, m;
            for (uint32_t i = 0; i < n; i++) {
                b.fromArray(sk.boneMatrices, i * 16);
                m.multiplyMatrices(sm.bindMatrixInverse, b).multiply(sm.bindMatrix);
                memcpy(&mats[(size_t) i * 16], m.elements.data(), 64);
            }
            queueBuffer(e.bones, mats.data(), n * 64);
            return e.bones;
        }

        SDL_GPUBuffer* identityBoneBuffer() {
            if (!identityBones) identityBones = createBuffer(SDL_GPU_BUFFERUSAGE_GRAPHICS_STORAGE_READ, 64);
            if (identityBones && !identityUploaded) {
                const float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};
                queueBuffer(identityBones, id, 64);
                identityUploaded = true;
            }
            return identityBones;
        }

        // ---------------------------------------------------------------
        // 描画
        // ---------------------------------------------------------------
        struct DrawItem {
            threepp::Mesh* mesh;
            GeometryEntry* geo;
            SDL_GPUBuffer* bones;
            bool skinned;
            uint32_t start, count;
            threepp::Material* material;
            std::shared_ptr<MToonMaterial> mtoon;
            bool outline;
            bool transparent;
            unsigned int renderOrder;
            float viewDepth;// カメラからの距離 (半透明を奥から描く)
            size_t order;   // 走査順 (同じ深さのときの順)
            SDL_GPUTexture* tex[4];
            SDL_GPUSampler* smp[4];
            SDL_GPUGraphicsPipeline* pipe;
            uint32_t stateRank;// 描画の状態 (パイプライン) の並び順。不透明はこれでまとめて切り替えを減らす
        };

        void prepareTextures(DrawItem& d, const std::shared_ptr<threepp::Texture> (&maps)[4]) {
            for (int i = 0; i < 4; i++) {
                d.tex[i] = texture(maps[i]);
                d.smp[i] = sampler(maps[i].get(), i == 3);// matcap は端を伸ばす
            }
        }

        bool render(GpuRenderer& owner, SDL_GPUCommandBuffer* cmd, const Target& target,
                    threepp::Object3D& scene, threepp::Camera& camera) {
            error.clear();
            stats = Stats{};
            const Uint64 t0 = SDL_GetPerformanceCounter();
            if (!cmd || !target.texture || target.width == 0 || target.height == 0) {
                error = "invalid target";
                return false;
            }
            if (depthFormat == SDL_GPU_TEXTUREFORMAT_INVALID) {
                depthFormat = SDL_GPUTextureSupportsFormat(dev, SDL_GPU_TEXTUREFORMAT_D32_FLOAT, SDL_GPU_TEXTURETYPE_2D,
                                                           SDL_GPU_TEXTUREUSAGE_DEPTH_STENCIL_TARGET)
                                      ? SDL_GPU_TEXTUREFORMAT_D32_FLOAT
                                      : SDL_GPU_TEXTUREFORMAT_D16_UNORM;
            }
            if (!ensureShaders()) return false;
            purgeExpired();

            // 行列の更新 (GLRenderer::render と同じ)
            scene.updateMatrixWorld();
            if (!camera.parent) camera.updateMatrixWorld();
            const threepp::Matrix4& view = camera.matrixWorldInverse;
            float proj[16];
            toGpuProjection(camera.projectionMatrix, proj);

            // --- 描くものを集める ---
            std::vector<DrawItem> items;
            std::unordered_set<threepp::Skeleton*> updatedSkeletons;
            size_t order = 0;
            scene.traverseVisible([&](threepp::Object3D& o) {
                auto* mesh = o.as<threepp::Mesh>();
                if (!mesh) return;
                auto geo = mesh->geometry();
                if (!geo || !geo->hasAttribute("position")) return;
                GeometryEntry* ge = geometry(geo);
                if (!ge) return;

                SDL_GPUBuffer* boneBuf = nullptr;
                bool skinned = false;
                if (auto* sm = o.as<threepp::SkinnedMesh>(); sm && sm->skeleton && ge->hasSkin) {
                    if (updatedSkeletons.insert(sm->skeleton.get()).second) sm->skeleton->update();
                    boneBuf = bones(*ge, *sm);
                    skinned = boneBuf != nullptr;
                }
                if (!boneBuf) boneBuf = identityBoneBuffer();

                threepp::Vector3 wp;
                wp.setFromMatrixPosition(*mesh->matrixWorld);
                wp.applyMatrix4(view);
                const float depthV = -wp.z;

                const auto& mats = mesh->materials();
                auto addItem = [&](threepp::Material* mat, uint32_t start, uint32_t count) {
                    if (!mat || !mat->visible || count == 0) return;
                    DrawItem d{};
                    d.mesh = mesh;
                    d.geo = ge;
                    d.bones = boneBuf;
                    d.skinned = skinned;
                    d.start = start;
                    d.count = count;
                    d.material = mat;
                    d.mtoon = findMToon(mat, &d.outline);
                    d.transparent = mat->transparent;
                    d.renderOrder = mesh->renderOrder;
                    d.viewDepth = depthV;
                    d.order = order++;
                    if (d.mtoon) {
                        const auto& p = d.mtoon->params;
                        if (d.outline) {
                            const std::shared_ptr<threepp::Texture> maps[4] = {p.baseMap, nullptr, nullptr, nullptr};
                            prepareTextures(d, maps);
                        } else {
                            const std::shared_ptr<threepp::Texture> maps[4] = {p.baseMap, p.emissiveMap, p.normalMap, p.matcapMap};
                            prepareTextures(d, maps);
                        }
                    } else {
                        std::shared_ptr<threepp::Texture> map, emissiveMap;
                        if (auto* mm = dynamic_cast<threepp::MaterialWithMap*>(mat)) map = mm->map;
                        if (auto* me = dynamic_cast<threepp::MaterialWithEmissive*>(mat)) emissiveMap = me->emissiveMap;
                        const std::shared_ptr<threepp::Texture> maps[4] = {map, emissiveMap, nullptr, nullptr};
                        prepareTextures(d, maps);
                    }
                    items.push_back(std::move(d));
                };
                const uint32_t total = ge->indexCount ? ge->indexCount : ge->vertexCount;
                if (geo->groups.empty() || mats.size() <= 1) {
                    const uint32_t s = (uint32_t) std::max(0, geo->drawRange.start);
                    const uint32_t c = s < total ? std::min(total - s, (uint32_t) std::max(0, geo->drawRange.count)) : 0;
                    addItem(mats.empty() ? nullptr : mats[0].get(), s, c);
                } else {
                    for (const auto& g: geo->groups) {
                        if (g.materialIndex >= mats.size()) continue;
                        const uint32_t s = (uint32_t) std::max(0, g.start);
                        const uint32_t c = s < total ? std::min(total - s, (uint32_t) std::max(0, g.count)) : 0;
                        addItem(mats[g.materialIndex].get(), s, c);
                    }
                }
                ++stats.meshes;
            });

            // --- 転送 (描画の前に別のパスで) ---
            const Uint64 t1 = SDL_GetPerformanceCounter();
            flushUploads(cmd);
            const Uint64 t2 = SDL_GetPerformanceCounter();

            // --- 描画先 ---
            SDL_GPUSampleCount samples = autoClearRef(owner) ? pickSamples(target.format) : SDL_GPU_SAMPLECOUNT_1;
            const uint32_t mw = std::max(target.memoryWidth, target.width);
            const uint32_t mh = std::max(target.memoryHeight, target.height);
            if (samples != SDL_GPU_SAMPLECOUNT_1 && !ensureMsaa(mw, mh, target.format, samples))
                samples = SDL_GPU_SAMPLECOUNT_1;
            if (!ensureDepth(mw, mh, samples)) return false;

            // 各描画のパイプライン
            for (DrawItem& d: items) {
                const threepp::Side side = d.mtoon && !d.outline ? d.mtoon->params.side : d.material->side;
                PipelineKey k{};
                k.program = d.outline ? ProgOutline : ProgMToon;
                k.color = target.format;
                k.samples = samples;
                k.cull = side == threepp::Side::Front  ? SDL_GPU_CULLMODE_BACK
                         : side == threepp::Side::Back ? SDL_GPU_CULLMODE_FRONT
                                                       : SDL_GPU_CULLMODE_NONE;
                k.blend = d.transparent;
                k.depthWrite = d.material->depthWrite;
                k.depthTest = d.material->depthTest;
                d.pipe = pipeline(k);
                d.stateRank = ((uint32_t) k.program << 8) | ((uint32_t) k.cull << 4) | (k.depthTest ? 2u : 0u) | (k.depthWrite ? 1u : 0u);
            }

            // 不透明 → 半透明 (奥から)。renderOrder が先。不透明は同じパイプラインのものをまとめる
            // (SDL_GPU はパイプラインを切り替えるたびにリソースの組を全部作り直すので、表面と輪郭線が
            // 交互に並ぶと描画ごとに作り直しになる。深度テストをする不透明は深度で前後が決まるので、
            // 順を変えても画は同じ。深度テストをしないマテリアルは別の組になり、組の間の順は変わる)
            std::stable_sort(items.begin(), items.end(), [](const DrawItem& a, const DrawItem& b) {
                if (a.transparent != b.transparent) return !a.transparent;
                if (a.renderOrder != b.renderOrder) return a.renderOrder < b.renderOrder;
                if (a.transparent) {
                    if (a.viewDepth != b.viewDepth) return a.viewDepth > b.viewDepth;
                } else if (a.stateRank != b.stateRank) {
                    return a.stateRank < b.stateRank;
                }
                return a.order < b.order;
            });

            SDL_GPUColorTargetInfo ct{};
            const float a = owner.clearAlpha;
            ct.clear_color = SDL_FColor{owner.clearColor.r * a, owner.clearColor.g * a, owner.clearColor.b * a, a};
            if (samples != SDL_GPU_SAMPLECOUNT_1) {
                ct.texture = msaa;
                ct.load_op = SDL_GPU_LOADOP_CLEAR;
                ct.store_op = SDL_GPU_STOREOP_RESOLVE;
                ct.resolve_texture = target.texture;
            } else {
                ct.texture = target.texture;
                ct.load_op = owner.autoClear ? SDL_GPU_LOADOP_CLEAR : SDL_GPU_LOADOP_LOAD;
                ct.store_op = SDL_GPU_STOREOP_STORE;
            }
            SDL_GPUDepthStencilTargetInfo dt{};
            dt.texture = depth;
            dt.clear_depth = 1.0f;
            dt.load_op = SDL_GPU_LOADOP_CLEAR;
            dt.store_op = SDL_GPU_STOREOP_DONT_CARE;
            dt.stencil_load_op = SDL_GPU_LOADOP_DONT_CARE;
            dt.stencil_store_op = SDL_GPU_STOREOP_DONT_CARE;

            SDL_GPURenderPass* rp = SDL_BeginGPURenderPass(cmd, &ct, 1, &dt);
            if (!rp) {
                error = std::string("cannot begin render pass: ") + SDL_GetError();
                return false;
            }
            SDL_GPUViewport vp{0.f, 0.f, (float) target.width, (float) target.height, 0.f, 1.f};
            SDL_SetGPUViewport(rp, &vp);
            SDL_Rect sc{0, 0, (int) target.width, (int) target.height};
            SDL_SetGPUScissor(rp, &sc);

            SDL_GPUGraphicsPipeline* bound = nullptr;
            SDL_GPUBuffer* boundIb = nullptr;
            threepp::Matrix4 mv;
            threepp::Matrix3 nm3;
            threepp::Matrix4 nm4;
            for (const DrawItem& d: items) {
                SDL_GPUGraphicsPipeline* p = d.pipe;
                if (!p) continue;
                if (p != bound) {
                    SDL_BindGPUGraphicsPipeline(rp, p);
                    bound = p;
                }

                // 頂点
                VSParams vsp{};
                mv.multiplyMatrices(view, *d.mesh->matrixWorld);
                nm3.getNormalMatrix(mv);
                nm4.setFromMatrix3(nm3);
                memcpy(vsp.modelView, mv.elements.data(), 64);
                memcpy(vsp.proj, proj, 64);
                memcpy(vsp.normalMat, nm4.elements.data(), 64);
                set4(vsp.params, d.skinned ? 1.f : 0.f, d.outline ? 1.f : 0.f,
                     d.outline && d.mtoon ? d.mtoon->params.outlineWidth : 0.f, 0.f);
                fillMorphs(*d.geo, d.mesh->morphTargetInfluences(), vsp);
                SDL_PushGPUVertexUniformData(cmd, 0, &vsp, sizeof(vsp));

                // フラグメント
                if (d.outline) {
                    OutlineFSParams f{};
                    const auto& p2 = d.mtoon->params;
                    const auto& m = d.mtoon->state.colorMul;
                    set4(f.outlineColor, p2.outlineColor.r * m.x, p2.outlineColor.g * m.y, p2.outlineColor.b * m.z, p2.alphaTest);
                    set4(f.flags, p2.baseMap ? 1.f : 0.f, 0, 0, 0);
                    SDL_PushGPUFragmentUniformData(cmd, 0, &f, sizeof(f));
                } else {
                    MToonFSParams f{};
                    fillMToonParams(d, f);
                    SDL_PushGPUFragmentUniformData(cmd, 0, &f, sizeof(f));
                }

                SDL_GPUBufferBinding vb{d.geo->vb, 0};
                SDL_BindGPUVertexBuffers(rp, 0, &vb, 1);
                SDL_GPUBuffer* sbufs[2] = {d.bones, d.geo->morphs ? d.geo->morphs : d.bones};// モーフ無しは読まないので何でもよい
                SDL_BindGPUVertexStorageBuffers(rp, 0, sbufs, 2);
                SDL_GPUTextureSamplerBinding tsb[4];
                const int nsmp = d.outline ? 1 : 4;
                for (int i = 0; i < nsmp; i++) tsb[i] = SDL_GPUTextureSamplerBinding{d.tex[i], d.smp[i]};
                SDL_BindGPUFragmentSamplers(rp, 0, tsb, (Uint32) nsmp);
                if (d.geo->ib) {
                    if (d.geo->ib != boundIb) {// SDL_GPU は同じものを付け直しても毎回コマンドを積む
                        SDL_GPUBufferBinding ib{d.geo->ib, 0};
                        SDL_BindGPUIndexBuffer(rp, &ib, SDL_GPU_INDEXELEMENTSIZE_32BIT);
                        boundIb = d.geo->ib;
                    }
                    SDL_DrawGPUIndexedPrimitives(rp, d.count, 1, d.start, 0, 0);
                } else {
                    SDL_DrawGPUPrimitives(rp, d.count, 1, d.start, 0);
                }
                ++stats.draws;
            }
            SDL_EndGPURenderPass(rp);
            const double f = 1000.0 / (double) SDL_GetPerformanceFrequency();
            stats.prepareMs = (t1 - t0) * f;
            stats.uploadMs = (t2 - t1) * f;
            stats.recordMs = (SDL_GetPerformanceCounter() - t2) * f;
            return error.empty();
        }

        static bool autoClearRef(const GpuRenderer& o) { return o.autoClear; }

        /// MToon (または簡易表示) のフラグメント用の値
        static void fillMToonParams(const DrawItem& d, MToonFSParams& f) {
            // 固定のキーライト (GL 版 MToonGL.cpp と同じ値)
            set4(f.keyLightDir, 0.25f, 0.40f, 1.0f, 0);
            set4(f.keyLightColor, 0.7f, 0.7f, 0.7f, 0);
            set4(f.ambientColor, 0.3f, 0.3f, 0.32f, 0);
            if (d.mtoon) {
                const auto& p = d.mtoon->params;
                const auto& s = d.mtoon->state;
                const auto& m = s.colorMul;
                set4(f.litFactor, p.litColor.r * m.x, p.litColor.g * m.y, p.litColor.b * m.z, p.opacity);
                set4(f.shadeFactor, p.shadeColor.r * m.x, p.shadeColor.g * m.y, p.shadeColor.b * m.z, p.alphaTest);
                set4(f.emissiveFactor, p.emissive.r * m.x, p.emissive.g * m.y, p.emissive.b * m.z, p.transparent ? 0.f : 1.f);
                set4(f.rimFactor, p.rimColor.r * m.x, p.rimColor.g * m.y, p.rimColor.b * m.z, p.rimPower);
                set4(f.matcapColor, p.matcapColor.r * m.x, p.matcapColor.g * m.y, p.matcapColor.b * m.z, p.rimLift);
                set4(f.shading, p.shadingShift, p.shadingToony, p.normalScale, s.uvRotPhase);
                set4(f.uvXform, s.uvOffset.x, s.uvOffset.y, s.uvScale.x, s.uvScale.y);
                set4(f.flags, p.baseMap ? 1.f : 0.f, p.emissiveMap ? 1.f : 0.f, p.normalMap ? 1.f : 0.f, p.matcapMap ? 1.f : 0.f);
                return;
            }
            // MToon 以外: 色 + map の簡易表示。MeshBasicMaterial は陰影なし (lit = shade で光の和が 1)、
            // それ以外は陰を少し付ける
            threepp::Color c{1.f, 1.f, 1.f};
            if (auto* mc = dynamic_cast<threepp::MaterialWithColor*>(d.material)) c = mc->color;
            const bool basic = dynamic_cast<threepp::MeshBasicMaterial*>(d.material) != nullptr;
            const float sh = basic ? 1.f : 0.6f;
            bool hasMap = false, hasEmissiveMap = false;
            // map の UV 変換 (glTF の KHR_texture_transform は GLTFLoader が Texture の offset/repeat に入れる)。
            // GL 版 (threepp の uvTransform) と同じく map のものを全テクスチャに使う。回転は未対応
            float uvOx = 0.f, uvOy = 0.f, uvSx = 1.f, uvSy = 1.f;
            if (auto* mm = dynamic_cast<threepp::MaterialWithMap*>(d.material)) {
                hasMap = mm->map != nullptr;
                if (hasMap) {
                    uvOx = mm->map->offset.x;
                    uvOy = mm->map->offset.y;
                    uvSx = mm->map->repeat.x;
                    uvSy = mm->map->repeat.y;
                }
            }
            threepp::Color em{0.f, 0.f, 0.f};
            if (auto* me = dynamic_cast<threepp::MaterialWithEmissive*>(d.material)) {
                em = me->emissive;
                em.multiplyScalar(me->emissiveIntensity);
                hasEmissiveMap = me->emissiveMap != nullptr;
            }
            set4(f.litFactor, c.r, c.g, c.b, d.material->opacity);
            set4(f.shadeFactor, c.r * sh, c.g * sh, c.b * sh, d.material->alphaTest);
            set4(f.emissiveFactor, em.r, em.g, em.b, d.material->transparent ? 0.f : 1.f);
            set4(f.rimFactor, 0, 0, 0, 1.f);
            set4(f.matcapColor, 0, 0, 0, 0);
            set4(f.shading, 0.f, basic ? 1.f : 0.5f, 1.f, 0.f);
            set4(f.uvXform, uvOx, uvOy, uvSx, uvSy);
            set4(f.flags, hasMap ? 1.f : 0.f, hasEmissiveMap ? 1.f : 0.f, 0, 0);
        }
    };

    // -----------------------------------------------------------------------
    GpuRenderer::GpuRenderer(SDL_GPUDevice* device, SDL_GPUShaderFormat formats)
        : impl_(std::make_unique<Impl>()) {
        impl_->dev = device;
#ifdef KRKRTHREEPP_GPU_PRIVATE
        if (formats & SDL_GPU_SHADERFORMAT_PRIVATE) {
            impl_->pack.Open(VRMGpuShaderPackPrivate, VRMGpuShaderPackPrivateSize);
            impl_->shaderFormat = SDL_GPU_SHADERFORMAT_PRIVATE;
        } else
#endif
        if (formats & SDL_GPU_SHADERFORMAT_SPIRV) {
            impl_->pack.Open(VRMGpuShaderPack, VRMGpuShaderPackSize);
            impl_->shaderFormat = SDL_GPU_SHADERFORMAT_SPIRV;
        } else if (formats & SDL_GPU_SHADERFORMAT_DXIL) {
            impl_->pack.Open(VRMGpuShaderPackDXIL, VRMGpuShaderPackDXILSize);
            impl_->shaderFormat = SDL_GPU_SHADERFORMAT_DXIL;
        } else if (formats & SDL_GPU_SHADERFORMAT_MSL) {
            impl_->pack.Open(VRMGpuShaderPackMSL, VRMGpuShaderPackMSLSize);
            impl_->shaderFormat = SDL_GPU_SHADERFORMAT_MSL;
        } else {
            impl_->error = "no usable shader format";
        }
    }

    GpuRenderer::~GpuRenderer() = default;

    SDL_GPUDevice* GpuRenderer::device() const { return impl_->dev; }

    void GpuRenderer::setSampleCount(int n) { impl_->requestedSamples = std::max(1, n); }
    int GpuRenderer::sampleCount() const { return impl_->requestedSamples; }

    bool GpuRenderer::render(SDL_GPUCommandBuffer* cmd, const Target& target, threepp::Object3D& scene, threepp::Camera& camera) {
        if (impl_->shaderFormat == SDL_GPU_SHADERFORMAT_INVALID) return false;
        return impl_->render(*this, cmd, target, scene, camera);
    }

    void GpuRenderer::releaseResources() { impl_->releaseAll(); }

    const std::string& GpuRenderer::lastError() const { return impl_->error; }
    const GpuRenderer::Stats& GpuRenderer::lastStats() const { return impl_->stats; }

}// namespace krkrvrm
