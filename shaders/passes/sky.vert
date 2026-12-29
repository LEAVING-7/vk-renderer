#version 460

// Fullscreen triangle for the sky pass at the far plane (depth = 1) so the
// depth test only writes pixels that geometry did not cover.
layout(location = 0) out vec2 v_uv;

void main() {
    const vec2 uv = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    v_uv = uv;
    gl_Position = vec4(uv * 2.0 - 1.0, 1.0, 1.0);
}
