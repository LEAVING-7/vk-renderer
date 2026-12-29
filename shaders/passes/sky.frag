#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_EXT_samplerless_texture_functions : require
#extension GL_GOOGLE_include_directive : require

#include "shaders/common/bindings.glsl"
#include "shaders/common/brdf.glsl"

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

void main() {
    const vec2 ndc = vec2(v_uv.x * 2.0 - 1.0, 2.0 * v_uv.y - 1.0);
    const vec4 far_h = camera.inv_view_proj * vec4(ndc, 1.0, 1.0);
    const vec3 far_pos = far_h.xyz / far_h.w;
    const vec3 view_dir = normalize(far_pos - camera.camera_pos.xyz);

    // Reuse the sharp GGX-prefiltered environment as the visible studio
    // background so the backdrop matches reflections and IBL lighting.
    const vec3 sky = SamplePrefilteredEnv(view_dir, 0.0);
    out_color = vec4(sky * frame.post_params.x, 1.0);
}
