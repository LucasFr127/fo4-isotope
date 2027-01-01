// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "ShippingPixelShaderTests.hpp"
#include "FO4Isotope/ShippingShaders.generated.hpp"
#include "d3d11/GpuHarness.hpp"
#include "reference/ImageControlChain.hpp"
#include "reference/ImageControlReference.hpp"
#include "reference/NativeGradeReference.hpp"
#include "reference/OperatorLutTestSupport.hpp"
#include "reference/ShaderReference.hpp"
#include "reference/ToneCurveReference.hpp"
#include "ToneCurveLanes.hpp"
#include "FO4Isotope/tonemap/Basecurve.hpp"
#include "FO4Isotope/tonemap/Dcf.hpp"
#include "FO4Isotope/tonemap/Gt7.hpp"
#include "FO4Isotope/tonemap/OperatorLut.hpp"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <iostream>
#include <limits>
#include <string>
#include <string_view>
#include <tuple>

namespace fo4hdr::tests::gpu {
namespace {

constexpr NativeGradeRgb kFilterLuma{0.212500006, 0.715399981, 0.0720999986};
constexpr float kMeasuredExposure = 0.5F;
// Every value is exact in FP16, so the oracle sees the stored inputs.
constexpr std::array<Float4, kWidth> kSdrScene{{
    {0.0F, 0.0F, 0.0F, 1.0F},
    {0.1875F, 0.1875F, 0.1875F, 1.0F},
    {0.5F, 0.5F, 0.5F, 0.5F},
    {1.0F, 1.0F, 1.0F, 1.0F},
    {2.5F, 2.5F, 2.5F, 1.0F},
    {6.0F, 6.0F, 6.0F, 1.0F},
    {3.0F, 0.75F, 0.25F, 1.0F},
    {0.25F, 1.5F, 0.0625F, 0.25F},
}};
constexpr Float4 kSdrBloom{0.0625F, 0.125F, 0.25F, 1.0F};
// Scenes with a channel that is not finite, and what the image controls must take it for: zero
// after the bloom, or FP16's largest value.
constexpr float kNan = std::numeric_limits<float>::quiet_NaN();
constexpr float kInfinity = std::numeric_limits<float>::infinity();
constexpr std::array<Float4, kWidth> kBrokenScene{{
    {kNan, 1.0F, 0.5F, 1.0F},
    {1.0F, kNan, 0.5F, 1.0F},
    {1.0F, 0.5F, kNan, 1.0F},
    {-kInfinity, 1.0F, 0.5F, 1.0F},
    {kInfinity, 1.0F, 0.5F, 1.0F},
    {1.0F, kInfinity, 0.5F, 1.0F},
    {1.0F, 0.5F, kInfinity, 1.0F},
    {kNan, kNan, kNan, 1.0F},
}};
constexpr std::array<Float4, kWidth> kContainedScene{{
    {-kSdrBloom.red, 1.0F, 0.5F, 1.0F},
    {1.0F, -kSdrBloom.green, 0.5F, 1.0F},
    {1.0F, 0.5F, -kSdrBloom.blue, 1.0F},
    {-kSdrBloom.red, 1.0F, 0.5F, 1.0F},
    {65504.0F, 1.0F, 0.5F, 1.0F},
    {1.0F, 65504.0F, 0.5F, 1.0F},
    {1.0F, 0.5F, 65504.0F, 1.0F},
    {-kSdrBloom.red, -kSdrBloom.green, -kSdrBloom.blue, 1.0F},
}};

// Values exercise every vanilla filter term: saturation, tint, brightness,
// contrast around the measured exposure, and the B variants' color lerp.
ImageSpaceConstantsWithFinalAffine SdrImageSpace(float toeNumerator)
{
    ImageSpaceConstantsWithFinalAffine constants{};
    constants.values[1] = {4.0F, 0.25F, 0.5F, toeNumerator};
    constants.values[2] = {1.2F, 0.0F, 0.9F, 1.1F};
    constants.values[3] = {1.0F, 0.9F, 0.8F, 0.1F};
    constants.values[4] = {1.0F, 1.0F, 1.0F, 1.0F};
    constants.values[5] = {0.2F, 0.3F, 0.4F, 0.1F};
    return constants;
}

// Oracle for the pinned RenoDX vanilla tone map after exposure: the
// Uncharted 2 curve with the live toe numerator, then the ImageSpace filter.
NativeGradeRgb VanillaToneCurve(const NativeGradeRgb& exposed,
    const ImageSpaceConstantsWithFinalAffine& cb2)
{
    const double toe = cb2.values[1].alpha;
    const double white = (toe * 0.2 + 19.3759995) * 0.0408563502 - toe * 3.333333;
    NativeGradeRgb curved{};
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const double x = exposed[channel];
        curved[channel] = ((2.0 * x * (0.3 * x + 0.05) + 0.2 * toe) /
            (2.0 * x * (0.3 * x + 0.5) + 0.06) - toe * 3.333333) / white;
    }
    return curved;
}

NativeGradeRgb VanillaFilter(const NativeGradeRgb& curved, const ImageSpaceConstantsWithFinalAffine& cb2)
{
    const auto& values = cb2.values;
    const double luminance = curved[0] * kFilterLuma[0] + curved[1] * kFilterLuma[1] +
        curved[2] * kFilterLuma[2];
    const std::array<double, 3> tint{values[3].red, values[3].green, values[3].blue};
    NativeGradeRgb result{};
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        double value = values[2].red * (curved[channel] - luminance) + luminance;
        value += values[3].alpha * (luminance * tint[channel] - value);
        result[channel] = values[2].blue * (values[2].alpha * value - kMeasuredExposure) + kMeasuredExposure;
    }
    return result;
}

// The B variants' color lerp, the game's fade.
NativeGradeRgb VanillaFade(const NativeGradeRgb& color, const ImageSpaceConstantsWithFinalAffine& cb2)
{
    const auto& [red, green, blue, amount] = cb2.values[5];
    return {std::lerp(color[0], red, amount), std::lerp(color[1], green, amount), std::lerp(color[2], blue, amount)};
}

std::array<Float4, kWidth> ReadPixels(Device& device, Texture& output)
{
    device.context->CopyResource(output.staging.Get(), output.texture.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    CheckHresult(device.context->Map(output.staging.Get(), 0, D3D11_MAP_READ, 0, &mapped),
        "Map SDR pixel-shader output");
    std::array<Float4, kWidth> pixels{};
    const auto* values = static_cast<const Float4*>(mapped.pData);
    std::copy(values, values + kWidth, pixels.begin());
    device.context->Unmap(output.staging.Get(), 0);
    return pixels;
}

struct PixelCheck
{
    std::string_view label;
    std::size_t sample;
    double tolerance{1.0e-4};
};

void CheckPixel(const Float4& actual, const NativeGradeRgb& expected, const PixelCheck& check)
{
    const auto& [label, sample, tolerance] = check;
    const std::array<double, 3> values{actual.red, actual.green, actual.blue};
    for (std::size_t channel = 0; channel < 3; ++channel)
    {
        const bool acceptable = std::isfinite(values[channel]) &&
            std::abs(values[channel] - expected[channel]) <= tolerance;
        if (!acceptable)
            std::cerr << label << ": sample=" << sample << " channel=" << channel
                      << " actual=" << values[channel] << " expected=" << expected[channel] << '\n';
        FO4HDR_WARP_CHECK(acceptable);
    }
}

[[nodiscard]] Texture CreatePixelTexture(Device& device, const std::array<Float4, kWidth>& pixels)
{
    const auto fp16 = MakeFp16Pixels(pixels);
    D3D11_SUBRESOURCE_DATA data{fp16.data(), static_cast<UINT>(sizeof(fp16)), 0};
    return CreateTexture(*device.device.Get(), DXGI_FORMAT_R16G16B16A16_FLOAT,
        D3D11_BIND_SHADER_RESOURCE, &data);
}

struct SdrToneMapFixture
{
    Device& device;
    ID3D11VertexShader* vertexShader;
    ID3D11SamplerState* sampler;
    Texture scene;
    Texture bloom;
    Texture exposure;
    Texture depth;
    Texture bypassDepth;
    Texture output;
    std::array<ComPtr<ID3D11PixelShader>, 4> shaders;
    ComPtr<ID3D11SamplerState> lutSampler;

    // An operator case binds its SDR table at t7/s7.
    struct Case
    {
        std::string_view label;
        ToneMapConstants settings;
        float toeNumerator;
        bool bypass;
        const fo4hdr::OperatorLutData* lut{};
        ID3D11ShaderResourceView* lutView{};
        // Per Hue as the settings' lanes carry it, for the expected value.
        const fo4hdr::PerHuePrepared* perHue{};
        // A chain of image controls the settings' lanes carry, in place of the
        // slope, Shadows, Contrast and Blacks model.
        const ImageControlChain* chain{};
        // Sigmoid, flim, the base curve workflows, 3DCF and GT7, which run per pixel from
        // the settings' lanes instead of a table.
        const fo4hdr::SigmoidTransform* sigmoid{};
        const fo4hdr::FlimTransform* flim{};
        const fo4hdr::BasecurveTransform* basecurve{};
        fo4hdr::ProductionToneMapperAlgorithm basecurveAlgorithm{};
        const fo4hdr::DcfTransform* dcf{};
        const fo4hdr::Gt7Transform* gt7{};
        // The scene the expected value starts from.
        const std::array<Float4, kWidth>* scene{&kSdrScene};
        // The Tone Curve as the settings' lanes carry it.
        const fo4hdr::ToneCurveSettings* toneCurve{};
        // The game's contrast around the measured exposure.
        float gameContrast{0.9F};
    };

    // GPU filtering of the coefficient table adds subtexel interpolation error, and the base
    // curve workflows' JzAzBz stage and GT7's ICtCp float rounding, as Saturation does beside a
    // broken scene's channel at FP16's largest value.
    [[nodiscard]] static double Tolerance(const Case& test) noexcept
    {
        if (test.gt7 != nullptr || test.scene != &kSdrScene) return 1.0e-3;
        return test.lut != nullptr || test.basecurve != nullptr ? 1.0e-3 : 1.0e-4;
    }

    void Run(const Case& test)
    {
        constexpr std::array names{"ToneMapASdr", "ToneMapBSdr", "ToneMapNewASdr", "ToneMapNewBSdr"};
        auto cb2 = SdrImageSpace(test.toeNumerator);
        cb2.values[2].blue = test.gameContrast;
        const auto imageSpace = CreateConstantBuffer(*device.device.Get(), cb2);
        const auto settings = CreateConstantBuffer(*device.device.Get(), test.settings);
        auto* depthView = test.bypass ? bypassDepth.srv.Get() : depth.srv.Get();
        const double tolerance = Tolerance(test);
        for (std::size_t variant = 0; variant < shaders.size(); ++variant)
        {
            const bool newVariant = variant >= 2;
            const bool finalAffine = (variant & 1U) != 0U;
            std::array<ID3D11ShaderResourceView*, 8> resources{
                newVariant ? scene.srv.Get() : bloom.srv.Get(),
                newVariant ? bloom.srv.Get() : scene.srv.Get(),
                exposure.srv.Get(), depthView, nullptr, nullptr, nullptr, test.lutView};
            std::array<ID3D11SamplerState*, 8> samplers{sampler, sampler, sampler, sampler,
                nullptr, nullptr, nullptr, lutSampler.Get()};
            ID3D11RenderTargetView* targets[]{output.rtv.Get()};
            DrawFullscreen(*device.context.Get(), {vertexShader, shaders[variant].Get(),
                imageSpace.Get(), settings.Get(), resources.data(), 8U,
                samplers.data(), 8U, targets, 1});
            const auto pixels = ReadPixels(device, output);
            const auto label = std::string(names[variant]) + " " + std::string(test.label);
            for (std::size_t sample = 0; sample < kWidth; ++sample)
                CheckPixel(pixels[sample], Expected(test, cb2, finalAffine, (*test.scene)[sample]),
                    {label, sample, tolerance});
        }
    }

    [[nodiscard]] static NativeGradeRgb Expected(const Case& test,
        const ImageSpaceConstantsWithFinalAffine& cb2, bool finalAffine, const Float4& scene)
    {
        if (test.bypass) return {scene.red, scene.green, scene.blue};
        const double exposure = std::clamp(0.5 / (0.001 + kMeasuredExposure), 0.25, 4.0);
        const double gain = exposure * test.settings.sceneExposureMultiplier;
        const double bloomScale = test.settings.bloomStrength;
        NativeGradeRgb exposed{(scene.red + kSdrBloom.red * bloomScale) * gain,
            (scene.green + kSdrBloom.green * bloomScale) * gain,
            (scene.blue + kSdrBloom.blue * bloomScale) * gain};
        exposed = Controlled(test, exposed);
        if (test.perHue != nullptr)
        {
            const auto hues = fo4hdr::ApplyPerHue({exposed[0], exposed[1], exposed[2]}, *test.perHue);
            exposed = {hues.red, hues.green, hues.blue};
        }
        const auto filtered = Curved(test, VanillaFilter(Mapped(test, cb2, exposed), cb2));
        return finalAffine ? VanillaFade(filtered, cb2) : filtered;
    }

    // A curve starts at black, also for what the filter takes below it and for what is no number.
    [[nodiscard]] static NativeGradeRgb Curved(const Case& test, NativeGradeRgb filtered)
    {
        if (test.toneCurve == nullptr || !ToneCurveActive(*test.toneCurve)) return filtered;
        for (auto& channel : filtered) channel = std::max(0.0, channel);
        return CurvedColor(filtered, *test.toneCurve, {});
    }

    // The curve's or operator's output, before the filter.
    [[nodiscard]] static NativeGradeRgb Mapped(const Case& test,
        const ImageSpaceConstantsWithFinalAffine& cb2, const NativeGradeRgb& exposed)
    {
        if (test.sigmoid != nullptr) return SdrSigmoid(*test.sigmoid, exposed);
        if (test.flim != nullptr) return SdrFlim(*test.flim, exposed);
        if (test.basecurve != nullptr) return SdrBasecurve(test, exposed);
        if (test.dcf != nullptr) return SdrDcf(*test.dcf, exposed);
        if (test.gt7 != nullptr) return SdrGt7(*test.gt7, exposed);
        if (test.lut == nullptr) return VanillaToneCurve(exposed, cb2);
        // The operator takes the exposed value without the curve's exposure bias.
        const auto mapped = fo4hdr::test::SampleOperatorLut(*test.lut,
            {exposed[0], exposed[1], exposed[2]});
        return {mapped.red, mapped.green, mapped.blue};
    }

    // Sigmoid's SDR output: BT.709 at its 203-nit white, clamped as the shader does.
    [[nodiscard]] static NativeGradeRgb SdrSigmoid(const fo4hdr::SigmoidTransform& sigmoid,
        const NativeGradeRgb& exposed)
    {
        const auto bt709 = fo4hdr::ConvertBt2020ToBt709(
            fo4hdr::EvaluateSigmoidNits(sigmoid, {exposed[0], exposed[1], exposed[2]}));
        const auto white = [](double value) { return std::clamp(value / fo4hdr::kSigmoidSdrPeakNits, 0.0, 1.0); };
        return {white(bt709.red), white(bt709.green), white(bt709.blue)};
    }

    // flim's SDR picture, BT.709 with white at 1.
    [[nodiscard]] static NativeGradeRgb SdrFlim(const fo4hdr::FlimTransform& flim, const NativeGradeRgb& exposed)
    {
        const auto bt709 =
            fo4hdr::ConvertBt2020ToBt709(fo4hdr::EvaluateFlimNits(flim, {exposed[0], exposed[1], exposed[2]}));
        const auto white = [](double value) { return std::clamp(value / fo4hdr::kSceneReferenceWhiteNits, 0.0, 1.0); };
        return {white(bt709.red), white(bt709.green), white(bt709.blue)};
    }

    // A base curve workflow's SDR picture, BT.709 with white at 1, fitted as the shader
    // fits it.
    [[nodiscard]] static NativeGradeRgb SdrBasecurve(const Case& test, const NativeGradeRgb& exposed)
    {
        const auto bt709 = fo4hdr::ConvertBt2020ToBt709(
            fo4hdr::EvaluateBasecurveNits(*test.basecurve, {exposed[0], exposed[1], exposed[2]}));
        // Without Preserve Color, off by default, Kinematic and Dynamic end as Cinematic DRT does.
        const auto containment = fo4hdr::kDefaultSdrToneMapperParameters.baseCurve.preserveColor ?
            test.basecurveAlgorithm : fo4hdr::ProductionToneMapperAlgorithm::cinematicDrt;
        const auto contained = fo4hdr::ContainSdrOperatorOutput(
            containment, {bt709.red / 100.0, bt709.green / 100.0, bt709.blue / 100.0});
        return {contained.red, contained.green, contained.blue};
    }

    // GT7's SDR picture at its paper white, fitted into BT.709 as the shader fits it.
    [[nodiscard]] static NativeGradeRgb SdrGt7(
        const fo4hdr::Gt7Transform& gt7, const NativeGradeRgb& exposed)
    {
        const auto bt709 = fo4hdr::ConvertBt2020ToBt709(
            fo4hdr::EvaluateGt7Nits(gt7, {exposed[0], exposed[1], exposed[2]}));
        constexpr double white = fo4hdr::kGt7SdrPaperWhiteNits;
        const auto contained = fo4hdr::ContainSdrOperatorOutput(
            fo4hdr::ProductionToneMapperAlgorithm::gt7,
            {bt709.red / white, bt709.green / white, bt709.blue / white});
        return {contained.red, contained.green, contained.blue};
    }

    // 3DCF's SDR picture, BT.709 with white at 1, clamped as the shader does.
    [[nodiscard]] static NativeGradeRgb SdrDcf(const fo4hdr::DcfTransform& dcf, const NativeGradeRgb& exposed)
    {
        const auto bt709 =
            fo4hdr::ConvertBt2020ToBt709(fo4hdr::EvaluateDcfNits(dcf, {exposed[0], exposed[1], exposed[2]}));
        const auto white = [](double value) { return std::clamp(value / 100.0, 0.0, 1.0); };
        return {white(bt709.red), white(bt709.green), white(bt709.blue)};
    }

    // The image controls before Per Hue. Color Balance's slope comes first, as in the
    // HDR pass; a chain runs every step it carries in that pass's order.
    [[nodiscard]] static NativeGradeRgb Controlled(const Case& test, const NativeGradeRgb& exposed)
    {
        if (test.chain != nullptr) return ApplyImageControlChain(exposed, *test.chain);
        const auto& slope = test.settings.colorBalanceSlope;
        const NativeGradeRgb balanced{exposed[0] * slope.red, exposed[1] * slope.green,
            exposed[2] * slope.blue};
        return ApplyImageControlsOracle(balanced, test.settings.shadowsEv,
            test.settings.contrastSlope, test.settings.blacksStrength);
    }
};

[[nodiscard]] ToneMapConstants NeutralSdrConstants() noexcept
{
    return {0U, 1000.0F, kReferenceWhiteNits, kReferenceWhiteNits,
        1.0F, kReferenceWhiteNits, 0.0F, 0.0F};
}

// b13 selects the table's operator (ACES2 1, AgX 2, OpenDRT 4, spektrafilm 5). The harness derives
// the shaper lanes from the peak lane, which carries the SDR white here.
[[nodiscard]] ToneMapConstants OperatorSdrConstants(const fo4hdr::OperatorLutData& lut) noexcept
{
    using Algorithm = fo4hdr::ProductionToneMapperAlgorithm;
    auto constants = NeutralSdrConstants();
    switch (lut.algorithm)
    {
    case Algorithm::aces2: constants.productionMode = 1U; break;
    case Algorithm::agX: constants.productionMode = 2U; break;
    case Algorithm::openDrt: constants.productionMode = 4U; break;
    case Algorithm::spektrafilm: constants.productionMode = 5U; break;
    default: break;
    }
    constants.displayPeakNits = static_cast<float>(lut.displayPeakNits);
    return constants;
}

// Kinematic, Dynamic, Cinematic DRT (modes 8-10), 3DCF (mode 11) and GT7 (mode 3), whose SDR
// lanes the harness fits while the peak lane carries a white at most 203 nits.
void VerifySdrLibreDtLabPixels(SdrToneMapFixture& fixture, ToneMapConstants constants)
{
    using Algorithm = fo4hdr::ProductionToneMapperAlgorithm;
    constants.displayPeakNits = 100.0F;
    for (const auto [algorithm, mode, label] : {std::tuple{Algorithm::kinematic, 8U, "Kinematic operator"},
             std::tuple{Algorithm::dynamic, 9U, "Dynamic operator"},
             std::tuple{Algorithm::cinematicDrt, 10U, "Cinematic DRT operator"}})
    {
        const auto basecurve = fo4hdr::CreateSdrBasecurveTransform(algorithm);
        FO4HDR_WARP_CHECK(basecurve != nullptr);
        if (basecurve == nullptr) continue;
        constants.productionMode = mode;
        fixture.Run({.label = label, .settings = constants, .toeNumerator = 0.02F, .bypass = false,
            .basecurve = basecurve.get(), .basecurveAlgorithm = algorithm});
    }
    const auto dcf = fo4hdr::CreateSdrDcfTransform();
    FO4HDR_WARP_CHECK(dcf != nullptr);
    if (dcf == nullptr) return;
    constants.productionMode = 11U;
    fixture.Run({.label = "3DCF operator", .settings = constants, .toeNumerator = 0.02F, .bypass = false,
        .dcf = dcf.get()});
    fixture.Run({.label = "operator bypass", .settings = constants, .toeNumerator = 0.02F, .bypass = true,
        .dcf = dcf.get()});
    const auto gt7 = fo4hdr::CreateSdrGt7Transform();
    FO4HDR_WARP_CHECK(gt7 != nullptr);
    if (gt7 == nullptr) return;
    constants.productionMode = 3U;
    fixture.Run({.label = "GT7 operator", .settings = constants, .toeNumerator = 0.02F,
        .bypass = false, .gt7 = gt7.get()});
}

// Modes 1-5 replace the curve with the operator's SDR table and modes 6-11 with the
// per-pixel operators; the filter still follows, and the depth-mask bypass still skips
// both.
void VerifySdrOperatorPixels(SdrToneMapFixture& fixture, ID3D11Device& d3d)
{
    using Algorithm = fo4hdr::ProductionToneMapperAlgorithm;
    for (const auto [algorithm, label] : {std::pair{Algorithm::aces2, "ACES2 operator"},
             std::pair{Algorithm::agX, "AgX operator"},
             std::pair{Algorithm::openDrt, "OpenDRT operator"},
             std::pair{Algorithm::spektrafilm, "spektrafilm operator"}})
    {
        const auto lut = fo4hdr::BuildSdrOperatorLut(algorithm);
        FO4HDR_WARP_CHECK(lut.IsValid());
        if (!lut.IsValid()) continue;
        const auto table = CreateOperatorLut(d3d, lut);
        const auto constants = OperatorSdrConstants(lut);
        fixture.Run({label, constants, 0.02F, false, &lut, table.srv.Get()});
        fixture.Run({"operator bypass", constants, 0.02F, true, &lut, table.srv.Get()});
    }
    // The harness fits sigmoid's SDR lanes while the peak lane carries its white.
    const auto sigmoid = fo4hdr::CreateSdrSigmoidTransform();
    FO4HDR_WARP_CHECK(sigmoid != nullptr);
    if (sigmoid == nullptr) return;
    auto constants = NeutralSdrConstants();
    constants.productionMode = 6U;
    constants.displayPeakNits = static_cast<float>(fo4hdr::kSigmoidSdrPeakNits);
    fixture.Run({"Sigmoid operator", constants, 0.02F, false, nullptr, nullptr, nullptr, nullptr, sigmoid.get()});
    fixture.Run({"operator bypass", constants, 0.02F, true, nullptr, nullptr, nullptr, nullptr, sigmoid.get()});
    // And flim's.
    const auto flim = fo4hdr::CreateSdrFlimTransform();
    FO4HDR_WARP_CHECK(flim != nullptr);
    if (flim == nullptr) return;
    constants.productionMode = 7U;
    fixture.Run({"flim operator", constants, 0.02F, false, nullptr, nullptr, nullptr, nullptr, nullptr, flim.get()});
    fixture.Run({"operator bypass", constants, 0.02F, true, nullptr, nullptr, nullptr, nullptr, nullptr, flim.get()});
    VerifySdrLibreDtLabPixels(fixture, constants);
}

// The Tone Curve shapes the finished picture, after the game's filter and before its fade, with the game's own curve
// and with an operator. Its lanes for a picture without one, and Curve Saturation alone, change nothing. A contrast of
// the game's that takes dark tones below black leaves no color there brighter than the curve makes black.
void VerifySdrToneCurve(SdrToneMapFixture& fixture)
{
    const auto contrast = CurveOf({{0.0, 0.0}, {25.0, 18.0}, {75.0, 80.0}, {100.0, 96.0}});
    const auto lifted = CurveOf({{0.0, 12.0}, {60.0, 60.0}, {100.0, 90.0}});
    const std::array<fo4hdr::ToneCurveSettings, 4> cases{{{.saturationPercent = 0.0}, {.curves = {contrast}},
        {.curves = {lifted}, .saturationPercent = 0.0},
        {.curves = {contrast, lifted, contrast, lifted}, .saturationPercent = 50.0}}};
    const auto flim = fo4hdr::CreateSdrFlimTransform();
    FO4HDR_WARP_CHECK(flim != nullptr);
    if (flim == nullptr) return;
    for (const auto& toneCurve : cases)
    {
        auto constants = NeutralSdrConstants();
        constants.toneCurve = fo4hdr::ComputeSdrToneCurveShaderConstants(toneCurve);
        fixture.Run({.label = "tone curve", .settings = constants, .toeNumerator = 0.02F, .bypass = false,
            .toneCurve = &toneCurve});
        fixture.Run({.label = "tone curve bypass", .settings = constants, .toeNumerator = 0.02F, .bypass = true,
            .toneCurve = &toneCurve});
        fixture.Run({.label = "tone curve below black", .settings = constants, .toeNumerator = 0.02F, .bypass = false,
            .toneCurve = &toneCurve, .gameContrast = 1.75F});
        constants.productionMode = 7U;
        constants.displayPeakNits = kReferenceWhiteNits;
        fixture.Run({.label = "tone curve after flim", .settings = constants, .toeNumerator = 0.02F, .bypass = false,
            .flim = flim.get(), .toneCurve = &toneCurve});
    }
}

void VerifySdrToneMapPixelShaders(Device& device, ID3D11VertexShader* vertexShader,
    ID3D11SamplerState* sampler)
{
    auto& d3d = *device.device.Get();
    SdrToneMapFixture fixture{device, vertexShader, sampler,
        CreatePixelTexture(device, kSdrScene),
        CreatePixelTexture(device, UniformPixels(kSdrBloom)),
        CreatePixelTexture(device, UniformPixels({kMeasuredExposure, 0.0F, 0.0F, 1.0F})),
        CreatePixelTexture(device, UniformPixels({})),
        // Fallout 4's raw alpha tag 4/255 bypasses exposure, bloom, curve and filter.
        CreatePixelTexture(device, UniformPixels({0.0F, 0.0F, 0.0F, 4.0F / 255.0F})),
        CreateTexture(d3d, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET),
        {CreatePixelShader(d3d, fo4hdr::generated::kToneMapASdr),
            CreatePixelShader(d3d, fo4hdr::generated::kToneMapBSdr),
            CreatePixelShader(d3d, fo4hdr::generated::kToneMapNewASdr),
            CreatePixelShader(d3d, fo4hdr::generated::kToneMapNewBSdr)},
        CreateClampLinearSampler(d3d)};

    // Neutral controls reproduce the vanilla curve and filter for both toe values.
    fixture.Run({"neutral", NeutralSdrConstants(), 0.02F, false});
    fixture.Run({"neutral toe", NeutralSdrConstants(), 0.035F, false});
    fixture.Run({"bypass", NeutralSdrConstants(), 0.02F, true});
    // Exposure and Bloom Strength act on the scene before the curve.
    auto exposed = NeutralSdrConstants();
    exposed.sceneExposureMultiplier = 2.0F;
    exposed.bloomStrength = 0.5F;
    fixture.Run({"exposure and bloom", exposed, 0.02F, false});
    // Image controls act in scene-linear light, also before the curve.
    auto controlled = NeutralSdrConstants();
    controlled.shadowsEv = 0.5F;
    controlled.contrastSlope = 1.25F;
    fixture.Run({"image controls", controlled, 0.02F, false});
    // So do Color Balance and Per Hue, with its Hue Range and masks, from b13's later lanes.
    auto balanced = NeutralSdrConstants();
    balanced.colorBalanceSlope = {1.25F, 1.0F, 0.8F, 0.0F};
    fixture.Run({"color balance", balanced, 0.02F, false});
    fo4hdr::PerHueSettings perHueSettings{};
    perHueSettings.enabled = true;
    perHueSettings.hueRangePercent = 20.0;
    perHueSettings.saturationMask = 40.0;
    perHueSettings.valueMask = -30.0;
    perHueSettings.regions[0] = {8.0, 130.0, 30.0};
    perHueSettings.regions[3] = {-6.0, 80.0, -20.0};
    perHueSettings.regions[5] = {5.0, 120.0, 15.0};
    fo4hdr::PerHuePrepared perHue{};
    FO4HDR_WARP_CHECK(fo4hdr::PreparePerHue(perHueSettings, perHue));
    auto hues = NeutralSdrConstants();
    SetPerHueLanes(hues, perHue);
    fixture.Run({"per hue", hues, 0.02F, false, nullptr, nullptr, &perHue});
    // The controls together keep the HDR pass's order before the curve.
    const auto chain = CombinedImageControlChain();
    auto combined = NeutralSdrConstants();
    SetImageControlLanes(combined, chain);
    fixture.Run({"combined controls", combined, 0.02F, false, nullptr, nullptr, nullptr, &chain});
    VerifySdrOperatorPixels(fixture, d3d);
    VerifySdrToneCurve(fixture);
    // Each image control contains a channel of the raw scene that is not finite, White Balance
    // before it mixes that channel into the other two.
    fixture.scene = CreatePixelTexture(device, kBrokenScene);
    const auto brokenChannels = [&](std::string_view label, const ImageControlChain& control) {
        auto constants = NeutralSdrConstants();
        // Undoes the exposure, which would move FP16's largest value.
        constants.sceneExposureMultiplier = 1.002F;
        SetImageControlLanes(constants, control);
        fixture.Run({.label = label, .settings = constants, .toeNumerator = 0.02F, .bypass = false,
            .chain = &control, .scene = &kContainedScene});
    };
    brokenChannels("broken channels, white balance", {.colorAdaptation = chain.colorAdaptation});
    brokenChannels("broken channels, color balance", {.slope = chain.slope});
    brokenChannels("broken channels, contrast", {.contrastSlope = chain.contrastSlope});
    brokenChannels("broken channels, saturation", {.saturation = chain.saturation});
    brokenChannels("broken channels, density", {.densityExponent = chain.densityExponent});
    brokenChannels("broken channels, split tone", {.splitToneShadowGain = chain.splitToneShadowGain});
    const fo4hdr::ToneCurveSettings lifted{.curves = {CurveOf({{0.0, 12.0}, {100.0, 90.0}})}};
    auto curved = NeutralSdrConstants();
    curved.toneCurve = fo4hdr::ComputeSdrToneCurveShaderConstants(lifted);
    fixture.Run({.label = "broken channels, tone curve", .settings = curved, .toeNumerator = 0.02F, .bypass = false,
        .scene = &kBrokenScene, .toneCurve = &lifted});
}

[[nodiscard]] Texture3D CreateUniformLut(ID3D11Device& device, Float4 code)
{
    constexpr UINT size = 16;
    std::array<Float4, size * size * size> texels{};
    texels.fill(code);
    D3D11_TEXTURE3D_DESC description{};
    description.Width = size;
    description.Height = size;
    description.Depth = size;
    description.MipLevels = 1;
    description.Format = DXGI_FORMAT_R32G32B32A32_FLOAT;
    description.Usage = D3D11_USAGE_IMMUTABLE;
    description.BindFlags = D3D11_BIND_SHADER_RESOURCE;
    D3D11_SUBRESOURCE_DATA data{texels.data(), static_cast<UINT>(size * sizeof(Float4)),
        static_cast<UINT>(size * size * sizeof(Float4))};
    Texture3D result;
    CheckHresult(device.CreateTexture3D(&description, &data, &result.texture),
        "ID3D11Device::CreateTexture3D(uniform LUT)");
    CheckHresult(device.CreateShaderResourceView(result.texture.Get(), nullptr, &result.srv),
        "ID3D11Device::CreateShaderResourceView(uniform LUT)");
    return result;
}

[[nodiscard]] NativeGradeRgb EncodeGamma22(const NativeGradeRgb& light)
{
    return {std::pow(light[0], 1.0 / 2.2), std::pow(light[1], 1.0 / 2.2),
        std::pow(light[2], 1.0 / 2.2)};
}

constexpr std::array<Float4, kWidth> kSdrLutDisplayPixels{{
    {0.0F, 0.0F, 0.0F, 1.0F},
    {0.0625F, 0.0625F, 0.0625F, 1.0F},
    {0.25F, 0.25F, 0.25F, 0.5F},
    {0.5F, 0.5F, 0.5F, 1.0F},
    {0.75F, 0.75F, 0.75F, 1.0F},
    {1.0F, 1.0F, 1.0F, 1.0F},
    {1.5F, 1.5F, 1.5F, 1.0F},
    {0.75F, 0.25F, 0.0625F, 0.25F},
}};

[[nodiscard]] NativeGradeRgb SdrLutDisplay(const Float4& input)
{
    return {std::min(input.red, 1.0F), std::min(input.green, 1.0F), std::min(input.blue, 1.0F)};
}

[[nodiscard]] NativeGradeRgb ExpectedVaryingSdrGrade(const NativeGradeRgb& display,
    const std::array<float, 4>& mix, float strength)
{
    // Trilinear filtering reproduces each affine look exactly at the encoded coordinate.
    NativeGradeRgb codes{};
    for (unsigned slot = 0; slot < mix.size(); ++slot) {
        const auto sample = SyntheticNativeGrade(EncodeGamma22(display), slot);
        for (std::size_t channel = 0; channel < 3; ++channel)
            codes[channel] += mix[slot] * sample[channel];
    }
    if (strength >= 1.0F) return codes;
    NativeGradeRgb graded{};
    for (std::size_t channel = 0; channel < 3; ++channel)
        graded[channel] = display[channel] +
            strength * (std::pow(codes[channel], 2.2) - display[channel]);
    return EncodeGamma22(graded);
}

// Uniform looks hide the 16-cube coordinate and zero weights hide slots 2-3;
// four distinct affine looks at nonzero weights expose both.
void VerifySdrVaryingGradeLuts(Device& device, ID3D11VertexShader* vertexShader,
    ID3D11SamplerState* sceneSampler)
{
    auto& d3d = *device.device.Get();
    const auto scene = CreatePixelTexture(device, kSdrLutDisplayPixels);
    std::array<Texture3D, 4> looks;
    for (unsigned slot = 0; slot < looks.size(); ++slot) looks[slot] = CreateNativeGrade(d3d, slot);
    const auto lutSampler = CreateClampLinearSampler(d3d);
    auto output = CreateTexture(d3d, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
    const auto shader = CreatePixelShader(d3d, fo4hdr::generated::kCreativeGradeLutSdr);
    constexpr std::array<float, 4> mix{0.1F, 0.2F, 0.3F, 0.4F};
    LutConstants weights{};
    weights.values[1] = {mix[0], mix[1], mix[2], mix[3]};
    const auto cb2 = CreateConstantBuffer(d3d, weights);
    std::array<ID3D11ShaderResourceView*, 7> resources{scene.srv.Get(), nullptr, nullptr,
        looks[0].srv.Get(), looks[1].srv.Get(), looks[2].srv.Get(), looks[3].srv.Get()};
    std::array<ID3D11SamplerState*, 7> samplers{sceneSampler, nullptr, nullptr,
        lutSampler.Get(), lutSampler.Get(), lutSampler.Get(), lutSampler.Get()};
    ID3D11RenderTargetView* targets[]{output.rtv.Get()};
    for (const float strength : {1.0F, 0.5F})
    {
        auto settings = NeutralSdrConstants();
        settings.vanillaGradeStrength = strength;
        const auto settingsBuffer = CreateConstantBuffer(d3d, settings);
        DrawFullscreen(*device.context.Get(), {vertexShader, shader.Get(), cb2.Get(),
            settingsBuffer.Get(), resources.data(), 7U, samplers.data(), 7U, targets, 1});
        const auto pixels = ReadPixels(device, output);
        for (std::size_t sample = 0; sample < kWidth; ++sample)
        {
            const auto expected = ExpectedVaryingSdrGrade(
                SdrLutDisplay(kSdrLutDisplayPixels[sample]), mix, strength);
            // The affine slopes are at most one and the weights sum to one:
            // allow two 8-bit hardware fraction steps plus FP32 roundoff.
            CheckPixel(pixels[sample], expected,
                {"varying looks", sample, 2.0 / (15.0 * 256.0) + 2.0e-6});
        }
    }
}

// The removals are the Fallback Grade's; Grade Luminance's and Grade Color's,
// in master, keep their share of them.
struct SdrGradeCase
{
    std::string_view label;
    float strength;
    float luminanceRemoval;
    float colorRemoval;
    std::array<float, 2> master{};
};

// Full strength without removal returns the codes; anything else blends by
// strength in display light, then applies the combined removals.
[[nodiscard]] NativeGradeRgb ExpectedSdrGrade(
    const NativeGradeRgb& display, const NativeGradeRgb& codes, const SdrGradeCase& test)
{
    const double luminanceRemoval =
        test.luminanceRemoval + test.master[0] * (1.0F - test.luminanceRemoval);
    const double colorRemoval = test.colorRemoval + test.master[1] * (1.0F - test.colorRemoval);
    if (test.strength >= 1.0F && std::max(luminanceRemoval, colorRemoval) <= 0.0) return codes;
    NativeGradeRgb graded{};
    for (std::size_t channel = 0; channel < 3; ++channel)
        graded[channel] = display[channel] +
            test.strength * (std::pow(codes[channel], 2.2) - display[channel]);
    return EncodeGamma22(
        ApplyVanillaGradeRemovalOracle(display, graded, luminanceRemoval, colorRemoval));
}

void VerifySdrGradeLutPixelShader(Device& device, ID3D11VertexShader* vertexShader,
    ID3D11SamplerState* sceneSampler)
{
    auto& d3d = *device.device.Get();
    const auto& displayPixels = kSdrLutDisplayPixels;
    const auto scene = CreatePixelTexture(device, displayPixels);
    constexpr Float4 firstCode{0.2F, 0.4F, 0.8F, 1.0F};
    constexpr Float4 secondCode{0.6F, 0.3F, 0.1F, 1.0F};
    const auto first = CreateUniformLut(d3d, firstCode);
    const auto second = CreateUniformLut(d3d, secondCode);
    const auto identity = CreateIdentityLut(d3d);
    const auto lutSampler = CreateClampLinearSampler(d3d);
    auto output = CreateTexture(d3d, DXGI_FORMAT_R32G32B32A32_FLOAT, D3D11_BIND_RENDER_TARGET);
    const auto shader = CreatePixelShader(d3d, fo4hdr::generated::kCreativeGradeLutSdr);
    LutConstants weights{};
    weights.values[1] = {0.25F, 0.75F, 0.0F, 0.0F};
    const auto cb2 = CreateConstantBuffer(d3d, weights);
    const NativeGradeRgb codes{0.25 * firstCode.red + 0.75 * secondCode.red,
        0.25 * firstCode.green + 0.75 * secondCode.green,
        0.25 * firstCode.blue + 0.75 * secondCode.blue};

    using Case = SdrGradeCase;
    for (const Case test : {Case{"default", 1.0F, 0.0F, 0.0F}, Case{"strength 0", 0.0F, 0.0F, 0.0F},
             Case{"strength half", 0.5F, 0.0F, 0.0F}, Case{"full removal", 1.0F, 1.0F, 1.0F},
             Case{"luminance removal", 1.0F, 0.5F, 0.0F}, Case{"color removal", 1.0F, 0.0F, 0.75F},
             Case{"grade master", 1.0F, 0.5F, 0.25F, {0.4F, 0.6F}},
             Case{"grade master 0%", 1.0F, 0.0F, 0.0F, {1.0F, 1.0F}}})
    {
        auto settings = NeutralSdrConstants();
        settings.vanillaGradeStrength = test.strength;
        settings.perHuePlaneA.alpha = test.luminanceRemoval;
        settings.perHuePlaneB.alpha = test.colorRemoval;
        settings.gradeLuminanceRemoval = test.master[0];
        settings.gradeColorRemoval = test.master[1];
        const auto settingsBuffer = CreateConstantBuffer(d3d, settings);
        std::array<ID3D11ShaderResourceView*, 7> resources{scene.srv.Get(), nullptr, nullptr,
            first.srv.Get(), second.srv.Get(), identity.srv.Get(), identity.srv.Get()};
        std::array<ID3D11SamplerState*, 7> samplers{sceneSampler, nullptr, nullptr,
            lutSampler.Get(), lutSampler.Get(), lutSampler.Get(), lutSampler.Get()};
        ID3D11RenderTargetView* targets[]{output.rtv.Get()};
        DrawFullscreen(*device.context.Get(), {vertexShader, shader.Get(), cb2.Get(),
            settingsBuffer.Get(), resources.data(), 7U, samplers.data(), 7U, targets, 1});
        const auto pixels = ReadPixels(device, output);
        for (std::size_t sample = 0; sample < kWidth; ++sample)
        {
            const auto& input = displayPixels[sample];
            const auto expected = ExpectedSdrGrade(SdrLutDisplay(input), codes, test);
            CheckPixel(pixels[sample], expected, {test.label, sample});
            FO4HDR_WARP_CHECK(pixels[sample].alpha == input.alpha);
        }
    }
}

}  // namespace

void VerifySdrPixelShaders(Device& device, ID3D11VertexShader* vertexShader,
    ID3D11SamplerState* sampler)
{
    VerifySdrToneMapPixelShaders(device, vertexShader, sampler);
    VerifySdrGradeLutPixelShader(device, vertexShader, sampler);
    VerifySdrVaryingGradeLuts(device, vertexShader, sampler);
}

}  // namespace fo4hdr::tests::gpu
