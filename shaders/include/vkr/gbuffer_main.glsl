// GBuffer pass template for custom material types. Expects EvaluateSurface()
// to be defined by the material include and bound surface/material helpers.

layout(location = 0) in vec3 v_world_pos;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec2 v_uv;
layout(location = 3) in vec4 v_tangent;
layout(location = 4) flat in uint v_material_index;
layout(location = 5) flat in vec4 v_custom;

layout(location = 0) out vec4 out_base_ao;
layout(location = 1) out vec4 out_normal_rough_flags;
layout(location = 2) out vec4 out_surface;
layout(location = 3) out vec4 out_emissive;

void main() {
    const uint64_t params = frame.material_table + uint64_t(v_material_index) * 256ul;
    SurfaceInput si;
    si.geom_normal = normalize(v_normal);
    si.tangent = v_tangent.xyz;
    si.tangent_w = v_tangent.w;
    si.uv = v_uv;
    si.world_pos = v_world_pos;
    si.front_facing = gl_FrontFacing;
    si.custom = v_custom;

    MaterialSurface surface;
    if (!EvaluateSurface(si, params, surface)) {
        discard;
    }
    const vec3 normal = normalize(surface.normal);
    out_base_ao = vec4(surface.base_color, clamp(surface.occlusion, 0.0, 1.0));
    out_normal_rough_flags = vec4(OctEncode(normal), clamp(surface.roughness, 0.04, 1.0),
                                  (surface.unlit ? 1.0 : 0.0) / 3.0);
    out_surface = vec4(clamp(surface.metallic, 0.0, 1.0), clamp(surface.clearcoat, 0.0, 1.0),
                       clamp(surface.clearcoat_roughness, 0.04, 1.0),
                       clamp(surface.f0_scalar, 0.0, 1.0));
    out_emissive = vec4(surface.emissive, 1.0);
}
