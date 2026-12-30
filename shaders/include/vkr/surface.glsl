#ifndef VKR_SURFACE_GLSL
#define VKR_SURFACE_GLSL

// Shared surface description passed to material hooks. Material shaders only
// implement EvaluateSurface (and optionally DeformVertex); the engine provides
// the per-pass main templates.
struct SurfaceInput {
    vec3 geom_normal;
    vec3 tangent;
    float tangent_w;
    vec2 uv;
    vec3 world_pos;
    bool front_facing;
    vec4 custom;  // per-object InstanceData::custom
};

struct MaterialSurface {
    vec3 base_color;
    float alpha;
    float metallic;
    float roughness;
    vec3 normal;
    vec3 emissive;
    float occlusion;
    float f0_scalar;
    float clearcoat;
    float clearcoat_roughness;
    bool unlit;
};

#endif
