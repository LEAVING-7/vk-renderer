#version 450

// Fullscreen triangle shared by the lighting and tonemap passes (no vertex
// input; gl_VertexIndex generates the oversized triangle).
layout(location = 0) out vec2 v_uv;

void main() {
    const vec2 uv = vec2(float((gl_VertexIndex << 1) & 2), float(gl_VertexIndex & 2));
    v_uv = uv;
    gl_Position = vec4(uv * 2.0 - 1.0, 0.0, 1.0);
}
