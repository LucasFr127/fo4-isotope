// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

// Stands in for the game's character light, whose strength is 1.5 + 96 times the light level at t8.

Texture2D<float4> LightLevel : register(t8);

float4 main(float4 position : SV_Position) : SV_Target0
{
    return LightLevel.Load(int3(0, 0, 0)).x * 96.0f + 1.5f;
}
