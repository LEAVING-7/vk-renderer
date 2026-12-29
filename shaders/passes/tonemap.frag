#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require

#include "shaders/common/bindings.glsl"
#include "shaders/common/pass_bindings.glsl"

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

vec3 AceFilmic(vec3 color) {
    const float a = 2.51;
    const float b = 0.03;
    const float c = 2.43;
    const float d = 0.59;
    const float e = 0.14;
    return clamp((color * (a * color + b)) / (color * (c * color + d) + e), 0.0, 1.0);
}

// The swapchain image is UNORM, so the final display transfer must encode
// linear values to sRGB in the shader.
vec3 LinearToSrgb(vec3 linear) {
    const vec3 c = clamp(linear, 0.0, 1.0);
    return mix(c * 12.92,
               1.055 * pow(c, vec3(1.0 / 2.4)) - 0.055,
               step(vec3(0.0031308), c));
}

void main() {
    const ivec2 pixel = ivec2(gl_FragCoord.xy);
    vec3 color = texelFetch(hdr_target, pixel, 0).rgb;
    const int debug_mode = int(frame.misc.z + 0.5);
    if (debug_mode != 0) {
        out_color = vec4(LinearToSrgb(color), 1.0);
        return;
    }
    if (frame.post_params.z > 0.0) {
        const vec3 bloom = texture(bloom_texture, v_uv).rgb;
        color += bloom * frame.post_params.z;
    }
    const vec3 tone_mapped = AceFilmic(color * frame.misc.w);
    out_color = vec4(LinearToSrgb(tone_mapped), 1.0);
}
