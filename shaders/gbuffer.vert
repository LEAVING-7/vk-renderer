#version 450

layout(set = 0, binding = 0) uniform CameraData {
    mat4 view_proj;
    mat4 inv_view_proj;
    vec4 camera_pos;
    vec4 proj_params;
} camera;

// Must match PushConstants in ShaderLayout.hpp (128 bytes), including the
// material index the fragment stage uses to fetch the MaterialData entry.
layout(push_constant) uniform Push {
    mat4 model;
    vec4 normal_col0;
    vec4 normal_col1;
    vec4 normal_col2;
    uint material_index;
    uint pad0;
    uint pad1;
    uint pad2;
} pc;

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
    const vec4 world_pos = pc.model * vec4(in_position, 1.0);
    v_world_pos = world_pos.xyz;
    const mat3 normal_matrix = mat3(pc.normal_col0.xyz, pc.normal_col1.xyz, pc.normal_col2.xyz);
    v_normal = normal_matrix * in_normal;
    // Mirrored transforms flip the tangent frame handedness.
    const float handedness = determinant(mat3(pc.model)) < 0.0 ? -1.0 : 1.0;
    v_tangent = vec4(normal_matrix * in_tangent.xyz, in_tangent.w * handedness);
    v_uv = in_uv;
    v_material_index = pc.material_index;
    gl_Position = camera.view_proj * world_pos;
}
