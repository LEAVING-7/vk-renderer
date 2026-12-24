#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_GOOGLE_include_directive : require

#include "shaders/common/bindings.glsl"
#include "shaders/common/brdf_core.glsl"
#include "shaders/common/material.glsl"

layout(location = 0) in vec3 v_world_pos;
layout(location = 1) in vec3 v_normal;
layout(location = 2) in vec2 v_uv;
layout(location = 3) in vec4 v_tangent;
layout(location = 4) flat in uint v_material_index;

// Compact GBuffer (20 bytes per pixel incl. depth):
//   RT0 R8G8B8A8_SRGB   base color rgb, material AO
//   RT1 A2B10G10R10     oct normal xy, roughness z, material flags a
//   RT2 R8G8B8A8_UNORM  metallic, clearcoat, clearcoat roughness, scalar F0
//   RT3 B10G11R11_UFLOAT emissive rgb
layout(location = 0) out vec4 out_base_ao;
layout(location = 1) out vec4 out_normal_rough_flags;
layout(location = 2) out vec4 out_surface;
layout(location = 3) out vec4 out_emissive;

void main() {
    MaterialSurface surface;
    if (!EvaluateMaterial(LoadMaterial(v_material_index), v_normal, v_tangent.xyz,
                          v_tangent.w, v_uv, v_world_pos, gl_FrontFacing, surface)) {
        discard;
    }
    out_base_ao = vec4(surface.base_color, surface.occlusion);
    const vec2 oct = OctEncode(surface.normal);
    const float flags = (surface.unlit ? 1.0 : 0.0) / 3.0;
    out_normal_rough_flags = vec4(oct, surface.roughness, flags);
    out_surface = vec4(surface.metallic, surface.clearcoat, surface.clearcoat_roughness,
                       surface.f0_scalar);
    out_emissive = vec4(surface.emissive, 1.0);
}
