// Screen-space overlay (HUD text) drawn after the 3D scene: unlit, no depth test.
//
// Root signature (built in C++, TextOverlay.cpp):
//   b0  root constants  Viewport - back buffer size in pixels
//
// Vertices are in pixels from the top-left corner of the window and carry their own color.

cbuffer Viewport : register(b0)
{
    float2 g_viewportSize;
};

struct VSInput
{
    float2 position : POSITION; // pixels, +Y down
    float4 color : COLOR;
};

struct PSInput
{
    float4 position : SV_POSITION;
    float4 color : COLOR;
};

PSInput VSMain(VSInput input)
{
    PSInput output;
    const float2 ndc = float2(input.position.x / g_viewportSize.x * 2.0f - 1.0f,
                              1.0f - input.position.y / g_viewportSize.y * 2.0f);
    output.position = float4(ndc, 0.0f, 1.0f);
    output.color = input.color;
    return output;
}

float4 PSMain(PSInput input) : SV_TARGET
{
    return input.color;
}
