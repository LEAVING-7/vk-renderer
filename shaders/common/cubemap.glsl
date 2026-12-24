// Cubemap face direction reconstruction matching the Vulkan/GL cubemap layer
// layout used by samplerCube. `uv` is the rendered view's [0,1]^2 coordinate.

vec3 CubemapDirection(int face, vec2 uv) {
    const vec2 st = uv * 2.0 - 1.0;
    vec3 dir;
    if (face == 0) {
        dir = vec3(1.0, -st.y, -st.x);
    } else if (face == 1) {
        dir = vec3(-1.0, -st.y, st.x);
    } else if (face == 2) {
        dir = vec3(st.x, 1.0, st.y);
    } else if (face == 3) {
        dir = vec3(st.x, -1.0, -st.y);
    } else if (face == 4) {
        dir = vec3(st.x, -st.y, 1.0);
    } else {
        dir = vec3(-st.x, -st.y, -1.0);
    }
    return normalize(dir);
}

vec2 EquirectUV(vec3 dir) {
    return vec2(atan(dir.z, dir.x) / 6.28318530718 + 0.5,
                acos(clamp(dir.y, -1.0, 1.0)) / 3.14159265359);
}
