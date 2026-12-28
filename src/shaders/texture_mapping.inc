float patch_coordinate(float position, float destination, float source, float first, float last)
{
    float total = first + last;
    float scale = total > destination ? destination / total : 1.0f;
    float start = first * scale, end = last * scale;
    float pixel = position * destination;
    if (pixel < start) {
        return pixel / scale / source;
    }
    if (pixel >= destination - end) {
        return (source - (destination - pixel) / scale) / source;
    }
    float middle = max(destination - start - end, 1e-6f);
    return (first + (pixel - start) * (source - total) / middle) / source;
}

float2 texture_coords(float2 uv, float4 bounds, float2 size)
{
    float2 inset = 0.5f / size;
    return MIX(bounds.xy, bounds.zw, clamp(uv, inset, 1.0f - inset));
}

// Light vertices use local coordinates in [-1, 1] and a flat profile
// containing falloff, intensity and the outer and inner beam cosines.
float4 light_coverage(float2 local_uv, float4 profile)
{
    float radius = length(local_uv);
    if (radius >= 1.0f) return float4(0, 0, 0, 0);
    float t = 1.0f - radius;
    float amount = profile.x == 2.0f ? t * t : pow(t, profile.x);
    if (profile.z >= -1.0f && radius > 1e-6f) {
        float cosine = local_uv.x / radius;
        if (profile.w > profile.z) {
            amount *= smoothstep(profile.z, profile.w, cosine);
        } else if (cosine < profile.z) {
            amount = 0.0f;
        }
    }
    amount = saturate(amount * profile.y);
    return float4(amount, amount, amount, amount);
}

// Both samples are premultiplied. A transparent light contributes no energy.
float4 lightmap_color(float4 base, float4 light, float strength)
{
    return float4(base.rgb * MIX(float3(1, 1, 1), light.rgb, strength), base.a);
}

float2 mapping_coordinates(uint mode, float2 uv, float2 destination, float2 dimensions, float4 a, float4 b)
{
    const float tau = 6.283185307179586f;
    switch (mode) {
    case 2:
        return uv * destination / (dimensions * a.xy) + a.zw / dimensions;
    case 3:
        return float2(patch_coordinate(uv.x, destination.x, dimensions.x, a.x, a.z),
                      patch_coordinate(uv.y, destination.y, dimensions.y, a.y, a.w));
    case 4:
        return uv - a.xy / dimensions * sin(tau * (uv.yx * destination.yx / a.z + a.w));
    case 5: {
        float2 centered = (uv - 0.5f) * 2.0f;
        return uv + 0.5f * centered * dot(centered, centered) * a.xy;
    }
    case 7: {
        float depth = a.z * b.x / max((uv.y - a.w) * destination.y, 1e-6f);
        float lateral = (uv.x - 0.5f) * destination.x / b.x;
        float2 world = a.xy + depth * float2(lateral * b.y - b.z, lateral * b.z + b.y);
        return world / dimensions;
    }
    default:
        return uv;
    }
}

float2 repeat_uv(float2 texel, float2 dimensions, float4 bounds)
{
    return MIX(bounds.xy, bounds.zw, FRACTION((texel + 0.5f) / dimensions));
}

float4 gradient_color(float2 uv, float4 axis, float4 first, float4 second)
{
    float amount = saturate(dot(uv - axis.xy, axis.zw) / dot(axis.zw, axis.zw));
    return MIX(first, second, amount);
}
