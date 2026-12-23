// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "SharedUiTransfer.hlsli"
#ifdef FO4HDR_FILM_GRAIN
#include "../fallout4/FilmGrain.hlsli"
#endif

Texture2D<float4> Scene : register(t0);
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

float4 main(float4 position : SV_Position) : SV_Target0
{
    const float4 scene = Scene.Load(int3(uint2(position.xy), 0));
    if (SeedMode == 1u)
        return float4(scene.rgb * pow(abs(SceneWhite / UiWhite), 1.0f / 2.2f), scene.a);
    float3 light = scene.rgb;
#ifdef FO4HDR_FILM_GRAIN
    light = Fo4HdrGrainLight(GrainSheet, light, GrainPeak, uint2(position.xy), GrainOffset, GrainScale);
#endif
    return float4(Fo4HdrSceneToSharedUi(light, SceneWhite, UiWhite), 1.0f);
}
