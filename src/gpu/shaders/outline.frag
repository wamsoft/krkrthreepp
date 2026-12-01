#version 450
// VRM の SDL_GPU 版描画部: MToon の輪郭線 (反転ハルの裏面だけを単色で塗る)
layout(location = 0) in vec2 v_uv;
layout(location = 1) in vec3 v_nrm;
layout(location = 2) in vec3 v_viewPos;
layout(location = 0) out vec4 o_color;

layout(set = 2, binding = 0) uniform sampler2D baseMap;

layout(set = 3, binding = 0, std140) uniform FSParams {
	vec4 outlineColor;  // rgb, a = alphaCutoff
	vec4 flags;         // x = baseMap 有り
};

void main()
{
	if (flags.x > 0.5 && outlineColor.a > 0.0) {
		if (texture(baseMap, v_uv).a < outlineColor.a) discard;
	}
	o_color = vec4(outlineColor.rgb, 1.0);
}
