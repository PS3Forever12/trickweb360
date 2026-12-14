// SPDX-License-Identifier: GPL-2.0-only
// NIS-подобное увеличение: 3x3 с обострением и ограничением по соседям.
// Не копия NVIDIA Image Scaling: та же идея (резкость при апскейле) без её
// точных весов, чтобы не тащить чужую реализацию в GPL-дерево.
sampler2D page : register(s0);
float4 texel : register(c0);

float4 ps_main(float2 uv : TEXCOORD0) : COLOR0
{
    float2 dx = float2(texel.x, 0.0);
    float2 dy = float2(0.0, texel.y);
    float4 center = tex2D(page, uv);
    float3 c = center.rgb;
    float3 n = tex2D(page, uv - dy).rgb;
    float3 s = tex2D(page, uv + dy).rgb;
    float3 w = tex2D(page, uv - dx).rgb;
    float3 e = tex2D(page, uv + dx).rgb;

    /* Ограничение по соседям: ореолы обострения не выходят за локальный
     * диапазон, поэтому текст остаётся чётким, а края не «звенят». */
    float3 lo = min(c, min(min(n, s), min(w, e)));
    float3 hi = max(c, max(max(n, s), max(w, e)));
    float3 blur = 0.25 * (n + s + w + e);
    float3 sharp = c + 0.55 * (c - blur);
    return float4(saturate(clamp(sharp, lo, hi)), center.a);
}
