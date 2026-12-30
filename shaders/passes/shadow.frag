#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_GOOGLE_include_directive : require

#include "shaders/common/bindings.glsl"
#include "shaders/common/material.glsl"

layout(location = 0) in vec2 v_uv;
layout(location = 1) flat in uint v_material_index;

void main() {
    const MaterialData material = LoadMaterial(v_material_index);
    // Only masked materials need to sample the base color in the shadow pass.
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
