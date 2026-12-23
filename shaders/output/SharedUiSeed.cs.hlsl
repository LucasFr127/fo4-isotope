// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SharedUiTransfer.hlsli"
#ifdef FO4HDR_FILM_GRAIN
#include "../fallout4/FilmGrain.hlsli"
#endif

// Seeds a scene that already occupies the shared UI image in place. Each
// texel reads only itself, so no source copy is needed. The transform must
// stay texel-identical to SharedUiSeed.ps.hlsl, the copy fallback.
RWTexture2D<float4> Composition : register(u0);
#ifdef FO4HDR_FILM_GRAIN
Texture2D<float4> GrainSheet : register(t1);
#endif

cbuffer SharedUiSeedConstants : register(b0)
{
    float SceneWhite;
    float UiWhite;
    uint SeedMode;
    uint Reserved;
#ifdef FO4HDR_FILM_GRAIN
    uint2 GrainOffset;
    float GrainScale;
    // The display peak over SceneWhite.
    float GrainPeak;
#endif
};

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    Composition.GetDimensions(width, height);
    if (id.x >= width || id.y >= height) return;
    const float4 scene = Composition[id.xy];
    if (SeedMode == 1u)
    {
        Composition[id.xy] = float4(scene.rgb * pow(abs(SceneWhite / UiWhite), 1.0f / 2.2f), scene.a);
        return;
    }
    float3 light = scene.rgb;
#ifdef FO4HDR_FILM_GRAIN
    light = Fo4HdrGrainLight(GrainSheet, light, GrainPeak, id.xy, GrainOffset, GrainScale);
#endif
    Composition[id.xy] = float4(Fo4HdrSceneToSharedUi(light, SceneWhite, UiWhite), 1.0f);
}
