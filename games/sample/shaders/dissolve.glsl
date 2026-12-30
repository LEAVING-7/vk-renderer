// Example custom material: animated procedural dissolve with an unlit tint.
// Linked shadow pass uses the same EvaluateSurface() so holes cast matching
// shadows.

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer DissolveParams {
    vec4 tint;
    float threshold;
    float pad0;
    float pad1;
    float pad2;
};

bool EvaluateSurface(SurfaceInput i, uint64_t params, out MaterialSurface s) {
    DissolveParams p = DissolveParams(params);
    const float wave = fract(i.world_pos.x * 0.7 + i.world_pos.y * 1.1 + i.world_pos.z * 0.5);
    if (wave < p.threshold + (i.custom.x - 0.5) * 0.5) {
        return false;
    }
    s.base_color = p.tint.rgb;
    s.alpha = 1.0;
    s.metallic = 0.0;
    s.roughness = 0.6;
    s.normal = normalize(i.geom_normal);
    s.emissive = vec3(0.0);
    s.occlusion = 1.0;
    s.f0_scalar = 0.04;
    s.clearcoat = 0.0;
    s.clearcoat_roughness = 0.04;
    s.unlit = true;
    return true;
}
