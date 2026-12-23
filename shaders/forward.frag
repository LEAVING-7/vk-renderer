#version 450
#extension GL_EXT_nonuniform_qualifier : require

// Forward shading for transparent (BLEND) materials: runs after the deferred
// lighting pass (which wrote the opaque HDR image) and alpha-blends linear
// HDR radiance into the same target. Tonemapping is deferred to the final
// tonemap pass, which also covers this output.

layout(set = 0, binding = 0) uniform CameraData {
    mat4 view_proj;
    mat4 inv_view_proj;
    vec4 camera_pos;
    vec4 proj_params;
} camera;

layout(set = 0, binding = 1) uniform FrameData {
    vec4 viewport_size;
    vec4 misc;  // time, frame index, debug mode, exposure
    vec4 clear_color;
    uvec4 env_indices;
} frame;

layout(set = 0, binding = 2) uniform LightingData {
    vec4 light_dir;
    vec4 light_color;
    mat4 light_view_proj;
    vec4 shadow_params;  // x: enabled, y: shadow texel world size, z: map size
    vec4 env_params;     // x: environment IBL intensity
} lighting;

layout(set = 1, binding = 3) uniform sampler2DShadow shadow_map;

layout(set = 2, binding = 0) uniform texture2D sampledImages[];
layout(set = 2, binding = 3) uniform sampler samplers[];

struct MaterialData {
    vec4 base_color;
    vec4 emissive;
    vec4 params0;
    vec4 params1;  // dielectric F0 rgb, clearcoat
    vec4 params2;  // clearcoat_roughness, unlit, alpha mode, unused
    uvec4 texture_indices;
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

layout(location = 0) out vec4 out_color;

const float kPi = 3.14159265359;

float DistributionGGX(float n_dot_h, float roughness) {
    const float alpha = roughness * roughness;
    const float alpha2 = alpha * alpha;
    const float denom = n_dot_h * n_dot_h * (alpha2 - 1.0) + 1.0;
    return alpha2 / (kPi * denom * denom);
}

float GeometrySchlickGGX(float n_dot_v, float roughness) {
    const float r = roughness + 1.0;
    const float k = r * r / 8.0;
    return n_dot_v / (n_dot_v * (1.0 - k) + k);
}

vec3 FresnelSchlick(float cos_theta, vec3 f0) {
    return f0 + (1.0 - f0) * pow(clamp(1.0 - cos_theta, 0.0, 1.0), 5.0);
}

vec4 SampleBindless(uint tex, uint samp, vec2 uv) {
    return texture(sampler2D(nonuniformEXT(sampledImages[tex]), nonuniformEXT(samplers[samp])),
                   uv);
}

// Perturbs the interpolated normal with a tangent-space normal-map sample.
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

// 3x3 PCF visibility from the directional shadow map.
float ShadowVisibility(vec3 world_pos, vec3 normal) {
    const vec3 offset_pos = world_pos + normal * (lighting.shadow_params.y * 1.5);
    const vec4 light_pos = lighting.light_view_proj * vec4(offset_pos, 1.0);
    const vec3 proj = light_pos.xyz / light_pos.w;
    const vec2 uv = proj.xy * 0.5 + 0.5;
    if (proj.z < 0.0 || proj.z > 1.0 || uv.x < 0.0 || uv.x > 1.0 || uv.y < 0.0 || uv.y > 1.0) {
        return 1.0;
    }
    const float texel = 1.0 / lighting.shadow_params.z;
    float visibility = 0.0;
    for (int dx = -1; dx <= 1; ++dx) {
        for (int dy = -1; dy <= 1; ++dy) {
            visibility += texture(shadow_map, vec3(uv + vec2(dx, dy) * texel, proj.z));
        }
    }
    return visibility / 9.0;
}

// Equirectangular UV for a direction (matches MakeProceduralEnvironment).
vec2 EnvUV(vec3 dir) {
    return vec2(atan(dir.z, dir.x) / 6.2831853 + 0.5, acos(clamp(dir.y, -1.0, 1.0)) / 3.14159265);
}

vec4 SampleEnvironment(vec3 dir, float lod) {
    return textureLod(
        sampler2D(nonuniformEXT(sampledImages[frame.env_indices.x]),
                  nonuniformEXT(samplers[frame.env_indices.y])),
        EnvUV(dir), lod);
}

void main() {
    const MaterialData material = material_ssbo.materials[v_material_index];

    vec4 base = material.base_color;
    if (material.tex_flags.x != 0u) {
        base *= SampleBindless(material.texture_indices.x, material.sampler_indices.x, v_uv);
    }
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

    vec3 tangent = v_tangent.xyz;
    vec3 normal = normalize(v_normal);
    if (material.tex_flags.z != 0u) {
        const vec3 texel = SampleBindless(material.texture_indices.z,
                                          material.sampler_indices.z, v_uv)
                               .rgb;
        normal = ApplyNormalMap(normal, tangent, v_tangent.w, v_uv, texel, material.params0.w);
    }
    if (!gl_FrontFacing) {
        normal = -normal;
    }

    // Debug display overrides: same inspection views as the lighting pass.
    const int debug_mode = int(frame.misc.z + 0.5);
    if (debug_mode == 1) {
        out_color = vec4(base.rgb, base.a);
        return;
    } else if (debug_mode == 2) {
        out_color = vec4(normal * 0.5 + 0.5, base.a);
        return;
    } else if (debug_mode == 3) {
        out_color = vec4(metallic, metallic, metallic, base.a);
        return;
    } else if (debug_mode == 4) {
        out_color = vec4(roughness, roughness, roughness, base.a);
        return;
    } else if (debug_mode >= 5) {
        const vec2 cell = floor(v_uv * 8.0);
        const float checker = mod(cell.x + cell.y, 2.0);
        out_color = vec4(mix(vec3(0.15), vec3(0.85), checker), base.a);
        return;
    }

    if (material.params2.y > 0.5) {  // KHR_materials_unlit
        out_color = vec4(base.rgb + material.emissive.rgb, base.a);
        return;
    }

    const vec3 view_dir = normalize(camera.camera_pos.xyz - v_world_pos);
    const vec3 light_vec = normalize(lighting.light_dir.xyz);
    const vec3 half_dir = normalize(view_dir + light_vec);
    const float n_dot_v = max(dot(normal, view_dir), 0.0);
    const float n_dot_l = max(dot(normal, light_vec), 0.0);
    const float n_dot_h = max(dot(normal, half_dir), 0.0);
    const float v_dot_h = max(dot(view_dir, half_dir), 0.0);

    const vec3 f0 = mix(material.params1.rgb, base.rgb, metallic);
    const float distribution = DistributionGGX(n_dot_h, roughness);
    const float geometry =
        GeometrySchlickGGX(n_dot_v, roughness) * GeometrySchlickGGX(n_dot_l, roughness);
    const vec3 fresnel = FresnelSchlick(v_dot_h, f0);
    const vec3 specular = (distribution * geometry * fresnel) / max(4.0 * n_dot_v * n_dot_l, 1e-4);

    const float shadow =
        mix(1.0, ShadowVisibility(v_world_pos, normal), lighting.shadow_params.x);
    const vec3 diffuse = base.rgb * (1.0 - metallic) / kPi;
    vec3 color = (diffuse + specular) * lighting.light_color.rgb * n_dot_l * shadow;

    const float clearcoat = material.params1.w;
    if (clearcoat > 0.0) {
        const float cc_roughness = clamp(material.params2.x, 0.04, 1.0);
        const float cc_d = DistributionGGX(n_dot_h, cc_roughness);
        const float cc_g =
            GeometrySchlickGGX(n_dot_v, cc_roughness) * GeometrySchlickGGX(n_dot_l, cc_roughness);
        const vec3 cc_f = FresnelSchlick(v_dot_h, vec3(0.04));
        const vec3 cc_specular =
            (cc_d * cc_g * cc_f) / max(4.0 * n_dot_v * n_dot_l, 1e-4);
        color += cc_specular * lighting.light_color.rgb * n_dot_l * clearcoat * shadow;
    }

    const float env_intensity = lighting.env_params.x;
    if (env_intensity > 0.001) {
        const vec3 env_diffuse = SampleEnvironment(normal, 7.0).rgb;
        color += base.rgb * env_diffuse * env_intensity * (1.0 - metallic);
        const vec3 reflect_dir = reflect(-view_dir, normal);
        const vec3 env_specular = SampleEnvironment(reflect_dir, roughness * 7.0).rgb;
        const vec3 env_fresnel = FresnelSchlick(max(n_dot_v, 0.0), f0);
        color += env_specular * env_fresnel * env_intensity * (1.0 - roughness * 0.3);
        if (clearcoat > 0.0) {
            const float cc_lod = clamp(material.params2.x, 0.04, 1.0) * 7.0;
            const vec3 cc_env = SampleEnvironment(reflect_dir, cc_lod).rgb;
            color += cc_env * FresnelSchlick(max(n_dot_v, 0.0), vec3(0.04)) * clearcoat
                     * env_intensity * 0.6;
        }
    }

    const vec3 ambient =
        mix(vec3(0.06, 0.07, 0.09), vec3(0.30, 0.32, 0.36), normal.y * 0.5 + 0.5);
    color += base.rgb * ambient * (1.0 - metallic * 0.75) * 0.35;

    vec3 emissive_term = material.emissive.rgb;
    if (material.tex_flags.w != 0u) {
        emissive_term *= SampleBindless(material.texture_indices.w,
                                        material.sampler_indices.w, v_uv)
                             .rgb;
    }
    color += emissive_term;

    // Linear HDR out; exposure + ACES happen in the tonemap pass.
    out_color = vec4(color, base.a);
}
