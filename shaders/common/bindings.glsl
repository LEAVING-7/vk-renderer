// Shared descriptor bindings for every pipeline.
// Include after enabling:
//   GL_EXT_nonuniform_qualifier, GL_EXT_buffer_reference,
//   GL_EXT_buffer_reference2, GL_ARB_gpu_shader_int64.

layout(set = 0, binding = 0) uniform CameraData {
    mat4 view_proj;
    mat4 inv_view_proj;
    mat4 view;
    vec4 camera_pos;
    vec4 proj_params;  // near, far, unused, unused
} camera;

layout(set = 0, binding = 1) uniform FrameData {
    vec4 viewport_size;  // width, height, 1/width, 1/height
    vec4 misc;           // time, frame index, debug mode, exposure
    vec4 clear_color;    // linear clear color
    uvec4 env_indices;   // prefiltered cube image, sampler, irradiance cube image, sampler
    uvec4 env2_indices;  // dfg lut image, sampler, unused, unused
    uint64_t material_table;  // device address of the global material table
    uint64_t instance_table;  // device address of this frame slot's instance table
    uint64_t light_table;     // device address of this frame slot's local light table
    uint light_count;         // active point/spot lights in light_table
    uint light_pad0;
    vec4 post_params;         // x: sky intensity, y: bloom threshold, z: bloom intensity, w: unused
    mat4 prev_view_proj;      // previous frame's jittered view-projection (TAA reprojection)
    vec4 taa_params;          // x: history valid, y: current-frame blend weight, z/w: unused
    uint64_t cluster_data;    // device address of this frame slot's light cluster grid
    vec4 cluster_params;      // x: tiles_x, y: tiles_y, z: depth slices, w: tile size px
} frame;

layout(set = 0, binding = 2) uniform LightingData {
    vec4 light_dir;            // xyz: direction towards the light
    vec4 light_color;          // rgb: directional intensity
    mat4 light_view_proj[3];   // cascaded shadow matrices
    vec4 shadow_params;        // x: enabled, y: unused, z: map size, w: cascade count
    vec4 cascade_splits;       // far view-space depth of cascades 0..2
    vec4 cascade_texel;        // world texel size of cascades 0..2
    vec4 env_params;           // x: environment intensity, y: prefilter max mip
} lighting;

// Set 2 bindless registry (idx from host-side generational handles).
layout(set = 2, binding = 0) uniform texture2D sampledImages[];
layout(set = 2, binding = 3) uniform sampler samplers[];
layout(set = 2, binding = 4) uniform textureCube sampledCubes[];

struct MaterialData {
    vec4 base_color;
    vec4 emissive;
    vec4 params0;  // metallic, roughness, alpha_cutoff, normal_scale
    vec4 params1;  // dielectric F0 rgb, clearcoat
    vec4 params2;  // clearcoat_roughness, unlit, alpha mode, occlusion_strength
    uvec4 texture_indices;   // base, metalrough, normal, emissive
    uvec4 sampler_indices;
    uvec4 tex_flags;
    uvec4 texture_indices2;  // x: occlusion
    uvec4 sampler_indices2;
    uvec4 tex_flags2;
};

struct InstanceData {
    mat4 model;
    vec4 normal_col0;
    vec4 normal_col1;
    vec4 normal_col2;
    uint material_index;
    uint pad0;
    uint pad1;
    uint pad2;
    vec4 custom;  // per-object material parameters
};

struct SceneLightData {
    vec4 position_range;   // xyz world position, w range
    vec4 direction_outer;  // xyz emission direction (spot), w cos(outer cone)
    vec4 color_inner;      // rgb color * intensity, w cos(inner cone)
    uvec4 type_params;     // x: 0 point, 1 spot
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer MaterialBuffer {
    MaterialData materials[];
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer InstanceBuffer {
    InstanceData instances[];
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer SceneLightBuffer {
    SceneLightData lights[];
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer ClusterGridBuffer {
    uint data[];
};
