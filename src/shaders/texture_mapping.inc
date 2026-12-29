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

// Match sprite and effect ties in the frame's original orientation.
// Each nearest input stores its negated texel stride in bounds.zw.
float2 frame_texel(float2 uv, float2 size)
{
    return clamp(floor(uv * size), float2(0, 0), size - 1.0f);
}

// A covered edge of an effect quad can interpolate just outside [0, 1].
// Bound the initial coordinates only. A later displacement or a mesh
// may deliberately sample outside the frame.
float2 effect_uv(float2 uv, float4 bounds, uint mode)
{
    return bounds.z < 0.0f && mode != 1u ? saturate(uv) : uv;
}

float2 texture_coords(float2 uv, float4 bounds, float2 size)
{
    if (bounds.z < 0.0f) {
        float2 pixel = frame_texel(uv, size);
        return bounds.xy - (pixel + 0.5f) * bounds.zw;
    }
    float2 inset = 0.5f / size;
    return MIX(bounds.xy, bounds.zw, clamp(uv, inset, 1.0f - inset));
}

// Light vertices use local coordinates in [-1, 1] and a flat profile
// containing falloff, intensity and the outer and inner beam cosines.
float light_amount(float2 local_uv, float4 profile)
{
    float radius = length(local_uv);
    if (radius >= 1.0f) return 0.0f;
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
    return amount * profile.y;
}

// Resolve nearest ties before converting to the packed orientation.
int2 sprite_texel(uint tag, float2 local_uv, float4 bounds)
{
    bool rotated = (tag & 64u) != 0u;
    int2 pixel = int2(frame_texel(local_uv, rotated ? bounds.wz : bounds.zw));
    if (rotated) pixel = int2(int(bounds.z) - 1 - pixel.y, pixel.x);
    return int2(bounds.xy) + pixel;
}

float2 rotate_direction(float2 v, float2 axis)
{
    return float2(v.x * axis.x - v.y * axis.y, v.x * axis.y + v.y * axis.x);
}

float3 read_normal(float4 texel)
{
    // Stored RGB is premultiplied. Subtract the encoded zero before
    // normalizing so transparent edges cannot bias the direction.
    float3 v = texel.rgb * 255.0f - 128.0f * texel.a;
    // For an 8-bit neutral, all three channels are round(128 * alpha).
    // Rounding can exceed half a unit in length, but never per channel.
    bool neutral = v.x == v.y && v.x == v.z && abs(v.x) < 0.5f;
    return neutral || dot(v, v) < 0.25f ? float3(0, 0, 1) : normalize(v);
}

float4 write_normal(float4 texel, uint tag, float2 axis)
{
    // Unmapped artwork occludes earlier directions with its own coverage.
    if ((tag & 128u) != 0u) return float4(128.0f / 255.0f, 128.0f / 255.0f, 1, 1) * texel.a;
    float3 n = read_normal(texel);
    if ((tag & 4u) != 0u) n.x = -n.x;
    if ((tag & 8u) != 0u) n.y = -n.y;
    n.xy = rotate_direction(n.xy, axis);
    return float4((n * 127.0f + 128.0f) * (texel.a / 255.0f), texel.a);
}

float4 light_color(uint tag, float4 texel, float2 uv, float4 profile, float2 axis, float height)
{
    float amount;
    if (tag == 4u) {
        amount = saturate(light_amount(uv, profile));
    } else if (tag == 5u) {
        amount = saturate(profile.z * profile.w);
    } else {
        float3 normal = read_normal(texel);
        if (tag < 12u) {
            // Cone UVs rotate with the light. Convert the vector toward
            // the lamp back to the world axes used by the normal canvas.
            float3 toward = normalize(float3(rotate_direction(-uv, axis), height));
            amount = light_amount(uv, profile) * dot(normal, toward);
        } else {
            amount = dot(normal, profile.xyz) * profile.w;
        }
        amount = saturate(amount) * texel.a;
    }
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
    case 17: {
        // Measure the ring in destination units even on stretched sources.
        float2 delta = uv * destination - a.xy;
        float distance_from_center = length(delta);
        float offset = distance_from_center - a.z;
        if (abs(offset) >= b.y) return uv;
        float envelope = 1.0f - smoothstep(0.0f, b.y, abs(offset));
        float shift = a.w * envelope * sin(tau * (offset / b.x));
        // Fade the radial direction through the center to avoid a pinhole.
        float2 direction = delta / max(distance_from_center, 0.25f * b.x);
        return saturate(uv - direction * shift / destination);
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
