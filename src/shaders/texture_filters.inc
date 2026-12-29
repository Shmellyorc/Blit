float dissolve_threshold(float2 texel, float2 seed_parts)
{
    uint seed = (uint(seed_parts.y) << 16) | uint(seed_parts.x);
    uint hash = uint(texel.x) * 0x8da6b343u ^ uint(texel.y) * 0xd8163841u ^ seed;
    hash ^= hash >> 16;
    hash *= 0x7feb352du;
    hash ^= hash >> 15;
    hash *= 0x846ca68bu;
    hash ^= hash >> 16;
    return float(hash >> 8) / 16777216.0f;
}

float4 adjust_color(float4 color, float4 amount, float4 mask, float3 tone)
{
    float3 straight = color.rgb / max(color.a, 1e-6f);
    straight = (straight * amount.x - 0.5f) * amount.y + 0.5f;
    float gray = dot(straight, float3(0.2126f, 0.7152f, 0.0722f));
    straight = MIX(float3(gray, gray, gray), straight, amount.z);
    float mean = (straight.r + straight.g + straight.b) / 3.0f;
    straight = straight * amount.w + (straight.zxy - straight.yzx) * (tone.x * 0.57735026919f) +
               (1.0f - amount.w) * mean;
    // Finish in straight RGB before the single gamut clamp and mask.
    if (tone.y > 0.0f) {
        float3 sepia = float3(dot(straight, float3(0.393f, 0.769f, 0.189f)),
                              dot(straight, float3(0.349f, 0.686f, 0.168f)),
                              dot(straight, float3(0.272f, 0.534f, 0.131f)));
        straight = MIX(straight, sepia, tone.y);
    }
    straight.r *= 1.0f + tone.z;
    straight.b *= 1.0f - tone.z;
    float alpha = color.a * mask.a;
    return float4(saturate(straight) * mask.rgb * alpha, alpha);
}

float4 filter_texture(FILTER_SOURCE, uint mode, float2 uv, float2 dimensions, float4 a, float4 b, float4 c)
{
    if (mode == 9) {
        float2 start = floor(uv * dimensions / a.xy) * a.xy;
        return FILTER_SAMPLE((start + min(a.xy, dimensions - start) * 0.5f) / dimensions);
    }
    if (mode == 13) {
        uv = (uv * (dimensions + 2.0f * a.z) - a.z) / dimensions;
        int radius = int(a.x);
        float center = FILTER_SAMPLE(uv).a;
        float cover = center;
        bool inner = a.y > 0.0f;
        for (int y = -radius; y <= radius && cover != (inner ? 0.0f : 1.0f); ++y) {
            for (int x = -radius; x <= radius; ++x) {
                if (x * x + y * y <= radius * radius) {
                    float alpha = FILTER_SAMPLE(uv + float2(x, y) / dimensions).a;
                    cover = inner ? min(cover, alpha) : max(cover, alpha);
                }
            }
        }
        float edge = abs(cover - center);
        return float4(edge, edge, edge, edge);
    }
    if (mode == 14) {
        uv = (uv * (dimensions + 2.0f * a.w) - a.w) / dimensions;
        int radius = int(a.x);
        float sigma = max(a.x / 2.0f, 0.5f);
        float total = 0.0f;
        float4 color = float4(0, 0, 0, 0);
        // Keep plain blur, shadow and the vertical pass free of per-tap threshold tests.
        if (b.y == 0.0f && b.z == 0.0f) {
            for (int i = -radius; i <= radius; ++i) {
                float weight = exp(-float(i * i) / (2.0f * sigma * sigma));
                color += weight * FILTER_SAMPLE(uv + float(i) * a.yz / dimensions);
                total += weight;
            }
        } else {
            // Select each texel before horizontal blur. Comparing in premultiplied
            // space gives translucent white the same cutoff as opaque white.
            for (int i = -radius; i <= radius; ++i) {
                float weight = exp(-float(i * i) / (2.0f * sigma * sigma));
                float4 tap = FILTER_SAMPLE(uv + float(i) * a.yz / dimensions);
                float excess = dot(tap.rgb - tap.a * b.y, float3(0.2126f, 0.7152f, 0.0722f));
                float coverage = b.z > 0.0f ? saturate(excess / max(tap.a * b.z, 1e-30f)) : step(0.0f, excess);
                color += weight * (tap * coverage);
                total += weight;
            }
        }
        color = saturate((color / total) * b.w);
        return b.x > 0.0f ? color.aaaa : color;
    }
    float4 color = FILTER_SAMPLE(uv);
    float2 texel = min(floor(uv * dimensions), dimensions - 1.0f);
    if (mode == 10) {
        float threshold = dissolve_threshold(texel, a.zw);
        if (threshold < a.x) {
            return float4(0, 0, 0, 0);
        }
        float edge = a.y > 0.0f && a.x > 0.0f ? saturate(1.0f - (threshold - a.x) / a.y) : 0.0f;
        return float4(MIX(color.rgb, color.a * b.rgb, edge * b.a), color.a);
    }
    if (mode == 11) {
        const float bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
        uint index = (uint(texel.x) & 3u) + 4u * (uint(texel.y) & 3u);
        float noise = (bayer[index] + 0.5f) / 16.0f - 0.5f;
        float3 straight = color.rgb / max(color.a, 1e-6f);
        float3 biased = saturate(straight + noise * a.y / a.x);
        return float4(floor(biased * a.x + 0.5f) * (color.a / a.x), color.a);
    }
    return adjust_color(color, a, b, c.xyz);
}

float4 transition_color(TRANSITION_SOURCES, float2 uv, float2 size, float4 options, float4 limits, float4 fade)
{
    float progress = options.x;
    if (progress <= 0.0f) {
        return TRANSITION_FROM(uv);
    }
    if (progress >= 1.0f) {
        return TRANSITION_TO(uv);
    }
    uint style = uint(options.y);
    float2 direction = options.zw;
    if (style == 4) {
        float2 first = uv + direction * progress;
        if (any(first < 0.0f) || any(first >= 1.0f)) {
            return TRANSITION_TO(uv - direction * (1.0f - progress));
        }
        return TRANSITION_FROM(first);
    }
    if (style == 5) {
        float block = max(1.0f, limits.x * (1.0f - abs(2.0f * progress - 1.0f)));
        float2 corner = floor(uv * size / block) * block;
        uv = (corner + min(float2(block, block), size - corner) * 0.5f) / size;
    }
    float4 first = TRANSITION_FROM(uv);
    float4 second = TRANSITION_TO(uv);
    if (style == 1) {
        return progress < 0.5f ? MIX(first, fade, progress * 2.0f) : MIX(fade, second, progress * 2.0f - 1.0f);
    }
    if (style == 2) {
        float radius = progress * length(size * 0.5f);
        float distance = length((uv - 0.5f) * size);
        progress = 1.0f - smoothstep(radius - 0.5f, radius + 0.5f, distance);
    } else if (style == 3) {
        float distance = (0.5f + dot(uv - 0.5f, direction) - progress) * dot(size, abs(direction));
        progress = 1.0f - smoothstep(-0.5f, 0.5f, distance);
    } else if (style == 6) {
        progress = progress > dissolve_threshold(floor(uv * size), limits.yz) ? 1.0f : 0.0f;
    }
    return MIX(first, second, progress);
}
