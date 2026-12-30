// Shadow pass template for custom material types. Expects EvaluateSurface();
// a false return discards (alpha mask / dissolve holes cast proper shadows).

layout(location = 0) in vec2 v_uv;
layout(location = 1) flat in uint v_material_index;
layout(location = 2) flat in vec4 v_custom;
layout(location = 3) in vec3 v_world_pos;

void main() {
    const uint64_t params = frame.material_table + uint64_t(v_material_index) * 256ul;
    SurfaceInput si;
    si.geom_normal = vec3(0.0, 0.0, 1.0);
    si.tangent = vec3(1.0, 0.0, 0.0);
    si.tangent_w = 1.0;
    si.uv = v_uv;
    si.world_pos = v_world_pos;
    si.front_facing = true;
    si.custom = v_custom;

    MaterialSurface surface;
    if (!EvaluateSurface(si, params, surface)) {
        discard;
    }
}
