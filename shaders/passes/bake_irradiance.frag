#version 460
#extension GL_GOOGLE_include_directive : require

#include "shaders/common/cubemap.glsl"

layout(set = 0, binding = 1) uniform ShData {
    vec4 sh[9];
} sh_data;

layout(push_constant) uniform BakePush {
    vec4 params;  // x: face index, y: roughness, z/w: unused
} pc;

layout(location = 0) in vec2 v_uv;
layout(location = 0) out vec4 out_color;

vec3 EvaluateIrradiance(vec3 n) {
    const float x = n.x;
    const float y = n.y;
    const float z = n.z;
    const float y0 = 0.282095;
    const float y1 = 0.488603 * y;
    const float y2 = 0.488603 * z;
    const float y3 = 0.488603 * x;
    const float y4 = 1.092548 * x * y;
    const float y5 = 1.092548 * y * z;
    const float y6 = 0.315392 * (3.0 * z * z - 1.0);
    const float y7 = 1.092548 * x * z;
    const float y8 = 0.546274 * (x * x - y * y);
    vec3 result = sh_data.sh[0].rgb * y0;
    result += sh_data.sh[1].rgb * y1 * (2.0 / 3.0);
    result += sh_data.sh[2].rgb * y2 * (2.0 / 3.0);
    result += sh_data.sh[3].rgb * y3 * (2.0 / 3.0);
    result += sh_data.sh[4].rgb * y4 * (1.0 / 4.0);
    result += sh_data.sh[5].rgb * y5 * (1.0 / 4.0);
    result += sh_data.sh[6].rgb * y6 * (1.0 / 4.0);
    result += sh_data.sh[7].rgb * y7 * (1.0 / 4.0);
    result += sh_data.sh[8].rgb * y8 * (1.0 / 4.0);
    // The shader converts irradiance/pi, matching Lambert's 1/pi.
    return max(result, vec3(0.0));
}

void main() {
    const int face = int(pc.params.x + 0.5);
    const vec3 dir = CubemapDirection(face, v_uv);
    out_color = vec4(EvaluateIrradiance(dir), 1.0);
}
