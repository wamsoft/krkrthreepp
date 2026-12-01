#version 450
// VRM の SDL_GPU 版描画部: MToon 本体 (GL 版 MToonGL.cpp の GLSL と同じ計算)
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec3 v_nrm;
layout(location = 2) in vec3 v_viewPos;
layout(location = 0) out vec4 o_color;

layout(set = 2, binding = 0) uniform sampler2D baseMap;
layout(set = 2, binding = 1) uniform sampler2D emissiveMap;
layout(set = 2, binding = 2) uniform sampler2D normalMap;
layout(set = 2, binding = 3) uniform sampler2D matcapMap;

layout(set = 3, binding = 0, std140) uniform FSParams {
	vec4 litFactor;     // rgb, a = opacity
	vec4 shadeFactor;   // rgb, a = alphaCutoff
	vec4 emissiveFactor;// rgb, a = 不透明 (1 = αを 1 に固定)
	vec4 rimFactor;     // rgb, a = rimPower
	vec4 matcapColor;   // rgb, a = rimLift
	vec4 shading;       // x = shadingShift y = shadingToony z = normalScale w = uvRotPhase
	vec4 uvXform;       // xy = uvOffset zw = uvScale
	vec4 flags;         // x = baseMap y = emissiveMap z = normalMap w = matcap (有り = 1)
	vec4 keyLightDir;   // view 空間 (面 → 光源)
	vec4 keyLightColor;
	vec4 ambientColor;
};

float linstep(float a, float b, float t) { return clamp((t - a) / max(1e-4, b - a), 0.0, 1.0); }

// tangent 属性が無い VRM 向け: 画面微分から接空間を組んで法線マップを適用
vec3 perturbNormal(vec3 N, vec3 pos, vec2 uv, vec3 mapN)
{
	vec3 q0 = dFdx(pos); vec3 q1 = dFdy(pos);
	vec2 st0 = dFdx(uv); vec2 st1 = dFdy(uv);
	vec3 S = normalize(q0 * st1.t - q1 * st0.t);
	vec3 T = normalize(-q0 * st1.s + q1 * st0.s);
	return normalize(mat3(S, T, N) * mapN);
}

void main()
{
	vec2 uv = v_uv;
	float rot = shading.w;
	if (rot != 0.0) {
		float c = cos(rot), s = sin(rot);
		uv = mat2(c, -s, s, c) * (uv - 0.5) + 0.5;
	}
	uv = uv * uvXform.zw + uvXform.xy;
	vec4 tex = (flags.x > 0.5) ? texture(baseMap, uv) : vec4(1.0);
	vec3 lit = litFactor.rgb * tex.rgb;
	vec3 shade = shadeFactor.rgb * tex.rgb;
	float alpha = litFactor.a * tex.a;
	if (shadeFactor.a > 0.0 && alpha < shadeFactor.a) discard;
	if (emissiveFactor.a > 0.5) alpha = 1.0;
	vec3 pos = -v_viewPos;
	vec3 N = normalize(v_nrm);
	if (flags.z > 0.5) {
		vec3 mapN = texture(normalMap, uv).xyz * 2.0 - 1.0;
		mapN.xy *= shading.z;
		N = perturbNormal(N, pos, uv, mapN);
	}
	vec3 V = normalize(v_viewPos);
	float dotNL = dot(N, normalize(keyLightDir.xyz));
	float sh = linstep(-1.0 + shading.y, 1.0 - shading.y, dotNL + shading.x);
	vec3 col = mix(shade, lit, sh) * keyLightColor.rgb;
	col += lit * ambientColor.rgb;
	col += emissiveFactor.rgb * ((flags.y > 0.5) ? texture(emissiveMap, uv).rgb : vec3(1.0));
	float f = clamp(1.0 - max(0.0, dot(N, V)) + matcapColor.a, 0.0, 1.0);
	col += rimFactor.rgb * pow(f, max(0.001, rimFactor.a));
	if (flags.w > 0.5) {
		vec3 mx = normalize(vec3(V.z, 0.0, -V.x));
		vec3 my = cross(V, mx);
		vec2 muv = 0.5 + 0.5 * vec2(dot(mx, N), -dot(my, N));
		col += matcapColor.rgb * texture(matcapMap, muv).rgb;
	}
	o_color = vec4(col, alpha);
}
