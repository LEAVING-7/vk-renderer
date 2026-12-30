// Set 1 is bound with push descriptors, so unused bindings in a given pass
// simply do not have to be written. The layout is shared by all pipelines.
layout(set = 1, binding = 0) uniform texture2D gbuffer_albedo_ao;
layout(set = 1, binding = 1) uniform texture2D gbuffer_normal_rough;
layout(set = 1, binding = 2) uniform texture2D gbuffer_surface;
layout(set = 1, binding = 3) uniform texture2D gbuffer_emissive;
layout(set = 1, binding = 4) uniform texture2D depth_texture;
layout(set = 1, binding = 5) uniform sampler2DArrayShadow shadow_map;
layout(set = 1, binding = 6) uniform texture2D hdr_target;
layout(set = 1, binding = 7) uniform texture2D ao_texture;
layout(set = 1, binding = 8) uniform sampler2D hi_z_texture;
layout(set = 1, binding = 9) uniform sampler2D bloom_texture;
layout(set = 1, binding = 10) uniform sampler2D history_texture;
layout(set = 1, binding = 11) uniform texture2DArray shadow_depth_texture;
