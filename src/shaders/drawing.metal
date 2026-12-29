#include <metal_stdlib>
using namespace metal;

struct VertexInput
{
    float2 position [[attribute(0)]];
    float2 uv [[attribute(1)]];
    float4 color [[attribute(2)]];
    uint source [[attribute(3)]];
    float4 bounds [[attribute(4)]];
    float distance_smoothing [[attribute(5)]];
    float weight [[attribute(6)]];
};

struct VertexOutput
{
    float4 position [[position]];
    float2 uv;
    float4 color;
    uint source [[flat]];
    float4 bounds [[flat]];
    float distance_smoothing [[flat]];
    float2 axis [[flat]];
};

vertex VertexOutput draw_vertex(VertexInput input [[stage_in]])
{
    bool oriented = (input.source & 24u) != 0u;
    float weight = oriented ? 1.0f : input.weight;
    float2 axis = oriented ? float2(cos(input.weight), sin(input.weight)) : float2(1, 0);
    return {float4(input.position * weight, 0.0, weight), input.uv, input.color, input.source,
            input.bounds, input.distance_smoothing, axis};
}

#define MIX mix
#define FRACTION fract
#include "texture_mapping.inc"

float4 bounded_sample(texture2d<float> source, sampler filter, float4 bounds, float2 uv, float2 dimensions)
{
    if (any(uv < 0.0) || any(uv > 1.0)) {
        return float4(0);
    }
    return source.sample(filter, texture_coords(uv, bounds, dimensions), level(0));
}

#define FILTER_SOURCE texture2d<float> source, sampler filter, float4 bounds
#define FILTER_SAMPLE(uv) bounded_sample(source, filter, bounds, (uv), dimensions)
#define TRANSITION_SOURCES texture2d<float> source, sampler filter, texture2d<float> target, sampler target_filter, float4 bounds, constant float4* effect
#define TRANSITION_FROM(uv) bounded_sample(source, filter, bounds, (uv), effect[1].xy)
#define TRANSITION_TO(uv) bounded_sample(target, target_filter, effect[5], (uv), effect[1].zw)
#include "texture_filters.inc"
#undef FILTER_SAMPLE
#undef FILTER_SOURCE

float4 repeat_color(texture2d<float> source, sampler filter, float2 uv, float2 dimensions, float4 bounds, bool linear)
{
    float2 texel = fract(uv) * dimensions;
    if (!linear) {
        return source.sample(filter, repeat_uv(floor(texel), dimensions, bounds), level(0));
    }
    float2 index = floor(texel - 0.5), f = fract(texel - 0.5);
    float4 a = source.sample(filter, repeat_uv(index, dimensions, bounds), level(0));
    float4 b = source.sample(filter, repeat_uv(index + float2(1, 0), dimensions, bounds), level(0));
    float4 c = source.sample(filter, repeat_uv(index + float2(0, 1), dimensions, bounds), level(0));
    float4 d = source.sample(filter, repeat_uv(index + 1, dimensions, bounds), level(0));
    return mix(mix(a, b, f.x), mix(c, d, f.x), f.y);
}

float4 mapped_color(VertexOutput input, texture2d<float> source, sampler filter, texture2d<float> map_source,
                    sampler map_filter, constant float4* effect)
{
    uint mode = uint(effect[0].x);
    float2 dims = effect[1].xy, uv = effect_uv(input.uv, input.bounds, mode);
    if (mode == 16) {
        float4 base = source.sample(filter, texture_coords(uv, input.bounds, dims), level(0));
        float2 coord = texture_coords(uv, effect[5], effect[1].zw);
        float4 light = effect[6].x == 0 ? source.sample(filter, coord, level(0)) :
                                          map_source.sample(map_filter, coord, level(0));
        return lightmap_color(base, light, effect[2].x);
    }
    if (mode == 15) {
        if (effect[6].x == 0) {
            return transition_color(source, filter, source, filter, input.bounds, effect,
                                    uv, effect[0].zw, effect[2], effect[3], effect[4]);
        }
        return transition_color(source, filter, map_source, map_filter, input.bounds, effect,
                                uv, effect[0].zw, effect[2], effect[3], effect[4]);
    }
    if (mode >= 9 && mode <= 14) {
        return filter_texture(source, filter, input.bounds, mode, uv, dims, effect[2], effect[3], effect[4]);
    }
    if (mode == 8) {
        return gradient_color(uv, effect[2], effect[3], effect[4]);
    }
    if (mode == 7 && uv.y <= effect[2].w) {
        return float4(0);
    }
    if (mode == 6) {
        float2 coord = texture_coords(uv, effect[5], effect[1].zw);
        float4 map = effect[6].x == 0 ? source.sample(filter, coord, level(0)) :
                                        map_source.sample(map_filter, coord, level(0));
        float2 centered = map.a > 0 ? (2.0 * map.rg / map.a - 1.0) * map.a : float2(0, 0);
        uv += centered * effect[2].xy / dims;
    } else {
        uv = mapping_coordinates(mode, uv, effect[0].zw, dims, effect[2], effect[3]);
    }
    if (mode == 2 || mode == 7) {
        return repeat_color(source, filter, uv, dims, input.bounds, effect[0].y != 0.0);
    }
    if (any(uv < 0.0) || any(uv > 1.0)) {
        return float4(0);
    }
    return source.sample(filter, texture_coords(uv, input.bounds, dims), level(0));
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
    default: return mix(2.0 * backdrop * source, 1.0 - 2.0 * (1.0 - backdrop) * (1.0 - source),
                        step(0.5, backdrop));
    }
}

fragment float4 draw_fragment(VertexOutput input [[stage_in]],
                              texture2d<float> texture0 [[texture(0)]],
                              texture2d<float> texture1 [[texture(1)]],
                              texture2d<float> texture2 [[texture(2)]],
                              texture2d<float> texture3 [[texture(3)]],
                              texture2d<float> clip_texture [[texture(4)]],
                              texture2d<float> backdrop_texture [[texture(5)]],
                              sampler sampler0 [[sampler(0)]],
                              sampler sampler1 [[sampler(1)]],
                              sampler sampler2 [[sampler(2)]],
                              sampler sampler3 [[sampler(3)]],
                              sampler clip_sampler [[sampler(4)]],
                              sampler backdrop_sampler [[sampler(5)]],
                              constant float4* uniforms [[buffer(0)]])
{
    float4 sample_color;
    constant float4* effect = uniforms + 1;
    float4 clip_options = uniforms[0];
    float2 target_uv = input.position.xy * clip_options.xy;
    bool lighting = input.source >= 4u && input.source < 16u;
    if (input.source == 4u || input.source == 5u) {
        sample_color = light_color(input.source, float4(0), input.uv, input.bounds, input.axis, input.distance_smoothing);
    } else if ((input.source & 32u) != 0u) {
        uint2 texel = uint2(sprite_texel(input.source, input.uv, input.bounds));
        switch (input.source & 3u) {
        case 0: sample_color = texture0.read(texel); break;
        case 1: sample_color = texture1.read(texel); break;
        case 2: sample_color = texture2.read(texel); break;
        default: sample_color = texture3.read(texel); break;
        }
    } else if (effect[0].x == 1.0f || effect[0].x == 12.0f) {
        // Plain mappings and color adjustments can batch across textures.
        float2 dims = effect[1].xy;
        float2 uv = effect_uv(input.uv, input.bounds, uint(effect[0].x));
        switch (input.source) {
        case 0: sample_color = bounded_sample(texture0, sampler0, input.bounds, uv, dims); break;
        case 1: sample_color = bounded_sample(texture1, sampler1, input.bounds, uv, dims); break;
        case 2: sample_color = bounded_sample(texture2, sampler2, input.bounds, uv, dims); break;
        default: sample_color = bounded_sample(texture3, sampler3, input.bounds, uv, dims); break;
        }
        if (effect[0].x == 12.0f) {
            sample_color = adjust_color(sample_color, effect[2], effect[3], effect[4].xyz);
        }
    } else if (effect[0].x > 0) {
        sample_color = mapped_color(input, texture0, sampler0, texture1, sampler1, effect);
    } else {
        float2 uv = lighting ? target_uv : clamp(input.uv, input.bounds.xy, input.bounds.zw);
        switch (input.source & 3u) {
        case 0: sample_color = texture0.sample(sampler0, uv, level(0)); break;
        case 1: sample_color = texture1.sample(sampler1, uv, level(0)); break;
        case 2: sample_color = texture2.sample(sampler2, uv, level(0)); break;
        default: sample_color = texture3.sample(sampler3, uv, level(0)); break;
        }
        if (lighting) {
            sample_color = light_color(input.source, sample_color, input.uv, input.bounds, input.axis, input.distance_smoothing);
        }
    }
    if ((input.source & 16u) != 0u) sample_color = write_normal(sample_color, input.source, input.axis);
    if (!lighting && input.distance_smoothing > 0.0) {
        const float edge = 128.0 / 255.0;
        sample_color = float4(smoothstep(edge - input.distance_smoothing, edge + input.distance_smoothing,
                                         sample_color.a));
    }
    float mask = clip_options.z > 0.0 ? clip_texture.sample(clip_sampler, target_uv, level(0)).a : 1.0;
    float4 source = sample_color * input.color * mask;
    uint mode = uint(clip_options.w);
    if (mode < 3) {
        return source;
    }
    float4 backdrop = backdrop_texture.sample(backdrop_sampler, target_uv, level(0));
    if (mode == 3) {
        if (lighting && sample_color.a == 0.0f) return backdrop;
        return source + backdrop * (1.0 - mask);
    }
    float3 blended = blend_colors(mode, backdrop.rgb / max(backdrop.a, 1e-6f), source.rgb / max(source.a, 1e-6f));
    float alpha = source.a + backdrop.a * (1.0 - source.a);
    float3 color = source.rgb * (1.0 - backdrop.a) + backdrop.rgb * (1.0 - source.a) + blended * source.a * backdrop.a;
    return float4(color, alpha);
}
