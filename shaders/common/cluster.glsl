// Clustered local-light grid helpers. Requires bindings.glsl to be included
// first. Keep the constants and grid ordering in sync with LightClusters.hpp:
//   cluster = (slice * tiles_y + tile_y) * tiles_x + tile_x
// Each cluster stores one count word followed by up to kClusterMaxLights light
// indices in the per-frame cluster grid buffer. A count larger than
// kClusterMaxLights marks an overflowed cluster; the shading pass then falls
// back to iterating all active local lights for that cluster.

const uint kClusterMaxLights = 32u;

float ClusterNearPlane() { return max(camera.proj_params.x, 1e-4); }

float ClusterFarPlane() {
    const float near_plane = ClusterNearPlane();
    return max(camera.proj_params.y, near_plane + 1e-3);
}

float ClusterSliceDepth(uint slice, uint slice_count) {
    const float near_plane = ClusterNearPlane();
    const float far_plane = ClusterFarPlane();
    return near_plane * pow(far_plane / near_plane, float(slice) / float(slice_count));
}

// Maps a positive view-space depth to a logarithmic slice in [0, slice_count).
uint ClusterSliceForViewDepth(float view_depth, uint slice_count) {
    const float near_plane = ClusterNearPlane();
    const float far_plane = ClusterFarPlane();
    const float clamped = clamp(view_depth, near_plane, far_plane);
    const float normalized = log(clamped / near_plane) / log(far_plane / near_plane);
    return min(uint(floor(normalized * float(slice_count))), slice_count - 1u);
}

// Returns the cluster index covering a fragment pixel and view-space depth.
uint ClusterIndexForFragment(ivec2 pixel, float view_depth) {
    const uint tiles_x = max(uint(frame.cluster_params.x + 0.5), 1u);
    const uint tiles_y = max(uint(frame.cluster_params.y + 0.5), 1u);
    const uint slice_count = max(uint(frame.cluster_params.z + 0.5), 1u);
    const uint tile_size = max(uint(frame.cluster_params.w + 0.5), 1u);
    const uint tile_x = min(uint(max(pixel.x, 0)) / tile_size, tiles_x - 1u);
    const uint tile_y = min(uint(max(pixel.y, 0)) / tile_size, tiles_y - 1u);
    const uint slice = ClusterSliceForViewDepth(view_depth, slice_count);
    return (slice * tiles_y + tile_y) * tiles_x + tile_x;
}
