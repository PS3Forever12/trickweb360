// SPDX-License-Identifier: GPL-2.0-only
// EASU-подобное увеличение: направленное сглаживание вдоль ребра.
// Не копия AMD FSR1 EASU: идея та же (не размывать поперёк перепада),
// реализация своя и короткая.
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

    /* Сила перепада по каждой оси. Где перепад больше, там не усредняем:
     * ребро сохраняется, а не размазывается при увеличении. */
    float vertical = abs(dot(n - s, float3(0.3333, 0.3333, 0.3333)));
    float horizontal = abs(dot(w - e, float3(0.3333, 0.3333, 0.3333)));
    float wn = saturate(1.0 - vertical);
    float ws = wn;
    float ww = saturate(1.0 - horizontal);
    float we = ww;
    float3 rgb = (c + n * wn + s * ws + w * ww + e * we) / (1.0 + wn + ws + ww + we);
    return float4(saturate(rgb), center.a);
}
