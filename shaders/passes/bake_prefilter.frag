#version 460
#extension GL_GOOGLE_include_directive : require

#include "shaders/common/brdf_core.glsl"
#include "shaders/common/cubemap.glsl"

layout(set = 0, binding = 0) uniform sampler2D equirect_map;

layout(push_constant) uniform BakePush {
    vec4 params;  // x: face index, y: roughness, z: source size, w: unused
} pc;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

void main() {
    const int face = int(pc.params.x + 0.5);
    const float roughness = clamp(pc.params.y, 0.0, 1.0);
    const vec3 N = CubemapDirection(face, v_uv);
    const vec3 V = N;
    vec3 color = vec3(0.0);
    float weight_sum = 0.0;
    const uint sample_count = roughness <= 0.001 ? 1u : 64u;
    for (uint i = 0u; i < sample_count; ++i) {
        const vec2 xi = Hammersley(i, sample_count);
        const vec3 H = ImportanceSampleGGX(xi, N, roughness);
        const vec3 L = normalize(2.0 * dot(V, H) * H - V);
        const float n_dot_l = max(dot(N, L), 0.0);
        if (n_dot_l > 0.0) {
            color += texture(equirect_map, EquirectUV(L)).rgb * n_dot_l;
            weight_sum += n_dot_l;
        }
    }
    color /= max(weight_sum, 1e-4);
    out_color = vec4(color, 1.0);
}
