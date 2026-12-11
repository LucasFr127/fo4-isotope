// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "../../../shaders/output/DisplayMath.hlsli"

Texture2D<float4> LightValues : register(t0);
RWTexture2D<float4> DisplayCodes : register(u0);
cbuffer TransferCase : register(b0)
{
    uint2 CaseSize;
    float NitScale;
    uint RawCodes;
};

[numthreads(8, 8, 1)]
void main(uint3 pixel : SV_DispatchThreadID)
{
    if (any(pixel.xy >= CaseSize)) return;
    const float3 value = LightValues.Load(int3(pixel.xy, 0)).rgb;
    const float3 code = RawCodes == 1u ? value :
        Fo4HdrEncodeAbsoluteLight(Fo4HdrBoundLight(value * NitScale, 10000.0f));
    DisplayCodes[pixel.xy] = float4(saturate(code), 1.0f);
}
