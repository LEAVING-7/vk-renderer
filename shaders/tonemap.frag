#version 450
#extension GL_EXT_samplerless_texture_functions : require

layout(set = 0, binding = 1) uniform FrameData {
    vec4 viewport_size;
    vec4 misc;  // time, frame index, debug mode, exposure
    vec4 clear_color;
    uvec4 env_indices;
} frame;

// HDR radiance accumulated by the lighting + transparent passes (set 1,
// binding 4). Read with texelFetch: the fullscreen triangle is pixel-exact.
layout(set = 1, binding = 4) uniform texture2D hdr_target;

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

void main() {
    const ivec2 pixel = ivec2(gl_FragCoord.xy);
    const vec3 color = texelFetch(hdr_target, pixel, 0).rgb;
    // Debug views already carry display-ready values from the lighting pass.
    if (frame.misc.z > 0.5) {
        out_color = vec4(color, 1.0);
        return;
    }
    out_color = vec4(AceFilmic(color * frame.misc.w), 1.0);
}
