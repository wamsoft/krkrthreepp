#version 450
// VRM の SDL_GPU 版描画部: 頂点シェーダー (MToon 本体と輪郭線で共通)
//   スキニングは骨の行列 (bindMatrixInverse * boneMatrix * bindMatrix を CPU で済ませたもの) を
//   ストレージバッファで受ける。モーフは差分 (位置・法線、相対値) をストレージバッファに置き、
//   効いているもの (最大 32) の番号と重みを uniform で受けて頂点ごとに足す。
//   輪郭線は GL 版 (MToonGL.cpp) と同じく、オブジェクト空間で法線方向へ押し出す。
layout(location = 0) in vec3 a_pos;
layout(location = 1) in vec3 a_nrm;
layout(location = 2) in vec2 a_uv;
layout(location = 3) in vec4 a_skinIndex;
layout(location = 4) in vec4 a_skinWeight;

layout(location = 0) out vec2 v_uv;
layout(location = 1) out vec3 v_nrm;      // view 空間
layout(location = 2) out vec3 v_viewPos;  // -mvPosition.xyz

layout(std430, set = 0, binding = 0) readonly buffer Bones {
	vec4 bones[];   // mat4 を列ごとに 4 つ (機種のコンパイラが行列の asfloat を受け付けないので vec4 で読む)
};

// モーフの差分: (target * 頂点数 + 頂点番号) * 2 + 0 が位置、+ 1 が法線 (xyz)
layout(std430, set = 0, binding = 1) readonly buffer Morphs {
	vec4 morphs[];
};

layout(set = 1, binding = 0, std140) uniform VSParams {
	mat4 u_modelView;
	mat4 u_proj;        // 深度は 0..1 に直したもの
	mat4 u_normalMat;   // 左上 3x3 が normalMatrix
	vec4 u_params;      // x=スキニング有り y=輪郭線 z=輪郭線の幅 (オブジェクト空間)
	vec4 u_morphInfo;   // x=頂点数 y=効いているモーフの数 (0..32) z=法線の差分あり
	vec4 u_morph[16];   // 効いているモーフ: (番号, 重み) を 2 組ずつ
};

mat4 bone(int i) {
	int b = i * 4;
	return mat4(bones[b], bones[b + 1], bones[b + 2], bones[b + 3]);
}

void main()
{
	vec4 pos = vec4(a_pos, 1.0);
	vec3 nrm = a_nrm;
	int nm = int(u_morphInfo.y);
	if (nm > 0) {
		int nv = int(u_morphInfo.x);
		bool withNormal = u_morphInfo.z > 0.5;
		for (int i = 0; i < nm; i++) {
			vec4 e = u_morph[i >> 1];
			vec2 iw = ((i & 1) == 0) ? e.xy : e.zw;
			int base = (int(iw.x) * nv + gl_VertexIndex) * 2;
			pos.xyz += iw.y * morphs[base].xyz;
			if (withNormal) nrm += iw.y * morphs[base + 1].xyz;
		}
	}
	if (u_params.x > 0.5) {
		mat4 m = bone(int(a_skinIndex.x)) * a_skinWeight.x
		       + bone(int(a_skinIndex.y)) * a_skinWeight.y
		       + bone(int(a_skinIndex.z)) * a_skinWeight.z
		       + bone(int(a_skinIndex.w)) * a_skinWeight.w;
		pos = m * pos;
		nrm = mat3(m) * nrm;
	}
	if (u_params.y > 0.5) {
		vec3 tN = mat3(u_normalMat) * nrm;
		pos.xyz += u_params.z * length(tN) * nrm;
	}
	vec4 mv = u_modelView * pos;
	v_uv = a_uv;
	v_viewPos = -mv.xyz;
	v_nrm = normalize(mat3(u_normalMat) * nrm);
	gl_Position = u_proj * mv;
	if (u_params.y > 0.5) gl_Position.z += 1e-6 * gl_Position.w;
}
