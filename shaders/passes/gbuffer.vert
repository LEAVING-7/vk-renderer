#version 460
#extension GL_EXT_nonuniform_qualifier : require
#extension GL_EXT_buffer_reference : require
#extension GL_EXT_buffer_reference2 : require
#extension GL_EXT_shader_explicit_arithmetic_types_int64 : require
#extension GL_GOOGLE_include_directive : require

#include "shaders/common/bindings.glsl"

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec4 in_tangent;

layout(location = 0) out vec3 v_world_pos;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out vec2 v_uv;
layout(location = 3) out vec4 v_tangent;
layout(location = 4) flat out uint v_material_index;

void main() {
    const InstanceData instance = InstanceBuffer(frame.instance_table).instances[gl_InstanceIndex];
    const mat4 model = instance.model;
    const mat3 normal_matrix =
        mat3(instance.normal_col0.xyz, instance.normal_col1.xyz, instance.normal_col2.xyz);
    const vec4 world_pos = model * vec4(in_position, 1.0);
    v_world_pos = world_pos.xyz;
    v_normal = normal_matrix * in_normal;
    const float handedness = determinant(mat3(model)) < 0.0 ? -1.0 : 1.0;
    v_tangent = vec4(normal_matrix * in_tangent.xyz, in_tangent.w * handedness);
    v_uv = in_uv;
    v_material_index = instance.material_index;
    gl_Position = camera.view_proj * world_pos;
}
