#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_EXT_samplerless_texture_functions : require
#extension GL_GOOGLE_include_directive : require

#include "shaders/common/bindings.glsl"
#include "shaders/common/pass_bindings.glsl"
#include "shaders/common/bloom_filter.glsl"

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

void main() {
    vec3 color = BloomDownsample13(bloom_texture, v_uv);

    // Soft-knee bright pass. bloom_threshold <= 0 passes everything through.
    const float threshold = max(frame.post_params.y, 0.0);
    const float knee = threshold * 0.5;
    const float brightness = max(max(color.r, color.g), color.b);
    const float soft = clamp(brightness - threshold + knee, 0.0, 2.0 * knee);
    const float contribution =
        max(soft * soft / (4.0 * knee + 1e-4), brightness - threshold);
    color *= contribution / max(brightness, 1e-4);
    out_color = vec4(min(color, vec3(64.0)), 1.0);
}
