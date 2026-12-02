// Basic lit shader for skinned and rigid opaque meshes (player model, bow and arrows, enemy cubes).
//
// Root signature (built in C++, SceneRenderer.cpp):
//   b0  root CBV        FrameConstants  - once per frame
//   b1  root constants  ObjectConstants - per draw (world matrix + color + emissive, 24 DWORDs)
//   b2  root CBV        BonePalette     - per draw; identity for rigid meshes, a posed palette for skinned ones
//
// Vertices carry up to 4 bone influences. Rigid primitives use bone 0 with weight 1 and the identity palette,
// so the same path renders them unchanged.
//
// Matrices are written by DirectXMath (row-vector convention), so they are declared row_major
// and multiplied as mul(vector, matrix).

cbuffer FrameConstants : register(b0)
{
    row_major float4x4 g_viewProj;
    float3 g_lightDir;   // direction the light travels, normalized
    float g_ambient;
    float3 g_cameraPos;
    float g_rimStrength;
    float3 g_fogColor;   // equals the clear color, so distant geometry dissolves into the sky
    float g_fogDensity;  // per metre; 0 disables fog
    float g_fogStart;    // metres from the camera before fog begins
};

cbuffer ObjectConstants : register(b1)
{
    row_major float4x4 g_world;
    float4 g_color;
    float g_emissive;    // 0 = lit, 1 = unlit self-illuminated (cooked from Emission materials)
};

// Glowing surfaces keep this share of their fog-free color even far away.
static const float kEmissiveFogResistance = 0.6f;

cbuffer BonePalette : register(b2)
{
    // Per bone: inverse bind * global pose. Only the first boneCount entries are read.
    row_major float4x4 g_bones[256];
};

struct VSInput
{
    float3 position : POSITION;
    float3 normal : NORMAL;
    uint4 joints : BLENDINDICES;   // palette indices
    float4 weights : BLENDWEIGHT;  // normalized from unorm8, sums to 1
};

struct PSInput
{
    float4 position : SV_POSITION;
    float3 worldPos : WORLDPOS;
    float3 normal : NORMAL;
};

PSInput VSMain(VSInput input)
{
    // Linear blend skinning: the weighted sum of the bone matrices, then the usual world transform.
    const float4x4 skin = g_bones[input.joints.x] * input.weights.x +
                          g_bones[input.joints.y] * input.weights.y +
                          g_bones[input.joints.z] * input.weights.z +
                          g_bones[input.joints.w] * input.weights.w;

    PSInput output;
    const float4 skinnedPos = mul(float4(input.position, 1.0f), skin);
    const float4 worldPos = mul(skinnedPos, g_world);
    output.position = mul(worldPos, g_viewProj);
    output.worldPos = worldPos.xyz;
    // Skinning and uniform scale + rotation only, so the upper 3x3 is a valid normal matrix.
    const float3 skinnedNormal = mul(input.normal, (float3x3)skin);
    output.normal = mul(skinnedNormal, (float3x3)g_world);
    return output;
}

float4 PSMain(PSInput input) : SV_TARGET
{
    const float3 n = normalize(input.normal);
    const float3 toCamera = normalize(g_cameraPos - input.worldPos);

    const float diffuse = saturate(dot(n, -g_lightDir));
    // Rim term keeps silhouettes readable against the pure black background.
    const float rim = pow(1.0f - saturate(dot(n, toCamera)), 3.0f) * g_rimStrength;

    const float3 lit = g_color.rgb * (g_ambient + (1.0f - g_ambient) * diffuse) + rim;
    const float3 shaded = lerp(saturate(lit), g_color.rgb, g_emissive);

    const float distance = length(g_cameraPos - input.worldPos);
    float fog = 1.0f - exp(-g_fogDensity * max(distance - g_fogStart, 0.0f));
    fog *= 1.0f - kEmissiveFogResistance * g_emissive;
    return float4(saturate(lerp(shaded, g_fogColor, fog)), g_color.a);
}
