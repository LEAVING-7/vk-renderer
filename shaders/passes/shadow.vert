#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_GOOGLE_include_directive : require

#include "shaders/common/bindings.glsl"

// Per-cascade light matrix supplied by the shadow pass.
layout(push_constant) uniform ShadowPush {
    mat4 light_view_proj;
} pc;

layout(location = 0) in vec3 in_position;
layout(location = 2) in vec2 in_uv;

layout(location = 0) out vec2 v_uv;
layout(location = 1) flat out uint v_material_index;

void main() {
    const InstanceData instance = InstanceBuffer(frame.instance_table).instances[gl_InstanceIndex];
    v_uv = in_uv;
    v_material_index = instance.material_index;
    gl_Position = pc.light_view_proj * instance.model * vec4(in_position, 1.0);
}
