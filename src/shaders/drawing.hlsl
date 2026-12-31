struct VertexInput
{
    float2 position : TEXCOORD0;
    float2 uv : TEXCOORD1;
    float4 color : TEXCOORD2;
    uint source : TEXCOORD3;
    float4 bounds : TEXCOORD4;
    float distance_smoothing : TEXCOORD5;
    float weight : TEXCOORD6;
};

struct VertexOutput
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
    float4 color : TEXCOORD1;
    nointerpolation uint source : TEXCOORD2;
    nointerpolation float4 bounds : TEXCOORD3;
    nointerpolation float distance_smoothing : TEXCOORD4;
    nointerpolation float2 axis : TEXCOORD5;
};

#ifdef BLIT_WEBGL
cbuffer WebViewport : register(b0, space1)
{
    float4 viewport_transform;
};
#endif

VertexOutput draw_vertex(VertexInput input)
{
    VertexOutput result;
    bool oriented = (input.source & 24u) != 0u;
    float weight = oriented ? 1.0f : input.weight;
    result.position = float4(input.position * weight, 0.0, weight);
    result.axis = oriented ? float2(cos(input.weight), sin(input.weight)) : float2(1, 0);
#ifdef BLIT_WEBGL
    result.position.y *= viewport_transform.x;
#endif
    result.uv = input.uv;
    result.color = input.color;
    result.source = input.source;
    result.bounds = input.bounds;
    result.distance_smoothing = input.distance_smoothing;
    return result;
}

#ifdef __spirv__
#define COMBINED [[vk::combinedImageSampler]]
#else
#define COMBINED
#endif
COMBINED Texture2D<float4> texture0 : register(t0, space2);
COMBINED Texture2D<float4> texture1 : register(t1, space2);
COMBINED Texture2D<float4> texture2 : register(t2, space2);
COMBINED Texture2D<float4> texture3 : register(t3, space2);
COMBINED Texture2D<float4> clip_texture : register(t4, space2);
COMBINED Texture2D<float4> backdrop_texture : register(t5, space2);
COMBINED SamplerState sampler0 : register(s0, space2);
COMBINED SamplerState sampler1 : register(s1, space2);
COMBINED SamplerState sampler2 : register(s2, space2);
COMBINED SamplerState sampler3 : register(s3, space2);
COMBINED SamplerState clip_sampler : register(s4, space2);
COMBINED SamplerState backdrop_sampler : register(s5, space2);

cbuffer ClipOptions : register(b0, space3)
{
    float4 clip_options;
    float4 effect[7];
};

#define MIX lerp
#define FRACTION frac
#include "texture_mapping.inc"

float4 sample_page(uint source, float2 uv)
{
    switch (source) {
    case 0: return texture0.SampleLevel(sampler0, uv, 0);
    case 1: return texture1.SampleLevel(sampler1, uv, 0);
    case 2: return texture2.SampleLevel(sampler2, uv, 0);
    default: return texture3.SampleLevel(sampler3, uv, 0);
    }
}

float4 bounded_sample(VertexOutput input, float2 uv, float2 dimensions)
{
    if (any(uv < 0.0) || any(uv > 1.0)) {
        return 0;
    }
    return sample_page(input.source, texture_coords(uv, input.bounds, dimensions));
}

#define FILTER_SOURCE VertexOutput input
#define FILTER_SAMPLE(uv) bounded_sample(input, (uv), dimensions)
#define TRANSITION_SOURCES VertexOutput input
#define TRANSITION_FROM(uv) bounded_sample(input, (uv), effect[1].xy)
#define TRANSITION_TO(uv) sample_page(uint(effect[6].x), texture_coords((uv), effect[5], effect[1].zw))
#include "texture_filters.inc"
#undef FILTER_SAMPLE
#undef FILTER_SOURCE

float4 repeat_color(uint page, float2 uv, float2 dimensions, float4 bounds)
{
    float2 texel = frac(uv) * dimensions;
    if (effect[0].y == 0.0) {
        return sample_page(page, repeat_uv(floor(texel), dimensions, bounds));
    }
    float2 index = floor(texel - 0.5), f = frac(texel - 0.5);
    float4 a = sample_page(page, repeat_uv(index, dimensions, bounds));
    float4 b = sample_page(page, repeat_uv(index + float2(1, 0), dimensions, bounds));
    float4 c = sample_page(page, repeat_uv(index + float2(0, 1), dimensions, bounds));
    float4 d = sample_page(page, repeat_uv(index + 1, dimensions, bounds));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

float4 mapped_color(VertexOutput input)
{
    uint mode = (uint)effect[0].x;
    float2 dims = effect[1].xy;
    float2 uv = effect_uv(input.uv, input.bounds, mode);
    // DXIL variants cover disjoint sets of batch modes. Keep one source
    // for their calculations and the combined shader on other backends.
#ifndef BLIT_DXIL_FILTERS
    if (mode == 16) {
        float4 base = sample_page(input.source, texture_coords(uv, input.bounds, dims));
        float4 light = sample_page((uint)effect[6].x, texture_coords(uv, effect[5], effect[1].zw));
        return lightmap_color(base, light, effect[2].x);
    }
#endif
#ifndef BLIT_DXIL_MAPPING
    if (mode == 15) {
        return transition_color(input, uv, effect[0].zw, effect[2], effect[3], effect[4]);
    }
    if (mode >= 9 && mode <= 14) {
        return filter_texture(input, mode, uv, dims, effect[2], effect[3], effect[4]);
    }
#endif
#ifdef BLIT_DXIL_FILTERS
    return 0;
#else
    if (mode == 8) {
        return gradient_color(uv, effect[2], effect[3], effect[4]);
    }
    if (mode == 7 && uv.y <= effect[2].w) {
        return 0;
    }
    if (mode == 6) {
        float4 map = sample_page((uint)effect[6].x, texture_coords(uv, effect[5], effect[1].zw));
        float2 centered = map.a > 0 ? (2.0 * map.rg / map.a - 1.0) * map.a : float2(0, 0);
        uv += centered * effect[2].xy / dims;
    } else {
        uv = mapping_coordinates(mode, uv, effect[0].zw, dims, effect[2], effect[3]);
    }
    if (mode == 2 || mode == 7) {
        return repeat_color(input.source, uv, dims, input.bounds);
    }
    if (any(uv < 0.0) || any(uv > 1.0)) {
        return 0;
    }
    return sample_page(input.source, texture_coords(uv, input.bounds, dims));
#endif
}

float3 blend_colors(uint mode, float3 backdrop, float3 source)
{
    switch (mode) {
    case 4: return backdrop * source;
    case 5: return saturate(backdrop + source);
    case 6: return saturate(backdrop - source);
    case 7: return min(backdrop, source);
    case 8: return max(backdrop, source);
    case 9: return abs(backdrop - source);
    default: return lerp(2.0 * backdrop * source, 1.0 - 2.0 * (1.0 - backdrop) * (1.0 - source),
                         step(0.5, backdrop));
    }
}

float4 draw_fragment(VertexOutput input) : SV_Target0
{
    float2 target_uv = input.position.xy * clip_options.xy;
    float4 sample_color;
#if defined(BLIT_DXIL_MAPPING) || defined(BLIT_DXIL_FILTERS)
    bool lighting = false;
    sample_color = mapped_color(input);
#else
    bool lighting = input.source >= 4u && input.source < 16u;
    if (lighting) {
        float4 normals = float4(0, 0, 0, 0);
        if (input.source >= 8u) normals = sample_page(input.source & 3u, target_uv);
        sample_color = light_color(input.source, normals, input.uv, input.bounds, input.axis, input.distance_smoothing);
    } else {
        if ((input.source & 32u) != 0u) {
            int3 texel = int3(sprite_texel(input.source, input.uv, input.bounds), 0);
            switch (input.source & 3u) {
            case 0: sample_color = texture0.Load(texel); break;
            case 1: sample_color = texture1.Load(texel); break;
            case 2: sample_color = texture2.Load(texel); break;
            default: sample_color = texture3.Load(texel); break;
            }
        } else {
#ifdef BLIT_DXIL_PLAIN
            sample_color = sample_page(input.source & 3u, clamp(input.uv, input.bounds.xy, input.bounds.zw));
#else
            sample_color = effect[0].x > 0 ? mapped_color(input) :
                           sample_page(input.source & 3u, clamp(input.uv, input.bounds.xy, input.bounds.zw));
#endif
        }
        if ((input.source & 16u) != 0u) sample_color = write_normal(sample_color, input.source, input.axis);
    }
#endif
    if (!lighting && input.distance_smoothing > 0.0) {
        const float edge = 128.0 / 255.0;
        float coverage = smoothstep(edge - input.distance_smoothing, edge + input.distance_smoothing, sample_color.a);
        sample_color = coverage.xxxx;
    }
    float mask = clip_options.z > 0.0 ? clip_texture.SampleLevel(clip_sampler, target_uv, 0.0).a : 1.0;
    float4 source = sample_color * input.color * mask;
    uint mode = (uint)clip_options.w;
    if (mode < 3) {
        return source;
    }
    float4 backdrop = backdrop_texture.SampleLevel(backdrop_sampler, target_uv, 0.0);
    if (mode == 3) {
        if (lighting && sample_color.a == 0.0f) return backdrop;
        return source + backdrop * (1.0 - mask);
    }
    float3 blended = blend_colors(mode, backdrop.rgb / max(backdrop.a, 1e-6), source.rgb / max(source.a, 1e-6));
    float alpha = source.a + backdrop.a * (1.0 - source.a);
    float3 color = source.rgb * (1.0 - backdrop.a) + backdrop.rgb * (1.0 - source.a) + blended * source.a * backdrop.a;
    return float4(color, alpha);
}
