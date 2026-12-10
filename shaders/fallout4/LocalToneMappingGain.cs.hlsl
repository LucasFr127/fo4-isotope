// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass/tonemap/tonemapping.slangh
// ACESFilmApproximation and local_tonemap/luminance.comp.slang's exposure, MIT.
// Modification: the fused display value goes back through the inverse of the same curve and
// exposure, so the gain is the scene-linear change in stops; a pull-down goes no further than
// Highlight Exposure, Strength scales the gain, a pull-down keeps a share that falls with the
// HDR display's headroom, and it is clamped. Like Remix, each frame's gain stands alone. See
// THIRD_PARTY_NOTICES.md for the MIT text.
#include "LocalToneMappingPass.hlsli"

Texture2D<float4> Fo4HdrFused : register(t0);
Texture2D<float4> Fo4HdrBaseLuminance : register(t1);
RWTexture2D<float> Fo4HdrLogGain : register(u0);

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    Fo4HdrLogGain.GetDimensions(width, height);
    if (id.x >= width || id.y >= height)
        return;
    const float target = Fo4HdrLocalToneMappingInverseProxy(Fo4HdrFused.Load(int3(id.xy, 0)).x) /
        Fo4HdrLocalToneMappingProxyExposure;
    const float base = Fo4HdrBaseLuminance.Load(int3(id.xy, 0)).x;
    const float stops = log2(max(target, Fo4HdrLocalToneMappingLogFloor)) -
        log2(max(base, Fo4HdrLocalToneMappingLogFloor));
    // Past the proxy's white every exposure reads 1 and the inverse stops at the curve's white
    // whatever the region's level, so the darkest exposure's bound on a pull-down is kept here.
    const float bounded = max(stops, -Fo4HdrLocalToneMappingHighlightExposureEv);
    // A display with headroom shows highlights the fusion would pull down, so a pull-down
    // keeps only its weighted share there; a lift stays whole.
    const float strength = bounded < 0.0f ?
        Fo4HdrLocalToneMappingStrength * Fo4HdrLocalToneMappingHighlightWeight : Fo4HdrLocalToneMappingStrength;
    Fo4HdrLogGain[id.xy] = Fo4HdrLocalToneMappingFinite(stops) ?
        clamp(strength * bounded, -Fo4HdrLocalToneMappingMaxEv, Fo4HdrLocalToneMappingMaxEv) :
        0.0f;
}
