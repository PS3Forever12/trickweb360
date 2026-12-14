// SPDX-License-Identifier: GPL-2.0-only
// Xenos shader model 3 vertex input matches the browser's page quad.
struct Vertex {
    float4 position : POSITION0;
    float2 uv : TEXCOORD0;
};

Vertex vs_main(Vertex input)
{
    return input;
}
