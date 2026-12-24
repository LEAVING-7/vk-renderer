// Cascaded shadow map sampling. Requires pass_bindings.glsl (shadow_map) and
// bindings.glsl (lighting, camera) to be included first.

int SelectShadowCascade(vec3 view_pos) {
    const float view_depth = -view_pos.z;
    if (view_depth < lighting.cascade_splits.x) {
        return 0;
    }
    if (view_depth < lighting.cascade_splits.y) {
        return 1;
    }
    return 2;
}

float SampleShadowCascade(vec3 world_pos, vec3 normal, int cascade) {
    const float texel_world = lighting.cascade_texel[cascade];
    const vec3 offset_pos = world_pos + normal * (texel_world * 1.5);
    const mat4 light_vp = lighting.light_view_proj[cascade];
    const vec4 light_pos = light_vp * vec4(offset_pos, 1.0);
    const vec3 proj = light_pos.xyz / light_pos.w;
    const vec2 uv = proj.xy * 0.5 + 0.5;
    if (proj.z < 0.0 || proj.z > 1.0 || uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 ||
        uv.y > 1.0) {
        return 1.0;
    }
    const float texel = 1.0 / lighting.shadow_params.z;
    const float layer = float(cascade);
    float visibility = 0.0;
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dy = -1; dy <= 1; ++dy) {
            visibility +=
                texture(shadow_map, vec4(uv + vec2(dx, dy) * texel, layer, proj.z));
        }
    }
    return visibility / 9.0;
}

float ShadowVisibility(vec3 world_pos, vec3 normal, vec3 view_pos) {
    if (lighting.shadow_params.x < 0.5) {
        return 1.0;
    }
    const int cascade = SelectShadowCascade(view_pos);
    return SampleShadowCascade(world_pos, normal, cascade);
}
