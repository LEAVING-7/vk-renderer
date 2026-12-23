#version 460

layout(set = 0, binding = 2) uniform LightingData {
    vec4 light_dir;
    vec4 light_color;
    mat4 light_view_proj;
    vec4 shadow_params;
    vec4 env_params;
} lighting;

struct InstanceData {
    mat4 model;
    vec4 normal_col0;
    vec4 normal_col1;
    vec4 normal_col2;
    uint material_index;
    uint pad0;
    uint pad1;
    uint pad2;
};

layout(set = 0, binding = 3, std430) readonly buffer InstanceBuffer {
    InstanceData instances[];
} instance_ssbo;

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec4 in_tangent;

void main() {
    const mat4 model = instance_ssbo.instances[gl_InstanceIndex].model;
    gl_Position = lighting.light_view_proj * model * vec4(in_position, 1.0);
}
