#version 450
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_samplerless_texture_functions : require

layout(set = 0, binding = 0) uniform CameraData {
    mat4 view_proj;
    mat4 inv_view_proj;
    vec4 camera_pos;
    vec4 proj_params;
} camera;

layout(set = 0, binding = 1) uniform FrameData {
    vec4 viewport_size;  // width, height, 1/width, 1/height
    vec4 misc;           // time, frame index, debug mode, exposure
    vec4 clear_color;
    uvec4 env_indices;   // bindless texture/sampler indices of the environment
} frame;

layout(set = 0, binding = 2) uniform LightingData {
    vec4 light_dir;
    vec4 light_color;
    mat4 light_view_proj;
    vec4 shadow_params;  // x: enabled, y: shadow texel world size, z: map size
    vec4 env_params;     // x: environment IBL intensity
} lighting;

// Pass resources (set 1): GBuffer attachments, depth, shadow map. The HDR
// target (binding 4) is this pass's output attachment, not sampled here.
// The material-id attachment is R32_UINT, so it needs the unsigned sampler
// type; texelFetch on it returns the exact material index.
layout(set = 1, binding = 0) uniform texture2D gbuffer[3];
layout(set = 1, binding = 1) uniform usampler2D material_id_texture;
layout(set = 1, binding = 2) uniform texture2D depth_texture;
layout(set = 1, binding = 3) uniform sampler2DShadow shadow_map;

// Bindless environment sampling (set 2).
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

layout(location = 0) in vec2 v_uv;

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

// 3x3 PCF visibility from the directional shadow map. The receiver is
// offset along its normal by ~1.5 texels (world size in shadow_params.y) to
// trade acne for a little peter-panning; outside the light frustum counts
// as lit.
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
    const ivec2 pixel = ivec2(gl_FragCoord.xy);
    const float depth = texelFetch(depth_texture, pixel, 0).x;

    // Sky / cleared pixels: no geometry wrote the GBuffer this frame.
    if (depth >= 1.0) {
        out_color = vec4(frame.clear_color.rgb, 1.0);
        return;
    }

    // Reconstruct the world position from depth (Vulkan NDC: z in [0, 1],
    // y up while framebuffer pixel rows run downward).
    const vec2 ndc = vec2(2.0 * (float(pixel.x) + 0.5) / frame.viewport_size.x - 1.0,
                          1.0 - 2.0 * (float(pixel.y) + 0.5) / frame.viewport_size.y);
    const vec4 world4 = camera.inv_view_proj * vec4(ndc, depth, 1.0);
    const vec3 world_pos = world4.xyz / world4.w;

    const vec4 albedo_metallic = texelFetch(gbuffer[0], pixel, 0);
    const vec3 base = albedo_metallic.rgb;
    const float metallic = albedo_metallic.a;
    const vec4 normal_roughness = texelFetch(gbuffer[1], pixel, 0);
    const vec3 normal = normalize(normal_roughness.rgb);
    const float roughness = clamp(normal_roughness.a, 0.04, 1.0);
    const vec4 emissive_clearcoat = texelFetch(gbuffer[2], pixel, 0);
    const vec3 emissive_term = emissive_clearcoat.rgb;
    const float clearcoat = emissive_clearcoat.a;
    const uint material_id = texelFetch(material_id_texture, pixel, 0).x;
    const MaterialData material = material_ssbo.materials[material_id];

    // Debug display overrides (FrameData.misc.z): material inspection views
    // bypass lighting entirely (the tonemap pass skips ACES for them too).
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
        const vec2 cell = floor(vec2(pixel) / frame.viewport_size.xy * 8.0);
        const float checker = mod(cell.x + cell.y, 2.0);
        out_color = vec4(mix(vec3(0.15), vec3(0.85), checker), 1.0);
        return;
    }

    if (material.params2.y > 0.5) {  // KHR_materials_unlit
        out_color = vec4(base + emissive_term, 1.0);
        return;
    }

    const vec3 view_dir = normalize(camera.camera_pos.xyz - world_pos);
    const vec3 light_vec = normalize(lighting.light_dir.xyz);
    const vec3 half_dir = normalize(view_dir + light_vec);
    const float n_dot_v = max(dot(normal, view_dir), 0.0);
    const float n_dot_l = max(dot(normal, light_vec), 0.0);
    const float n_dot_h = max(dot(normal, half_dir), 0.0);
    const float v_dot_h = max(dot(view_dir, half_dir), 0.0);

    const vec3 f0 = mix(material.params1.rgb, base, metallic);
    const float distribution = DistributionGGX(n_dot_h, roughness);
    const float geometry =
        GeometrySchlickGGX(n_dot_v, roughness) * GeometrySchlickGGX(n_dot_l, roughness);
    const vec3 fresnel = FresnelSchlick(v_dot_h, f0);
    const vec3 specular = (distribution * geometry * fresnel) / max(4.0 * n_dot_v * n_dot_l, 1e-4);

    const float shadow =
        mix(1.0, ShadowVisibility(world_pos, normal), lighting.shadow_params.x);
    const vec3 diffuse = base * (1.0 - metallic) / kPi;
    vec3 color = (diffuse + specular) * lighting.light_color.rgb * n_dot_l * shadow;

    // Clearcoat layer over the base: glossy F0 = 0.04 sheet.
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

    // Image-based lighting from the procedural environment: the roughest mip
    // approximates diffuse irradiance (the pi cancels), the reflection vector
    // sampled by roughness approximates specular (split-sum with Schlick at
    // NdotV), which is what makes metals and the clearcoat read as glossy.
    const float env_intensity = lighting.env_params.x;
    if (env_intensity > 0.001) {
        const vec3 env_diffuse = SampleEnvironment(normal, 7.0).rgb;
        color += base * env_diffuse * env_intensity * (1.0 - metallic);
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

    // Cheap hemisphere ambient so shadowed sides stay readable (kept small
    // now that the environment provides the ambient term).
    const vec3 ambient =
        mix(vec3(0.06, 0.07, 0.09), vec3(0.30, 0.32, 0.36), normal.y * 0.5 + 0.5);
    color += base * ambient * (1.0 - metallic * 0.75) * 0.35;

    color += emissive_term;

    out_color = vec4(color, 1.0);
}
