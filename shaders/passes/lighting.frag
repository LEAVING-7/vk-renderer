#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_GOOGLE_include_directive : require
#extension GL_EXT_samplerless_texture_functions : require

#include "shaders/common/bindings.glsl"
#include "shaders/common/pass_bindings.glsl"
#include "shaders/common/brdf.glsl"
#include "shaders/common/lighting.glsl"
#include "shaders/common/shadow.glsl"

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

void main() {
    const ivec2 pixel = ivec2(gl_FragCoord.xy);
    const float depth = texelFetch(depth_texture, pixel, 0).x;

    // Sky / cleared pixels: no geometry wrote the GBuffer this frame.
    if (depth >= 1.0) {
        out_color = vec4(frame.clear_color.rgb, 1.0);
        return;
    }

    // Reconstruct world position from depth (Vulkan NDC z in [0,1]). The
    // projection carries the Vulkan Y flip (MatPerspective negates proj[1][1]),
    // so clip-space y is -1 at the top row: ndc.y grows downward here.
    const vec2 ndc = vec2(2.0 * (float(pixel.x) + 0.5) / frame.viewport_size.x - 1.0,
                          2.0 * (float(pixel.y) + 0.5) / frame.viewport_size.y - 1.0);
    const vec4 world4 = camera.inv_view_proj * vec4(ndc, depth, 1.0);
    const vec3 world_pos = world4.xyz / world4.w;
    const vec3 view_pos = (camera.view * vec4(world_pos, 1.0)).xyz;

    const vec4 albedo_ao = texelFetch(gbuffer_albedo_ao, pixel, 0);
    const vec3 base = albedo_ao.rgb;
    const float screen_ao = texelFetch(ao_texture, pixel, 0).r;
    const float occlusion = albedo_ao.a * screen_ao;
    const vec4 normal_rough = texelFetch(gbuffer_normal_rough, pixel, 0);
    const vec3 normal = OctDecode(normal_rough.xy);
    const float roughness = clamp(normal_rough.z, 0.04, 1.0);
    const int flags = int(floor(normal_rough.w * 3.0 + 0.5));
    const bool unlit = (flags & 1) != 0;
    const vec4 surface = texelFetch(gbuffer_surface, pixel, 0);
    const float metallic = surface.r;
    const float clearcoat = surface.g;
    const float clearcoat_roughness = clamp(surface.b, 0.04, 1.0);
    const float f0_scalar = surface.a;
    const vec3 emissive = texelFetch(gbuffer_emissive, pixel, 0).rgb;

    // Debug display overrides bypass lighting (tonemap skips ACES for them).
    const int debug_mode = int(frame.misc.z + 0.5);
    if (debug_mode == 1) {
        out_color = vec4(base, 1.0);
        return;
    } else if (debug_mode == 2) {
        out_color = vec4(normal * 0.5 + 0.5, 1.0);
        return;
    } else if (debug_mode == 3) {
        out_color = vec4(metallic);
        return;
    } else if (debug_mode == 4) {
        out_color = vec4(roughness);
        return;
    } else if (debug_mode >= 5) {
        const vec2 cell = floor(world_pos.xz * 2.0 + world_pos.y * 1.5);
        const float checker = mod(cell.x + cell.y, 2.0);
        out_color = vec4(mix(vec3(0.15), vec3(0.85), checker), 1.0);
        return;
    }

    if (unlit) {
        out_color = vec4(base + emissive, 1.0);
        return;
    }

    const vec3 view_dir = normalize(camera.camera_pos.xyz - world_pos);
    const vec3 light_vec = normalize(lighting.light_dir.xyz);
    const vec3 half_dir = normalize(view_dir + light_vec);
    const float n_dot_v = max(dot(normal, view_dir), 1e-4);
    const float n_dot_l = max(dot(normal, light_vec), 0.0);
    const float v_dot_h = max(dot(view_dir, half_dir), 0.0);
    const float shadow = ShadowVisibility(world_pos, normal, view_pos);

    // Base dielectric/metal layer. Colored specular F0 is intentionally
    // collapsed to a scalar in the compact GBuffer.
    const vec3 f0 = mix(vec3(f0_scalar), base, metallic);
    const vec3 fresnel = FresnelSchlick(v_dot_h, f0);
    const vec3 specular = SpecularBRDF(normal, view_dir, light_vec, f0, roughness);
    const vec3 diffuse =
        base * (1.0 - metallic) * (vec3(1.0) - fresnel) * kInvPi;

    // Clearcoat layer attenuates the base layer by its Fresnel term.
    const vec3 cc_fresnel = FresnelSchlick(v_dot_h, vec3(0.04));
    const vec3 clearcoat_spec =
        clearcoat > 0.0 ? ClearcoatBRDF(normal, view_dir, light_vec, clearcoat_roughness) : vec3(0.0);
    const vec3 base_attenuation = vec3(1.0) - clearcoat * cc_fresnel;
    vec3 color = (base_attenuation * (diffuse + specular) + clearcoat * clearcoat_spec) *
                 lighting.light_color.rgb * n_dot_l * shadow;
    color += EvaluateLocalLights(world_pos, view_pos, normal, view_dir, base, metallic, roughness,
                                 f0, clearcoat, clearcoat_roughness);

    // Formal split-sum IBL: SH9 irradiance cubemap + GGX prefiltered cubemap +
    // DFG LUT with multiple-scattering energy compensation.
    const float env_intensity = lighting.env_params.x;
    if (env_intensity > 0.001) {
        const vec3 irradiance = SampleIrradiance(normal);
        const vec3 f_ibl = FresnelSchlickRoughness(n_dot_v, f0, roughness);
        const vec3 diffuse_ibl =
            EvaluateDiffuseIBL(base, metallic, occlusion, irradiance) * (vec3(1.0) - f_ibl);
        const vec3 reflect_dir = reflect(-view_dir, normal);
        const vec3 prefiltered = SamplePrefilteredEnv(reflect_dir, roughness);
        const vec3 specular_ibl =
            EvaluateSpecularIBL(f0, n_dot_v, roughness, prefiltered, occlusion);

        const vec3 cc_f_ibl =
            FresnelSchlickRoughness(n_dot_v, vec3(0.04), clearcoat_roughness);
        const vec3 cc_prefiltered = SamplePrefilteredEnv(reflect_dir, clearcoat_roughness);
        const vec2 cc_dfg = SampleDFG(vec2(n_dot_v, clearcoat_roughness));
        const vec3 cc_specular_ibl =
            cc_prefiltered * (vec3(0.04) * cc_dfg.x + cc_dfg.y) * clearcoat *
            mix(1.0, occlusion, 0.75);
        const vec3 cc_attenuation = vec3(1.0) - clearcoat * cc_f_ibl;

        color += env_intensity *
                 (cc_attenuation * (diffuse_ibl + specular_ibl) + cc_specular_ibl);
    }

    color += emissive;
    out_color = vec4(color, 1.0);
}
