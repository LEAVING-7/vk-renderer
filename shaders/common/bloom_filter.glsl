// Shared 13-tap downsample and 9-tap tent upsample filters for bloom.
// Requires a `sampler2D bloom_texture` binding in set 1.

vec3 BloomDownsample13(sampler2D source, vec2 uv) {
    const vec2 size = vec2(textureSize(source, 0));
    const vec2 t = 1.0 / max(size, vec2(1.0));
    vec3 result = vec3(0.0);
    result += texture(source, uv + t * vec2(-2.0, -2.0)).rgb * 0.03125;
    result += texture(source, uv + t * vec2( 0.0, -2.0)).rgb * 0.0625;
    result += texture(source, uv + t * vec2( 2.0, -2.0)).rgb * 0.03125;
    result += texture(source, uv + t * vec2(-2.0,  0.0)).rgb * 0.0625;
    result += texture(source, uv + t * vec2( 0.0,  0.0)).rgb * 0.125;
    result += texture(source, uv + t * vec2( 2.0,  0.0)).rgb * 0.0625;
    result += texture(source, uv + t * vec2(-2.0,  2.0)).rgb * 0.03125;
    result += texture(source, uv + t * vec2( 0.0,  2.0)).rgb * 0.0625;
    result += texture(source, uv + t * vec2( 2.0,  2.0)).rgb * 0.03125;
    result += texture(source, uv + t * vec2(-1.0, -1.0)).rgb * 0.125;
    result += texture(source, uv + t * vec2( 1.0, -1.0)).rgb * 0.125;
    result += texture(source, uv + t * vec2(-1.0,  1.0)).rgb * 0.125;
    result += texture(source, uv + t * vec2( 1.0,  1.0)).rgb * 0.125;
    return result;
}

vec3 BloomUpsampleTent(sampler2D source, vec2 uv) {
    const vec2 size = vec2(textureSize(source, 0));
    const vec2 t = 1.0 / max(size, vec2(1.0));
    vec3 result = vec3(0.0);
    result += texture(source, uv + t * vec2(-1.0, -1.0)).rgb * 0.0625;
    result += texture(source, uv + t * vec2( 0.0, -1.0)).rgb * 0.125;
    result += texture(source, uv + t * vec2( 1.0, -1.0)).rgb * 0.0625;
    result += texture(source, uv + t * vec2(-1.0,  0.0)).rgb * 0.125;
    result += texture(source, uv + t * vec2( 0.0,  0.0)).rgb * 0.25;
    result += texture(source, uv + t * vec2( 1.0,  0.0)).rgb * 0.125;
    result += texture(source, uv + t * vec2(-1.0,  1.0)).rgb * 0.0625;
    result += texture(source, uv + t * vec2( 0.0,  1.0)).rgb * 0.125;
    result += texture(source, uv + t * vec2( 1.0,  1.0)).rgb * 0.0625;
    return result;
}
