// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "CreativeGradeLut.ps.hlsl"

// The LUT pass on the scene's own texture, for a frame whose copy before that pass is left out. Each texel
// reads only itself. The game's looks, their weights and the operator table keep the pixel program's slots.
RWTexture2D<float4> SceneInPlace : register(u0);

cbuffer InPlaceConstants : register(b0)
{
    // The drawn pixels, from the top left corner.
    uint2 Region;
    uint2 InPlaceUnused;
};

[numthreads(8, 8, 1)]
void mainInPlace(uint3 id : SV_DispatchThreadID)
{
    if (any(id.xy >= Region))
        return;
    float4 output = Fo4HdrGradeAndMapScene(SceneInPlace[id.xy]);
    output.rgb = Fo4HdrDitherStore(output.rgb, id.xy + 0.5f, Fo4HdrDitherTarget);
    SceneInPlace[id.xy] = output;
}
