#version 460
#extension GL_GOOGLE_include_directive : require

#include "shaders/common/brdf_core.glsl"

layout(push_constant) uniform BakePush {
    vec4 params;  // unused
} pc;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

void main() {
    const float n_dot_v = clamp(v_uv.x, 0.001, 0.999);
    const float roughness = clamp(v_uv.y, 0.04, 1.0);
    const vec3 V = vec3(sqrt(1.0 - n_dot_v * n_dot_v), 0.0, n_dot_v);
    const vec3 N = vec3(0.0, 0.0, 1.0);
    float scale = 0.0;
    float bias = 0.0;
    const uint sample_count = 64u;
    for (uint i = 0u; i < sample_count; ++i) {
        const vec2 xi = Hammersley(i, sample_count);
        const vec3 H = ImportanceSampleGGX(xi, N, roughness);
        const vec3 L = normalize(2.0 * dot(V, H) * H - V);
        const float n_dot_l = max(L.z, 0.0);
        const float n_dot_h = max(H.z, 0.0);
        const float v_dot_h = max(dot(V, H), 0.0);
        if (n_dot_l > 0.0) {
            const float g = GeometrySmithGGX(n_dot_v, n_dot_l, roughness);
            const float g_vis = (g * v_dot_h) / max(n_dot_h * n_dot_v, 1e-5);
            const float fc = Pow5(1.0 - v_dot_h);
            scale += (1.0 - fc) * g_vis;
            bias += fc * g_vis;
        }
    }
    out_color = vec4(scale / float(sample_count), bias / float(sample_count), 0.0, 1.0);
}
