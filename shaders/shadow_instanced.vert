#version 450

layout(set = 0, binding = 2) uniform LightingData {
    vec4 light_dir;
    vec4 light_color;
    mat4 light_view_proj;
    vec4 shadow_params;
    vec4 env_params;
} lighting;

layout(location = 0) in vec3 in_position;
// Per-instance model matrix as vertex input (binding 1, locations 4-7).
layout(location = 4) in vec4 in_model_col0;
layout(location = 5) in vec4 in_model_col1;
layout(location = 6) in vec4 in_model_col2;
layout(location = 7) in vec4 in_model_col3;

void main() {
    const mat4 model = mat4(in_model_col0, in_model_col1, in_model_col2, in_model_col3);
    gl_Position = lighting.light_view_proj * model * vec4(in_position, 1.0);
}
