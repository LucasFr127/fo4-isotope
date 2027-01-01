// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
// Quadrilaterals with the outputs of the game's effect vertex shaders, and a stand-in for the game's own pixel
// shader.

cbuffer NeonShapes : register(b2)
{
    // xy is the picture's size in pixels, z the fog's share, w how much of the vertex color is gone at the
    // picture's right border.
    float4 Picture;
    float4 VertexColor;
    // Four for each quadrilateral, of which the first three and the last three make a triangle: xy in pixels, z the depth,
    // w the view depth.
    float4 Corners[32];
};

static const uint kQuad[6] = {0u, 1u, 2u, 2u, 1u, 3u};

float4 Place(uint vertexId)
{
    const float4 corner = Corners[4u * (vertexId / 6u) + kQuad[vertexId % 6u]];
    const float2 clip = float2(2.0f * corner.x / Picture.x - 1.0f, 1.0f - 2.0f * corner.y / Picture.y);
    return float4(clip, corner.z, 1.0f) * corner.w;
}

// A texture covers the picture.
float4 Texcoord(float4 position)
{
    return float4(0.5f + float2(0.5f, -0.5f) * position.xy / position.w, 0.0f, 0.0f);
}

struct NeonVertex
{
    float4 position : SV_POSITION0;
    float4 texcoord : TEXCOORD0;
    float4 fog : COLOR1;
};

NeonVertex main(uint vertexId : SV_VertexID)
{
    NeonVertex output;
    output.position = Place(vertexId);
    output.texcoord = Texcoord(output.position);
    output.fog = float4(0.0f, 0.0f, 0.0f, Picture.z);
    return output;
}

struct NeonColorVertex
{
    float4 position : SV_POSITION0;
    float4 texcoord : TEXCOORD0;
    float4 color : COLOR0;
    float4 fog : COLOR1;
};

NeonColorVertex mainVertexColor(uint vertexId : SV_VertexID)
{
    NeonColorVertex output;
    output.position = Place(vertexId);
    output.texcoord = Texcoord(output.position);
    output.color = VertexColor;
    output.color.rgb *= 1.0f - Picture.w * (0.5f * output.position.x / output.position.w + 0.5f);
    output.fog = float4(0.0f, 0.0f, 0.0f, Picture.z);
    return output;
}

// Green, which no test's neon is.
float4 mainStandIn() : SV_Target0
{
    return float4(0.0f, 8.0f, 0.0f, 1.0f);
}

// The same with the inputs of the game's shaders, as another mod's versions of them have.
float4 mainForeign(NeonVertex input) : SV_Target0
{
    return mainStandIn();
}

float4 mainForeignVertexColor(NeonColorVertex input) : SV_Target0
{
    return mainStandIn();
}

// A second output, as for blending with two sources.
void mainForeignTwoTargets(NeonVertex input, out float4 color : SV_Target0, out float4 blocked : SV_Target1)
{
    color = mainStandIn();
    blocked = 0.0f;
}
