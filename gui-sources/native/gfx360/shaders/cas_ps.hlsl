// SPDX-License-Identifier: GPL-2.0-only
sampler2D page : register(s0);
float4 texel : register(c0);

float4 ps_main(float2 uv : TEXCOORD0) : COLOR0
{
    float2 dx = float2(texel.x, 0.0);
    float2 dy = float2(0.0, texel.y);
    float4 center = tex2D(page, uv);
    float3 north = tex2D(page, uv - dy).rgb;
    float3 west = tex2D(page, uv - dx).rgb;
    float3 east = tex2D(page, uv + dx).rgb;
    float3 south = tex2D(page, uv + dy).rgb;
    float3 lo = min(center.rgb, min(min(north, west), min(east, south)));
    float3 hi = max(center.rgb, max(max(north, west), max(east, south)));
    float3 nw = tex2D(page, uv - dx - dy).rgb;
    float3 ne = tex2D(page, uv + dx - dy).rgb;
    float3 sw = tex2D(page, uv - dx + dy).rgb;
    float3 se = tex2D(page, uv + dx + dy).rgb;
    float3 lo2 = lo + min(lo, min(min(nw, ne), min(sw, se)));
    float3 hi2 = hi + max(hi, max(max(nw, ne), max(sw, se)));
    float3 contrast = saturate(min(lo2, 2.0 - hi2) / max(hi2, 0.0001));
    float3 weight = -0.15 * sqrt(contrast);
    precise float3 rgb = saturate((center.rgb + weight * (north + west + east + south)) / (1.0 + 4.0 * weight));
    return float4(rgb, center.a);
}
