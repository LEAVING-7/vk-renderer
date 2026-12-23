#version 450

layout(set = 0, binding = 2) uniform LightingData {
    vec4 light_dir;
    vec4 light_color;
    mat4 light_view_proj;
    vec4 shadow_params;
    vec4 env_params;
} lighting;

// Subset of the shared Push block (only the model matrix is needed here).
layout(push_constant) uniform Push {
    mat4 model;
} pc;

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec4 in_tangent;

void main() {
    gl_Position = lighting.light_view_proj * pc.model * vec4(in_position, 1.0);
}
