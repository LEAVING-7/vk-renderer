// Shared GPU culling data structures and frustum helpers. Included after
// bindings.glsl (camera/lighting) and the buffer_reference/int64 extensions.

const uint kNoBucket = 0xFFFFFFFFu;
const uint kGpuBucketFlagFixed = 1u;
const uint kShadowCascadeCount = 3u;
const uint kCullFlagNoBounds = 1u;
const uint kCullFlagInactive = 2u;
const uint kCullFlagNoShadowCast = 4u;

struct CullItem {
    vec4 center_radius;   // xyz world-space bounding sphere center, w radius
    vec4 bounds_min;      // world-space AABB minimum xyz
    vec4 bounds_max;      // world-space AABB maximum xyz
    uint index_count;
    uint first_index;
    uint gbuffer_bucket;  // camera bucket table entry, or kNoBucket
    uint forward_bucket;  // camera bucket table entry (forward/transparent), or kNoBucket
    uint shadow_bucket;   // shadow bucket table entry, or kNoBucket
    uint local_index;     // fixed slot inside transparent segment bucket
    uint flags;           // bit0: no bounds, bit1: inactive, bit2: no shadow cast
    int vertex_offset;
};

struct IndirectCommand {
    uint index_count;
    uint instance_count;
    uint first_index;
    int vertex_offset;
    uint first_instance;
};

struct BucketTableHeader {
    uint bucket_count;
    uint camera_bucket_count;
    uint shadow_arg_base;     // command index of shadow cascade 0
    uint shadow_arg_stride;   // commands per shadow cascade
    uint shadow_count_base;   // count index of shadow cascade 0
    uint shadow_count_stride; // count entries per shadow cascade
    uint stats_base;          // stats counters [draws, triangles, shadow draws]
    uint pad;
};

struct GpuBucket {
    uint arg_offset;   // relative to the pass region
    uint count_index;  // relative to the pass region
    uint capacity;
    uint flags;        // bit0: fixed slots (transparent segment)
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer CullItemBuffer {
    CullItem items[];
};

layout(buffer_reference, std430, buffer_reference_align = 16) buffer IndirectArgsBuffer {
    IndirectCommand commands[];
};

layout(buffer_reference, std430, buffer_reference_align = 16) buffer CountBuffer {
    uint counts[];
};

layout(buffer_reference, std430, buffer_reference_align = 16) buffer VisibilityBuffer {
    uint visible[];
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer BucketHeaderBuffer {
    BucketTableHeader header;
};

layout(buffer_reference, std430, buffer_reference_align = 16) readonly buffer BucketArrayBuffer {
    GpuBucket buckets[];
};

layout(push_constant, std430) uniform CullPush {
    uint64_t items_address;
    uint64_t args_address;
    uint64_t counts_address;
    uint64_t buckets_address;
    uint item_count;
    uint hiz_mips;
    uint shadow_enabled;
    uint pad;
    uint64_t prev_visibility_address;
    uint64_t current_visibility_address;
} pc;

BucketTableHeader LoadBucketHeader() {
    return BucketHeaderBuffer(pc.buckets_address).header;
}

GpuBucket LoadBucket(BucketArrayBuffer table, uint index) {
    return table.buckets[index];
}

BucketArrayBuffer BucketTable() {
    return BucketArrayBuffer(pc.buckets_address + 32ul);
}

void InitFixedBucketCounts(CountBuffer counts, BucketTableHeader header, BucketArrayBuffer table) {
    for (uint b = 0u; b < header.camera_bucket_count; ++b) {
        const GpuBucket bucket = table.buckets[b];
        if ((bucket.flags & kGpuBucketFlagFixed) != 0u) {
            counts.counts[bucket.count_index] = bucket.capacity;
        }
    }
}

void ExtractFrustumPlanes(mat4 vp, out vec4 planes[6]) {
    const vec4 row0 = vec4(vp[0][0], vp[1][0], vp[2][0], vp[3][0]);
    const vec4 row1 = vec4(vp[0][1], vp[1][1], vp[2][1], vp[3][1]);
    const vec4 row2 = vec4(vp[0][2], vp[1][2], vp[2][2], vp[3][2]);
    const vec4 row3 = vec4(vp[0][3], vp[1][3], vp[2][3], vp[3][3]);
    planes[0] = row3 + row0;  // left
    planes[1] = row3 - row0;  // right
    planes[2] = row3 + row1;  // bottom
    planes[3] = row3 - row1;  // top
    planes[4] = row2;         // near (Vulkan z >= 0)
    planes[5] = row3 - row2;  // far
    for (int i = 0; i < 6; ++i) {
        const float len = length(planes[i].xyz);
        if (len > 0.0) {
            planes[i] /= len;
        }
    }
}

bool SphereIntersectsFrustum(vec3 center, float radius, vec4 planes[6]) {
    for (int i = 0; i < 6; ++i) {
        if (dot(planes[i].xyz, center) + planes[i].w < -radius) {
            return false;
        }
    }
    return true;
}

IndirectCommand MakeCommand(CullItem item, uint item_index) {
    IndirectCommand command;
    command.index_count = item.index_count;
    command.instance_count = 1u;
    command.first_index = item.first_index;
    command.vertex_offset = item.vertex_offset;
    command.first_instance = item_index;
    return command;
}
