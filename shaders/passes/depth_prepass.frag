#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_GOOGLE_include_directive : require

#include "shaders/common/bindings.glsl"
#include "shaders/common/material.glsl"

// Depth-only prepass. Applies the same alpha-mask discard as the GBuffer so
// the Hi-Z depth and the shaded GBuffer fragments stay consistent. Inputs
// mirror gbuffer.vert outputs so the reused vertex/fragment interfaces match.
layout(location = 0) in vec3 v_world_pos;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec2 v_uv;
layout(location = 3) in vec4 v_tangent;
layout(location = 4) flat in uint v_material_index;

void main() {
    const MaterialData material = LoadMaterial(v_material_index);
    if (material.params2.z > 0.5 && material.params2.z < 1.5) {
        vec4 base = material.base_color;
        if (material.tex_flags.x != 0u) {
            base *= SampleBindless(material.texture_indices.x, material.sampler_indices.x, v_uv);
        }
        if (base.a < material.params0.z) {
            discard;
        }
    }
}
