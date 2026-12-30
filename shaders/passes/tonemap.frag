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
    if (debug_mode == 6) {
        // Shadow cascade debug view: three vertical panels showing the raw
        // orthographic depth map of cascade 0/1/2 (white = cleared/far).
        const ivec3 shadow_size = textureSize(shadow_depth_texture, 0);
        const float scaled_x = (float(pixel.x) + 0.5) * 3.0 / frame.viewport_size.x;
        const int cascade = clamp(int(scaled_x), 0, 2);
        const float local_u = clamp(scaled_x - float(cascade), 0.0, 0.999999);
        const float local_v = (float(pixel.y) + 0.5) / frame.viewport_size.y;
        const ivec2 shadow_pixel =
            clamp(ivec2(local_u * float(shadow_size.x), local_v * float(shadow_size.y)),
                  ivec2(0), shadow_size.xy - ivec2(1));
        const float depth =
            texelFetch(shadow_depth_texture, ivec3(shadow_pixel, cascade), 0).r;
        // Cleared background depth is 1.0; invert and compress so casters stand
        // out brightly, with a per-cascade tint for the three panels.
        const float display = pow(clamp(1.0 - depth, 0.0, 1.0), 0.3);
        const vec3 tint = cascade == 0   ? vec3(1.0, 0.35, 0.25)
                          : cascade == 1 ? vec3(0.3, 1.0, 0.35)
                                         : vec3(0.3, 0.55, 1.0);
        out_color = vec4(LinearToSrgb(vec3(display) * tint), 1.0);
        return;
    }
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
