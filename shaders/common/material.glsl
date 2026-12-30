// Material loading and bindless sampling helpers.

#include "shaders/include/vkr/surface.glsl"

vec4 SampleBindless(uint tex, uint samp, vec2 uv) {
    return texture(sampler2D(nonuniformEXT(sampledImages[tex]), nonuniformEXT(samplers[samp])),
                   uv);
}

// Material table slots are a fixed 256 bytes; the PBR parameter block starts
// at the slot base. Custom material types cast the same slot to their own
// layout (e.g. `MyParams(frame.material_table + uint64_t(index) * 256ul)`).
MaterialData LoadMaterial(uint index) {
    return MaterialBuffer(frame.material_table + uint64_t(index) * 256ul).materials[0];
}

// TBN normal mapping: uses the vertex tangent when present, otherwise a
// screen-derivative cotangent frame (Mikkelsen's perturbNormal2Arb).
vec3 ApplyNormalMap(vec3 normal, vec3 tangent, float tangent_w, vec2 uv, vec3 texel,
                    float normal_scale, vec3 world_pos) {
    vec3 map_normal = texel * 2.0 - 1.0;
    map_normal.xy *= normal_scale;
    const vec3 t = normalize(tangent);
    if (length(tangent) > 0.5) {
        const vec3 b = cross(normal, t) * tangent_w;
        return normalize(t * map_normal.x + b * map_normal.y + normal * map_normal.z);
    }
    const vec3 q0 = dFdx(world_pos);
    const vec3 q1 = dFdy(world_pos);
    const vec2 st0 = dFdx(uv);
    const vec2 st1 = dFdy(uv);
    const vec3 s = normalize(q0 * st1.t - q1 * st0.t);
    const vec3 tt = normalize(-q0 * st1.s + q1 * st0.s);
    return normalize(s * map_normal.x + tt * map_normal.y + normal * map_normal.z);
}

// Evaluates the material channels at a fragment. Returns false when the
// fragment should be discarded by alpha test.
bool EvaluateMaterial(const MaterialData material, vec3 geom_normal, vec3 tangent,
                      float tangent_w, vec2 uv, vec3 world_pos, bool front_facing,
                      out MaterialSurface surface) {
    vec4 base = material.base_color;
    if (material.tex_flags.x != 0u) {
        base *= SampleBindless(material.texture_indices.x, material.sampler_indices.x, uv);
    }
    if (material.params2.z > 0.5 && material.params2.z < 1.5 &&
        base.a < material.params0.z) {
        return false;
    }

    float metallic = material.params0.x;
    float roughness = clamp(material.params0.y, 0.04, 1.0);
    if (material.tex_flags.y != 0u) {
        const vec2 metal_rough =
            SampleBindless(material.texture_indices.y, material.sampler_indices.y, uv).gb;
        metallic = clamp(metallic * metal_rough.x, 0.0, 1.0);
        roughness = clamp(roughness * metal_rough.y, 0.04, 1.0);
    }

    vec3 normal = normalize(geom_normal);
    if (material.tex_flags.z != 0u) {
        const vec3 texel =
            SampleBindless(material.texture_indices.z, material.sampler_indices.z, uv).rgb;
        normal = ApplyNormalMap(normal, tangent, tangent_w, uv, texel,
                                material.params0.w, world_pos);
    }
    if (!front_facing) {
        normal = -normal;
    }

    vec3 emissive = material.emissive.rgb;
    if (material.tex_flags.w != 0u) {
        emissive *= SampleBindless(material.texture_indices.w, material.sampler_indices.w, uv)
                        .rgb;
    }

    float occlusion = 1.0;
    if (material.tex_flags2.x != 0u) {
        const float ao =
            SampleBindless(material.texture_indices2.x, material.sampler_indices2.x, uv).r;
        occlusion = mix(1.0, ao, clamp(material.params2.w, 0.0, 1.0));
    }

    const vec3 f0 = material.params1.rgb;
    surface.base_color = base.rgb;
    surface.alpha = base.a;
    surface.metallic = metallic;
    surface.roughness = roughness;
    surface.normal = normal;
    surface.emissive = emissive;
    surface.occlusion = occlusion;
    surface.f0_scalar = clamp(dot(f0, vec3(0.2126, 0.7152, 0.0722)), 0.0, 1.0);
    surface.clearcoat = clamp(material.params1.w, 0.0, 1.0);
    surface.clearcoat_roughness = clamp(material.params2.x, 0.04, 1.0);
    surface.unlit = material.params2.y > 0.5;
    return true;
}
