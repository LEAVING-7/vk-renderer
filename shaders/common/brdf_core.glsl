// Pure BRDF math, safe to include from bake shaders without descriptor UBOs.

const float kPi = 3.14159265359;
const float kInvPi = 0.31830988618;

float Pow5(float x) {
    const float x2 = x * x;
    return x2 * x2 * x;
}

// Trowbridge-Reitz/GGX normal distribution. `alpha` = perceived_roughness^2.
float DistributionGGX(float n_dot_h, float alpha) {
    const float alpha2 = alpha * alpha;
    const float denom = (n_dot_h * n_dot_h) * (alpha2 - 1.0) + 1.0;
    return alpha2 / max(kPi * denom * denom, 1e-7);
}

// Height-correlated Smith visibility term; multiply by D * F.
float VisibilitySmithGGXCorrelated(float n_dot_v, float n_dot_l, float alpha) {
    const float alpha2 = alpha * alpha;
    const float lambda_v = n_dot_l * sqrt((-n_dot_v * alpha2 + n_dot_v) * n_dot_v + alpha2);
    const float lambda_l = n_dot_v * sqrt((-n_dot_l * alpha2 + n_dot_l) * n_dot_l + alpha2);
    return 0.5 / max(lambda_v + lambda_l, 1e-5);
}

float GeometrySmithGGX(float n_dot_v, float n_dot_l, float roughness) {
    const float alpha = roughness * roughness;
    const float k = alpha * 0.5;
    const float gv = n_dot_v / max(n_dot_v * (1.0 - k) + k, 1e-5);
    const float gl = n_dot_l / max(n_dot_l * (1.0 - k) + k, 1e-5);
    return gv * gl;
}

vec3 FresnelSchlick(float u, vec3 f0, float f90) {
    return f0 + (vec3(f90) - f0) * Pow5(clamp(1.0 - u, 0.0, 1.0));
}

vec3 FresnelSchlick(float u, vec3 f0) {
    return FresnelSchlick(u, f0, 1.0);
}

vec3 FresnelSchlickRoughness(float u, vec3 f0, float roughness) {
    return f0 + (max(vec3(1.0 - roughness), f0) - f0) * Pow5(clamp(1.0 - u, 0.0, 1.0));
}

vec2 OctWrap(vec2 v) {
    return (1.0 - abs(v.yx)) *
           vec2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}

vec2 OctEncode(vec3 n) {
    n /= (abs(n.x) + abs(n.y) + abs(n.z));
    n.xy = n.z >= 0.0 ? n.xy : OctWrap(n.xy);
    return n.xy * 0.5 + 0.5;
}

vec3 OctDecode(vec2 e) {
    e = e * 2.0 - 1.0;
    vec3 n = vec3(e.x, e.y, 1.0 - abs(e.x) - abs(e.y));
    if (n.z < 0.0) {
        n.xy = (1.0 - abs(n.yx)) *
               vec2(n.x >= 0.0 ? 1.0 : -1.0, n.y >= 0.0 ? 1.0 : -1.0);
    }
    return normalize(n);
}

float RadicalInverseVdC(uint bits) {
    bits = (bits << 16u) | (bits >> 16u);
    bits = ((bits & 0x55555555u) << 1u) | ((bits & 0xAAAAAAAAu) >> 1u);
    bits = ((bits & 0x33333333u) << 2u) | ((bits & 0xCCCCCCCCu) >> 2u);
    bits = ((bits & 0x0F0F0F0Fu) << 4u) | ((bits & 0xF0F0F0F0u) >> 4u);
    bits = ((bits & 0x00FF00FFu) << 8u) | ((bits & 0xFF00FF00u) >> 8u);
    return float(bits) * 2.3283064365386963e-10;
}

vec2 Hammersley(uint i, uint n) {
    return vec2(float(i) / float(n), RadicalInverseVdC(i));
}

vec3 ImportanceSampleGGX(vec2 xi, vec3 n, float roughness) {
    const float alpha = roughness * roughness;
    const float phi = 2.0 * kPi * xi.x;
    const float cos_theta = sqrt((1.0 - xi.y) / (1.0 + (alpha * alpha - 1.0) * xi.y));
    const float sin_theta = sqrt(max(1.0 - cos_theta * cos_theta, 0.0));
    const vec3 h = vec3(cos(phi) * sin_theta, sin(phi) * sin_theta, cos_theta);
    const vec3 up = abs(n.z) < 0.999 ? vec3(0.0, 0.0, 1.0) : vec3(1.0, 0.0, 0.0);
    const vec3 tangent = normalize(cross(up, n));
    const vec3 bitangent = cross(n, tangent);
    return normalize(tangent * h.x + bitangent * h.y + n * h.z);
}

vec3 SpecularBRDF(vec3 n, vec3 v, vec3 l, vec3 f0, float roughness) {
    const vec3 h = normalize(v + l);
    const float n_dot_v = max(dot(n, v), 1e-4);
    const float n_dot_l = max(dot(n, l), 0.0);
    const float n_dot_h = max(dot(n, h), 0.0);
    const float v_dot_h = max(dot(v, h), 0.0);
    const float alpha = roughness * roughness;
    const float d = DistributionGGX(n_dot_h, alpha);
    const float vis = VisibilitySmithGGXCorrelated(n_dot_v, n_dot_l, alpha);
    return d * vis * FresnelSchlick(v_dot_h, f0);
}

vec3 ClearcoatBRDF(vec3 n, vec3 v, vec3 l, float roughness) {
    const vec3 h = normalize(v + l);
    const float n_dot_v = max(dot(n, v), 1e-4);
    const float n_dot_l = max(dot(n, l), 0.0);
    const float n_dot_h = max(dot(n, h), 0.0);
    const float v_dot_h = max(dot(v, h), 0.0);
    const float alpha = roughness * roughness;
    const float d = DistributionGGX(n_dot_h, alpha);
    const float vis = VisibilitySmithGGXCorrelated(n_dot_v, n_dot_l, alpha);
    return d * vis * FresnelSchlick(v_dot_h, vec3(0.04), 1.0);
}
