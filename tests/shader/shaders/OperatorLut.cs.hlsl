// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions
#include "../../../shaders/tonemap/OperatorLut.hlsli"

// Test only: exercise the production lookup without creative grading, UI
// normalization, FP16 input quantization, or final PQ hiding sampler errors.
Texture2D<float4> SceneInputs : register(t0);
Texture3D<float4> OperatorLut : register(t7);
SamplerState OperatorSampler : register(s7);
RWTexture2D<float4> OperatorOutputs : register(u0);

cbuffer TestBatchConstants : register(b0)
{
    uint BatchWidth;
    uint SampleCount;
    uint ProductionMode;
    float ShaperAngleGain;
    float ShaperBias;
    float DisplayPeakNits;
    float2 ShaperParameters;
    // GT7 (mode 3) and modes 6 to 11, sigmoid, flim, Kinematic, Dynamic, Cinematic DRT
    // and 3DCF, evaluate from these instead of a table.
    Fo4HdrSigmoidConstants Sigmoid;
    Fo4HdrFlimConstants Flim;
    Fo4HdrDcfConstants Dcf;
    Fo4HdrBasecurveConstants Basecurve;
    Fo4HdrGt7Constants Gt7;
}

[numthreads(64, 1, 1)]
void main(uint3 thread : SV_DispatchThreadID)
{
    const uint index = thread.x + thread.y * BatchWidth;
    if (thread.x >= BatchWidth || index >= SampleCount) return;
    const float4 input = SceneInputs.Load(int3(thread.xy, 0));
    OperatorOutputs[thread.xy] = float4(Fo4HdrApplyOperator(
        OperatorLut, OperatorSampler, input.rgb, ProductionMode,
        ShaperAngleGain, ShaperBias, DisplayPeakNits, ShaperParameters, Sigmoid, Flim, Basecurve,
        Dcf, Gt7), 1.0f);
}
