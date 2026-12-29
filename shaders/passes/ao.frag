#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require

#include "shaders/common/bindings.glsl"
#include "shaders/common/pass_bindings.glsl"
#include "shaders/common/brdf_core.glsl"

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

const uint kSampleCount = 16u;

float InterleavedGradientNoise(int x, int y) {
    return fract(52.9829189 * fract(0.06711056 * float(x) + 0.00583715 * float(y)));
}

vec3 WorldPosition(ivec2 pixel, float depth) {
    // Vulkan NDC with the projection Y flip: clip y is -1 at the top row.
    const vec2 ndc = vec2(2.0 * (float(pixel.x) + 0.5) / frame.viewport_size.x - 1.0,
                          2.0 * (float(pixel.y) + 0.5) / frame.viewport_size.y - 1.0);
    const vec4 world = camera.inv_view_proj * vec4(ndc, depth, 1.0);
    return world.xyz / world.w;
}

// Screen-space ambient occlusion reconstructed from depth and the compact
// GBuffer normal, sampled in view space with a rotated hemisphere kernel.
// Combined with the material occlusion term in the lighting/forward passes.
void main() {
    const ivec2 pixel = ivec2(gl_FragCoord.xy);
    const float depth = texelFetch(depth_texture, pixel, 0).x;
    if (depth >= 0.9999) {
        out_color = vec4(1.0, 1.0, 1.0, 1.0);
        return;
    }
    const vec3 world_pos = WorldPosition(pixel, depth);
    const vec3 view_pos = (camera.view * vec4(world_pos, 1.0)).xyz;
    const vec4 normal_rough = texelFetch(gbuffer_normal_rough, pixel, 0);
    const vec3 normal_world = OctDecode(normal_rough.xy);
    const vec3 normal_view = normalize(mat3(camera.view) * normal_world);

    const float radius = clamp(-view_pos.z * 0.06, 0.02, 2.0);
    const float bias = radius * 0.02 + 0.001;

    const vec3 up = abs(normal_view.z) < 0.99 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    const vec3 tangent = normalize(cross(up, normal_view));
    const vec3 bitangent = cross(normal_view, tangent);
    const mat3 inv_view_rotation = transpose(mat3(camera.view));
    const float noise = InterleavedGradientNoise(pixel.x, pixel.y) * 6.2831853;

    float occlusion = 0.0;
    for (uint i = 0u; i < kSampleCount; ++i) {
        const float fi = float(i);
        const float r = sqrt((fi + 0.5) / float(kSampleCount));
        const float theta = fi * 2.39996323 + noise;
        const float x = cos(theta) * r;
        const float y = sin(theta) * r;
        const float z = sqrt(max(1.0 - r * r, 0.0));
        const vec3 offset_view =
            (tangent * x + bitangent * y + normal_view * z) * radius * (0.25 + 0.75 * r);
        const vec3 sample_view = view_pos + offset_view;
        const vec3 sample_world = camera.camera_pos.xyz + inv_view_rotation * sample_view;
        const vec4 clip = camera.view_proj * vec4(sample_world, 1.0);
        if (clip.w <= 0.0) {
            continue;
        }
        const vec2 ndc = clip.xy / clip.w;
        // Framebuffer uv with origin at the top row (matches the Y-flipped VP).
        const vec2 uv = ndc * 0.5 + 0.5;
        if (uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
            continue;
        }
        const ivec2 neighbor_pixel_raw = ivec2(uv * frame.viewport_size.xy);
        const ivec2 neighbor_pixel =
            clamp(neighbor_pixel_raw, ivec2(0), ivec2(frame.viewport_size.xy) - ivec2(1));
        const float neighbor_depth = texelFetch(depth_texture, neighbor_pixel, 0).x;
        if (neighbor_depth >= 0.9999) {
            continue;
        }
        const vec4 neighbor_world4 = camera.inv_view_proj *
                                     vec4(ndc, neighbor_depth, 1.0);
        const vec3 neighbor_world = neighbor_world4.xyz / neighbor_world4.w;
        const vec3 neighbor_view = (camera.view * vec4(neighbor_world, 1.0)).xyz;
        const float diff = neighbor_view.z - sample_view.z;
        if (diff > bias && diff < radius * 2.0) {
            occlusion += 1.0 - smoothstep(0.0, radius * 2.0, diff);
        }
    }
    const float ao = clamp(1.0 - occlusion / float(kSampleCount) * 1.25, 0.0, 1.0);
    out_color = vec4(ao, ao, ao, 1.0);
}
