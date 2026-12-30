#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_EXT_samplerless_texture_functions : require
#extension GL_GOOGLE_include_directive : require

#include "shaders/common/bindings.glsl"
#include "shaders/common/pass_bindings.glsl"
#include "shaders/common/brdf.glsl"
#include "shaders/common/lighting.glsl"
#include "shaders/common/material.glsl"
#include "shaders/common/shadow.glsl"

layout(location = 0) in vec3 v_world_pos;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec2 v_uv;
layout(location = 3) in vec4 v_tangent;
layout(location = 4) flat in uint v_material_index;

layout(location = 0) out vec4 out_color;

void main() {
    MaterialSurface surface;
    if (!EvaluateMaterial(LoadMaterial(v_material_index), v_normal, v_tangent.xyz,
                          v_tangent.w, v_uv, v_world_pos, gl_FrontFacing, surface)) {
        discard;
    }

    const int debug_mode = int(frame.misc.z + 0.5);
    if (debug_mode == 1) {
        out_color = vec4(surface.base_color, surface.alpha);
        return;
    } else if (debug_mode == 2) {
        out_color = vec4(surface.normal * 0.5 + 0.5, surface.alpha);
        return;
    } else if (debug_mode == 3) {
        out_color = vec4(vec3(surface.metallic), surface.alpha);
        return;
    } else if (debug_mode == 4) {
        out_color = vec4(vec3(surface.roughness), surface.alpha);
        return;
    } else if (debug_mode >= 5) {
        const vec2 cell = floor(v_uv * 8.0);
        const float checker = mod(cell.x + cell.y, 2.0);
        out_color = vec4(mix(vec3(0.15), vec3(0.85), checker), surface.alpha);
        return;
    }

    if (surface.unlit) {
        out_color = vec4(surface.base_color + surface.emissive, surface.alpha);
        return;
    }

    // Combine the material occlusion with the screen-space AO target.
    surface.occlusion *= texelFetch(ao_texture, ivec2(gl_FragCoord.xy), 0).x;

    const vec3 view_pos = (camera.view * vec4(v_world_pos, 1.0)).xyz;
    const vec3 view_dir = normalize(camera.camera_pos.xyz - v_world_pos);
    const vec3 light_vec = normalize(lighting.light_dir.xyz);
    const vec3 half_dir = normalize(view_dir + light_vec);
    const float n_dot_v = max(dot(surface.normal, view_dir), 1e-4);
    const float n_dot_l = max(dot(surface.normal, light_vec), 0.0);
    const float v_dot_h = max(dot(view_dir, half_dir), 0.0);
    const float shadow = ShadowVisibility(v_world_pos, surface.normal, view_pos);

    const vec3 f0 = mix(vec3(surface.f0_scalar), surface.base_color, surface.metallic);
    const vec3 fresnel = FresnelSchlick(v_dot_h, f0);
    const vec3 specular =
        SpecularBRDF(surface.normal, view_dir, light_vec, f0, surface.roughness);
    const vec3 diffuse = surface.base_color * (1.0 - surface.metallic) *
                         (vec3(1.0) - fresnel) * kInvPi;

    const vec3 cc_fresnel = FresnelSchlick(v_dot_h, vec3(0.04));
    const vec3 clearcoat_spec =
        surface.clearcoat > 0.0
            ? ClearcoatBRDF(surface.normal, view_dir, light_vec, surface.clearcoat_roughness)
            : vec3(0.0);
    const vec3 base_attenuation = vec3(1.0) - surface.clearcoat * cc_fresnel;
    vec3 color = (base_attenuation * (diffuse + specular) + surface.clearcoat * clearcoat_spec) *
                 lighting.light_color.rgb * n_dot_l * shadow;
    color += EvaluateLocalLights(v_world_pos, view_pos, surface.normal, view_dir,
                                 surface.base_color, surface.metallic, surface.roughness, f0,
                                 surface.clearcoat, surface.clearcoat_roughness);

    const float env_intensity = lighting.env_params.x;
    if (env_intensity > 0.001) {
        const vec3 irradiance = SampleIrradiance(surface.normal);
        const vec3 f_ibl =
            FresnelSchlickRoughness(n_dot_v, f0, surface.roughness);
        const vec3 diffuse_ibl =
            EvaluateDiffuseIBL(surface.base_color, surface.metallic, surface.occlusion,
                               irradiance) *
            (vec3(1.0) - f_ibl);
        const vec3 reflect_dir = reflect(-view_dir, surface.normal);
        const vec3 prefiltered = SamplePrefilteredEnv(reflect_dir, surface.roughness);
        const vec3 specular_ibl = EvaluateSpecularIBL(f0, n_dot_v, surface.roughness,
                                                      prefiltered, surface.occlusion);

        const vec3 cc_f_ibl =
            FresnelSchlickRoughness(n_dot_v, vec3(0.04), surface.clearcoat_roughness);
        const vec3 cc_prefiltered =
            SamplePrefilteredEnv(reflect_dir, surface.clearcoat_roughness);
        const vec2 cc_dfg = SampleDFG(vec2(n_dot_v, surface.clearcoat_roughness));
        const vec3 cc_specular_ibl =
            cc_prefiltered * (vec3(0.04) * cc_dfg.x + cc_dfg.y) * surface.clearcoat *
            mix(1.0, surface.occlusion, 0.75);
        const vec3 cc_attenuation = vec3(1.0) - surface.clearcoat * cc_f_ibl;

        color += env_intensity *
                 (cc_attenuation * (diffuse_ibl + specular_ibl) + cc_specular_ibl);
    }

    color += surface.emissive;
    out_color = vec4(color, surface.alpha);
}
