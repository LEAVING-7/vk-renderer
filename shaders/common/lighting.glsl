// Direct illumination from point and spot lights stored in the per-frame light
// table. Brute-force loop over all active local lights; clustered light
// assignment is a later milestone. Requires bindings.glsl, brdf_core.glsl (or
// brdf.glsl) to be included first.

vec3 EvaluateLocalLights(vec3 world_pos, vec3 normal, vec3 view_dir, vec3 base_color,
                         float metallic, float roughness, vec3 f0, float clearcoat,
                         float clearcoat_roughness) {
    const uint count = frame.light_count;
    if (count == 0u) {
        return vec3(0.0);
    }
    SceneLightBuffer light_table = SceneLightBuffer(frame.light_table);
    vec3 sum = vec3(0.0);
    for (uint i = 0u; i < count; ++i) {
        const SceneLightData light = light_table.lights[i];
        const vec3 to_light = light.position_range.xyz - world_pos;
        const float dist2 = max(dot(to_light, to_light), 1e-6);
        const float range = max(light.position_range.w, 1e-4);
        if (dist2 >= range * range) {
            continue;
        }
        const float dist = sqrt(dist2);
        const vec3 light_dir = to_light / dist;
        const float n_dot_l = max(dot(normal, light_dir), 0.0);
        if (n_dot_l <= 0.0) {
            continue;
        }
        // Inverse-square falloff with a smooth window to zero at `range`.
        const float ratio = dist / range;
        const float ratio2 = ratio * ratio;
        const float window = clamp(1.0 - ratio2 * ratio2, 0.0, 1.0);
        float attenuation = window * window / max(dist2, 1e-4);
        if (light.type_params.x == 1u) {
            // Spot: direction_outer.xyz is the emission direction; -light_dir
            // points from the light towards the shaded surface.
            const float cos_outer = light.direction_outer.w;
            const float cos_inner = max(light.color_inner.w, cos_outer + 1e-4);
            const float cos_angle = dot(-light_dir, light.direction_outer.xyz);
            attenuation *= smoothstep(cos_outer, cos_inner, cos_angle);
            if (attenuation <= 0.0) {
                continue;
            }
        }
        const vec3 radiance = light.color_inner.rgb * attenuation;
        const vec3 half_dir = normalize(view_dir + light_dir);
        const float v_dot_h = max(dot(view_dir, half_dir), 0.0);
        const vec3 fresnel = FresnelSchlick(v_dot_h, f0);
        const vec3 specular = SpecularBRDF(normal, view_dir, light_dir, f0, roughness);
        const vec3 diffuse =
            base_color * (1.0 - metallic) * (vec3(1.0) - fresnel) * kInvPi;
        const vec3 cc_fresnel = FresnelSchlick(v_dot_h, vec3(0.04));
        const vec3 clearcoat_spec =
            clearcoat > 0.0 ? ClearcoatBRDF(normal, view_dir, light_dir, clearcoat_roughness)
                            : vec3(0.0);
        const vec3 base_attenuation = vec3(1.0) - clearcoat * cc_fresnel;
        sum += (base_attenuation * (diffuse + specular) + clearcoat * clearcoat_spec) * radiance *
               n_dot_l;
    }
    return sum;
}
