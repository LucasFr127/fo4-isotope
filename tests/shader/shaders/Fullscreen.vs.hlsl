// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

struct FullscreenVertex
{
    float4 position : SV_POSITION0;
    float4 texcoord0 : TEXCOORD0;
    float4 texcoord1 : TEXCOORD1;
};

FullscreenVertex main(uint vertexId : SV_VertexID)
{
    const float2 position = float2(
        vertexId == 2u ? 3.0f : -1.0f,
        vertexId == 1u ? 3.0f : -1.0f);
    const float2 texcoord = float2(
        vertexId == 2u ? 2.0f : 0.0f,
        vertexId == 1u ? -1.0f : 1.0f);
    FullscreenVertex output;
    output.position = float4(position, 0.0f, 1.0f);
    output.texcoord0 = texcoord.xyxy;
    output.texcoord1 = texcoord.xyxy;
    return output;
}

// The game's backdrop vertex stage passes COLOR1 in the second varying.
struct UiBackdropVertex
{
    float4 position : SV_POSITION0;
    float4 texcoord : TEXCOORD0;
    float4 color : COLOR1;
};

UiBackdropVertex mainUiBackdrop(uint vertexId : SV_VertexID)
{
    const FullscreenVertex fullscreen = main(vertexId);
    UiBackdropVertex output;
    output.position = fullscreen.position;
    output.texcoord = fullscreen.texcoord0;
    output.color = 1.0f;
    return output;
}

// The game's sky vertex stages pass a color and the current and previous world positions, the
// textured one behind a texture coordinate. Each varies over the target.
struct SkyVarying
{
    float4 color;
    float4 world;
    float4 previousWorld;
};

SkyVarying SkyVaryingAt(float2 texcoord)
{
    SkyVarying output;
    output.color = float4(texcoord.x, 0.5f * texcoord.x, 0.25f * texcoord.x, 1.0f);
    output.world = float4(texcoord, 2.0f, 1.0f);
    output.previousWorld = float4(texcoord.x + 0.25f, texcoord.y - 0.5f, 3.0f, 1.0f);
    return output;
}

void mainSkyDome(uint vertexId : SV_VertexID, out float4 position : SV_POSITION0, out float4 color : COLOR0,
    out float4 world : POSITION0, out float4 previousWorld : POSITION1)
{
    const FullscreenVertex fullscreen = main(vertexId);
    const SkyVarying sky = SkyVaryingAt(fullscreen.texcoord0.xy);
    position = fullscreen.position;
    color = sky.color;
    world = sky.world;
    previousWorld = sky.previousWorld;
}

void mainSkyDomeTextured(uint vertexId : SV_VertexID, out float4 position : SV_POSITION0,
    out float2 texcoord : TEXCOORD0, out float4 color : COLOR0, out float4 world : POSITION0,
    out float4 previousWorld : POSITION1)
{
    texcoord = main(vertexId).texcoord0.xy;
    mainSkyDome(vertexId, position, color, world, previousWorld);
}
