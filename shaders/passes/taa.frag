#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_EXT_samplerless_texture_functions : require
#extension GL_GOOGLE_include_directive : require

#include "shaders/common/bindings.glsl"
#include "shaders/common/pass_bindings.glsl"

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

const float kVarianceGamma = 1.25;

// Maps a [0,1] depth-buffer value to positive view-space distance.
float LinearizeDepth(float depth) {
    const float near_plane = camera.proj_params.x;
    const float far_plane = camera.proj_params.y;
    return (near_plane * far_plane) /
           max(far_plane - depth * (far_plane - near_plane), 1e-4);
}

// Variance clipping against the current 3x3 neighborhood (intersected with a
// hard min/max box) keeps thin details while preventing ghosting trails.
// `spread` is the widest channel range in the neighborhood; it is used to
// distinguish sharp edges (where sub-pixel coverage changes are expected)
// from flat regions (where a depth mismatch indicates real disocclusion).
vec3 ClipHistory(vec3 history, ivec2 pixel, out float spread) {
    const ivec2 max_pixel = ivec2(frame.viewport_size.xy) - ivec2(1);
    vec3 sum = vec3(0.0);
    vec3 sum_sq = vec3(0.0);
    vec3 min_color = vec3(1e20);
    vec3 max_color = vec3(-1e20);
    for (int dy = -1; dy <= 1; ++dy) {
        for (int dx = -1; dx <= 1; ++dx) {
            const ivec2 sample_pixel = clamp(pixel + ivec2(dx, dy), ivec2(0), max_pixel);
            const vec3 c = texelFetch(hdr_target, sample_pixel, 0).rgb;
            sum += c;
            sum_sq += c * c;
            min_color = min(min_color, c);
            max_color = max(max_color, c);
        }
    }
    const vec3 range = max_color - min_color;
    spread = max(range.r, max(range.g, range.b));
    const vec3 mean = sum / 9.0;
    const vec3 variance = max(sum_sq / 9.0 - mean * mean, vec3(0.0));
    const vec3 sigma = sqrt(variance) * kVarianceGamma;
    const vec3 lo = max(mean - sigma, min_color);
    const vec3 hi = min(mean + sigma, max_color);
    return clamp(history, lo, hi);
}

void main() {
    const ivec2 pixel = ivec2(gl_FragCoord.xy);
    const vec2 uv = v_uv;
    const float depth = texelFetch(depth_texture, pixel, 0).x;
    const vec3 current = texelFetch(hdr_target, pixel, 0).rgb;
    const float current_linear = LinearizeDepth(clamp(depth, 0.0, 1.0));

    vec3 history = current;
    float blend_current = 1.0;
    if (frame.taa_params.x > 0.5) {
        // Pixel center -> NDC (framebuffer row 0 maps to NDC y = -1).
        const vec2 ndc = uv * 2.0 - 1.0;
        const vec4 world_h = camera.inv_view_proj * vec4(ndc, depth, 1.0);
        const vec3 world_pos = world_h.xyz / world_h.w;
        const vec4 prev_clip = frame.prev_view_proj * vec4(world_pos, 1.0);
        if (prev_clip.w > 1e-6) {
            // Reprojection uses the previous unjittered view-projection; adding
            // the current NDC jitter maps the sample back onto the base pixel
            // grid so a static camera accumulates sub-pixel coverage instead of
            // resampling shifted history.
            const vec3 prev_ndc_h = prev_clip.xyz / prev_clip.w;
            const vec2 prev_ndc = prev_ndc_h.xy + frame.taa_params.zw;
            const vec2 prev_uv = prev_ndc * 0.5 + 0.5;
            if (all(greaterThanEqual(prev_uv, vec2(0.0))) &&
                all(lessThanEqual(prev_uv, vec2(1.0)))) {
                const vec3 prev_color = texture(history_texture, prev_uv).rgb;
                float spread = 0.0;
                const vec3 clipped = ClipHistory(prev_color, pixel, spread);
                // Depth-based disocclusion: reject history when the previous
                // surface depth disagrees with the reprojected expected depth,
                // except on high-contrast edges where sub-pixel jitter coverage
                // changes are legitimate and neighborhood clipping handles
                // ghosting instead.
                const ivec2 prev_pixel = clamp(
                    ivec2(floor(prev_uv * frame.viewport_size.xy)), ivec2(0),
                    ivec2(frame.viewport_size.xy) - ivec2(1));
                const float previous_linear =
                    texelFetch(history_texture, prev_pixel, 0).a;
                const float expected_linear = LinearizeDepth(clamp(prev_ndc_h.z, 0.0, 1.0));
                const float depth_tolerance = max(0.02, expected_linear * 0.02);
                const bool depth_match =
                    abs(previous_linear - expected_linear) <= depth_tolerance;
                const float max_current =
                    max(max(current.r, current.g), current.b);
                const bool is_edge = spread > max(0.01, max_current * 0.1);
                if (depth_match || is_edge) {
                    history = clipped;
                    blend_current = clamp(frame.taa_params.y, 0.01, 1.0);
                }
            }
        }
    }
    const vec3 resolved = mix(history, current, blend_current);
    out_color = vec4(resolved, current_linear);
}
