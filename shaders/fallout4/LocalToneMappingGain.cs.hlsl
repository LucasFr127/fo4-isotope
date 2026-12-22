// SPDX-License-Identifier: MIT
// Copyright (c) 2022-2026, NVIDIA CORPORATION. All rights reserved.
// Upstream: NVIDIAGameWorks/dxvk-remix@7a96c4d300859651656444a0f3d5650a7076a909/src/dxvk/shaders/rtx/pass/tonemap/tonemapping.slangh
// ACESFilmApproximation and local_tonemap/luminance.comp.slang's exposure, MIT.
// Modification: the fused display value goes back through the inverse of the same curve and
// exposure, so the gain is the scene-linear change in stops; the change mid grey would get is
// taken off, each side goes no further than its exposure reaches, a pull-down keeps a share that
// falls with the HDR display's headroom, and the gain is clamped. Like Remix, each frame's gain
// stands alone. See THIRD_PARTY_NOTICES.md for the MIT text.
#include "LocalToneMappingPass.hlsli"
#include "LocalToneMappingStatistics.hlsli"

Texture2D<float4> Fo4HdrFused : register(t0);
Texture2D<float4> Fo4HdrBaseLuminance : register(t1);
// The tone map's 1x1 measured luminance, from which the stage's mid grey comes.
Texture2D<float4> Fo4HdrMeasuredExposure : register(t2);
// The reach the guide pass's exposures used, which the measure pass moves only after this one.
Texture2D<float> Fo4HdrBrackets : register(t3);
RWTexture2D<float> Fo4HdrLogGain : register(u0);

// The stops the fusion moves a flat area at mid grey, which the anchored exposure always puts
// where Remix puts 0.18, when the exposures reach this far.
float MidGreyStops(float2 reach)
{
    const float grey = Fo4HdrLocalToneMappingProxyExposure * 0.18f;
    const float3 lumas = Fo4HdrLocalToneMappingExposures(grey, reach);
    const float3 weights = Fo4HdrLocalToneMappingWeights(lumas);
    const float fused = dot(lumas, weights) / (dot(weights, 1.0f) + 0.0001f);
    return log2(Fo4HdrLocalToneMappingInverseProxy(fused) / grey);
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
    uint width, height;
    Fo4HdrLogGain.GetDimensions(width, height);
    if (id.x >= width || id.y >= height)
        return;
    const float midGrey = Fo4HdrLocalToneMappingMidGrey(Fo4HdrLocalToneMappingMeasured(Fo4HdrMeasuredExposure));
    const float target = Fo4HdrLocalToneMappingInverseProxy(Fo4HdrFused.Load(int3(id.xy, 0)).x) /
        Fo4HdrLocalToneMappingAnchoredExposure(midGrey);
    const float base = Fo4HdrBaseLuminance.Load(int3(id.xy, 0)).x;
    const float stops = log2(max(target, Fo4HdrLocalToneMappingLogFloor)) -
        log2(max(base, Fo4HdrLocalToneMappingLogFloor));
    // With only one exposure open the fusion is lopsided and moves mid grey too, so mid grey's
    // move comes off. A lift loses what the shadow exposure alone gives mid grey: beside a lamp
    // the open highlight exposure cancels most of that at mid grey but hardly any of it in the
    // dark, so taking off only the rest would make the dark round the lamp glow.
    const float2 reach = Fo4HdrLocalToneMappingReach(Fo4HdrBrackets, id.xy);
    const float shift = clamp(stops, MidGreyStops(reach), MidGreyStops(float2(reach.x, 0.0f)));
    // What remains goes no further than that texel's exposures do: nothing darkens where the
    // highlight exposure is closed or brightens where the shadow one is. Past the proxy's white,
    // where every exposure reads 1 and the inverse stops at the curve's white whatever the
    // region's level, the bound alone sets the pull-down.
    const float bounded = clamp(stops - shift, -reach.y, reach.x);
    // A display with headroom shows highlights the fusion would pull down, so a pull-down
    // keeps only its weighted share there; a lift stays whole.
    const float share = bounded < 0.0f ? Fo4HdrLocalToneMappingHighlightWeight : 1.0f;
    Fo4HdrLogGain[id.xy] = Fo4HdrLocalToneMappingFinite(stops) ?
        clamp(share * bounded, -Fo4HdrLocalToneMappingMaxEv, Fo4HdrLocalToneMappingMaxEv) :
        0.0f;
}
