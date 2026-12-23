#version 450

layout(set = 0, binding = 0) uniform CameraData {
    mat4 view_proj;
    mat4 inv_view_proj;
    vec4 camera_pos;
    vec4 proj_params;
} camera;

// Subset of the shared Push block (only the model matrix is needed here).
layout(push_constant) uniform Push {
    mat4 model;
} pc;

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec4 in_tangent;

void main() {
    gl_Position = camera.view_proj * pc.model * vec4(in_position, 1.0);
}
