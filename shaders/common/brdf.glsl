// IBL helpers built on the pure BRDF math and the shared bindings.
// Include bindings.glsl before this file.

#include "shaders/common/brdf_core.glsl"

// DFG LUT lookup for split-sum IBL: x = scale, y = bias for F0 * x + y.
vec2 SampleDFG(vec2 uv) {
    return texture(sampler2D(nonuniformEXT(sampledImages[frame.env2_indices.x]),
                             nonuniformEXT(samplers[frame.env2_indices.y])),
                   clamp(uv, 0.001, 0.999))
        .rg;
}

vec3 SamplePrefilteredEnv(vec3 dir, float roughness) {
    const float max_mip = max(lighting.env_params.y, 0.0);
    return textureLod(samplerCube(nonuniformEXT(sampledCubes[frame.env_indices.x]),
                                  nonuniformEXT(samplers[frame.env_indices.y])),
                      dir, clamp(roughness, 0.0, 1.0) * max_mip)
        .rgb;
}

vec3 SampleIrradiance(vec3 dir) {
    return textureLod(samplerCube(nonuniformEXT(sampledCubes[frame.env_indices.z]),
                                  nonuniformEXT(samplers[frame.env_indices.w])),
                      dir, 0.0)
        .rgb;
}

// Multi-scattering-aware split-sum specular IBL. Returns radiance already
// multiplied by the environment BRDF; caller applies AO and intensity.
vec3 EvaluateSpecularIBL(vec3 f0, float n_dot_v, float roughness, vec3 prefiltered,
                         float occlusion) {
    const vec2 dfg = SampleDFG(vec2(n_dot_v, roughness));
    const vec3 fss_ess = f0 * dfg.x + dfg.y;
    const float ess = clamp(dfg.x + dfg.y, 0.0, 1.0);
    const float ems = 1.0 - ess;
    const vec3 f_avg = f0 + (vec3(1.0) - f0) / 21.0;
    // Fdez-Aguera style multiple-scattering energy compensation for the
    // single-scattered GGX lobe.
    const vec3 energy_compensation = fss_ess / max(vec3(1.0) - ems * f_avg, vec3(1e-4));
    return prefiltered * energy_compensation * mix(1.0, occlusion, 0.75);
}

vec3 EvaluateDiffuseIBL(vec3 base_color, float metallic, float occlusion, vec3 irradiance) {
    return base_color * (1.0 - metallic) * irradiance * occlusion;
}
