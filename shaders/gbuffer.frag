#version 450
#extension GL_EXT_nonuniform_qualifier : require

// Bindless sampled images / samplers (set 2, bindings 0 and 3).
layout(set = 2, binding = 0) uniform texture2D sampledImages[];
layout(set = 2, binding = 3) uniform sampler samplers[];

struct MaterialData {
    vec4 base_color;
    vec4 emissive;
    vec4 params0;           // metallic, roughness, alpha_cutoff, normal_scale
    vec4 params1;           // dielectric F0 rgb, clearcoat
    vec4 params2;           // clearcoat_roughness, unlit, alpha mode, unused
    uvec4 texture_indices;  // bindless indices into set 2
    uvec4 sampler_indices;
    uvec4 tex_flags;
};

layout(set = 3, binding = 0, std430) readonly buffer MaterialBuffer {
    MaterialData materials[];
} material_ssbo;

layout(location = 0) in vec3 v_world_pos;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec2 v_uv;
layout(location = 3) in vec4 v_tangent;
layout(location = 4) flat in uint v_material_index;

// MRT layout (all attachments are cleared every frame; sky pixels are
// recognized in the lighting pass by depth == 1).
layout(location = 0) out vec4 out_albedo;        // rgb: base color, a: metallic
layout(location = 1) out vec4 out_normal_rough;  // rgb: world normal, a: roughness
layout(location = 2) out vec4 out_emissive_cc;   // rgb: emissive, a: clearcoat
layout(location = 3) out uvec4 out_material_id;  // x: material index into the SSBO

vec4 SampleBindless(uint tex, uint samp, vec2 uv) {
    return texture(sampler2D(nonuniformEXT(sampledImages[tex]), nonuniformEXT(samplers[samp])),
                   uv);
}

// Perturbs the interpolated normal with a tangent-space normal-map sample.
// Uses the vertex tangent when present, otherwise a screen-derivative
// cotangent frame (Mikkelsen's perturbNormal2Arb).
vec3 ApplyNormalMap(vec3 normal, vec3 tangent, float tangent_w, vec2 uv, vec3 texel,
                    float normal_scale) {
    vec3 map_normal = texel * 2.0 - 1.0;
    map_normal.xy *= normal_scale;
    vec3 t = normalize(tangent);
    if (length(tangent) > 0.5) {
        const vec3 b = cross(normal, t) * tangent_w;
        return normalize(t * map_normal.x + b * map_normal.y + normal * map_normal.z);
    }
    const vec3 q0 = dFdx(v_world_pos);
    const vec3 q1 = dFdy(v_world_pos);
    const vec2 st0 = dFdx(uv);
    const vec2 st1 = dFdy(uv);
    const vec3 s = normalize(q0 * st1.t - q1 * st0.t);
    const vec3 tt = normalize(-q0 * st1.s + q1 * st0.s);
    return normalize(s * map_normal.x + tt * map_normal.y + normal * map_normal.z);
}

void main() {
    const MaterialData material = material_ssbo.materials[v_material_index];

    vec4 base = material.base_color;
    if (material.tex_flags.x != 0u) {
        base *= SampleBindless(material.texture_indices.x, material.sampler_indices.x, v_uv);
    }
    // Alpha-tested materials (alpha mode 1) discard below the cutoff.
    if (material.params2.z > 0.5 && material.params2.z < 1.5 && base.a < material.params0.z) {
        discard;
    }

    float metallic = material.params0.x;
    float roughness = clamp(material.params0.y, 0.04, 1.0);
    if (material.tex_flags.y != 0u) {
        const vec2 metal_rough = SampleBindless(material.texture_indices.y,
                                                material.sampler_indices.y, v_uv)
                                     .gb;
        metallic = clamp(metallic * metal_rough.x, 0.0, 1.0);
        roughness = clamp(roughness * metal_rough.y, 0.04, 1.0);
    }

    vec3 normal = normalize(v_normal);
    if (material.tex_flags.z != 0u) {
        const vec3 texel = SampleBindless(material.texture_indices.z,
                                          material.sampler_indices.z, v_uv)
                               .rgb;
        normal = ApplyNormalMap(normal, v_tangent.xyz, v_tangent.w, v_uv, texel,
                                material.params0.w);
    }
    if (!gl_FrontFacing) {
        normal = -normal;
    }

    vec3 emissive_term = material.emissive.rgb;
    if (material.tex_flags.w != 0u) {
        emissive_term *= SampleBindless(material.texture_indices.w,
                                        material.sampler_indices.w, v_uv)
                             .rgb;
    }

    out_albedo = vec4(base.rgb, metallic);
    out_normal_rough = vec4(normal, roughness);
    out_emissive_cc = vec4(emissive_term, material.params1.w);
    out_material_id = uvec4(v_material_index, 0u, 0u, 0u);
}
