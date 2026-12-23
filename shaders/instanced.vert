#version 450

layout(set = 0, binding = 0) uniform CameraData {
    mat4 view_proj;
    mat4 inv_view_proj;
    vec4 camera_pos;
    vec4 proj_params;
} camera;

layout(location = 0) in vec3 in_position;
layout(location = 1) in vec3 in_normal;
layout(location = 2) in vec2 in_uv;
layout(location = 3) in vec4 in_tangent;
// Per-instance data as vertex input (binding 1, stride 128): model matrix
// (locations 4-7), normal matrix columns (8-10), material index (11).
layout(location = 4) in vec4 in_model_col0;
layout(location = 5) in vec4 in_model_col1;
layout(location = 6) in vec4 in_model_col2;
layout(location = 7) in vec4 in_model_col3;
layout(location = 8) in vec4 in_normal_col0;
layout(location = 9) in vec4 in_normal_col1;
layout(location = 10) in vec4 in_normal_col2;
layout(location = 11) in uint in_material_index;

layout(location = 0) out vec3 v_world_pos;
layout(location = 1) out vec3 v_normal;
layout(location = 2) out vec2 v_uv;
layout(location = 3) out vec4 v_tangent;
layout(location = 4) flat out uint v_material_index;

void main() {
    const mat4 model = mat4(in_model_col0, in_model_col1, in_model_col2, in_model_col3);
    const mat3 normal_matrix = mat3(in_normal_col0.xyz, in_normal_col1.xyz, in_normal_col2.xyz);
    const vec4 world_pos = model * vec4(in_position, 1.0);
    v_world_pos = world_pos.xyz;
    v_normal = normal_matrix * in_normal;
    // Mirrored transforms flip the tangent frame handedness.
    const float handedness = determinant(mat3(model)) < 0.0 ? -1.0 : 1.0;
    v_tangent = vec4(normal_matrix * in_tangent.xyz, in_tangent.w * handedness);
    v_uv = in_uv;
    v_material_index = in_material_index;
    gl_Position = camera.view_proj * world_pos;
}
