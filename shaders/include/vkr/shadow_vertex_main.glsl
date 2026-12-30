// Generic shadow vertex stage for custom material types.

layout(push_constant) uniform ShadowPush {
    mat4 light_view_proj;
} pc;

layout(location = 0) in vec3 in_position;
layout(location = 2) in vec2 in_uv;

layout(location = 0) out vec2 v_uv;
layout(location = 1) flat out uint v_material_index;
layout(location = 2) flat out vec4 v_custom;
layout(location = 3) out vec3 v_world_pos;

void main() {
    const InstanceData instance = InstanceBuffer(frame.instance_table).instances[gl_InstanceIndex];
    const vec4 world_pos = instance.model * vec4(in_position, 1.0);
    v_uv = in_uv;
    v_material_index = instance.material_index;
    v_custom = instance.custom;
    v_world_pos = world_pos.xyz;
    gl_Position = pc.light_view_proj * world_pos;
}
