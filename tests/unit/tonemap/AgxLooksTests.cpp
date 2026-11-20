// SPDX-License-Identifier: LicenseRef-FO4Isotope-GPL-3.0-or-later-with-CommonLibF4-Exceptions

#include "../UnitTestSuite.hpp"

#include "AgxLooks.hpp"
#include "FO4Isotope/output/Hdr10Color.hpp"
#include "FO4Isotope/tonemap/Agx.hpp"
#include "TestHarness.hpp"

#include <array>
#include <cmath>
#include <span>

namespace fo4hdr::tests {
namespace {

ToneMapperParameters WithLook(AgxLook look, ToneMapperParameters parameters = {})
{
    parameters.agxLook = look;
    return parameters;
}

[[nodiscard]] double NeutralNits(const AgxTransform& transform, double scene)
{
    const auto nits = MapAgxToBt2020Nits(transform, {scene, scene, scene});
    return 0.2627 * nits.red + 0.6780 * nits.green + 0.0593 * nits.blue;
}

// Source oracle for Punchy's stage: OpenColorIO 2.5.2's unoptimized CPU path for
// Blender's Punchy GradingToneTransform (log style; shadows rgb 0.2, master 0.35,
// start 0.4, pivot 0.1) and CDLTransform (power 1.0912), on the 25-stop AgX log
// of CustomToneMappingURP's AgXLook.cs, which double arithmetic encodes and
// decodes around it. Linear formation value in, linear value out.
constexpr std::array<std::array<double, 2>, 13> kOcioPunchyStage{{
    {0.0, 0.000643511801}, {1.0e-5, 0.000643511801}, {0.0001, 0.000643511801},
    {0.001, 0.000716397187}, {0.01, 0.00199282444}, {0.05, 0.0225838087},
    {0.18, 0.103261622}, {0.5, 0.289837548}, {1.0, 0.587897934},
    {4.0, 2.45590754}, {16.0, 10.4477063}, {64.0, 45.169665}, {1000.0, 858.550761}}};

struct SourceReference
{
    LinearRgb input;
    double peak;
    LinearRgb output;
};

// End-to-end source oracle: independent scalar float32 execution of the pinned
// CustomToneMappingURP 1.2.4 AgX equations with AgXLook.cs's Punchy at full
// intensity, applied after the inset where AgXToneMapping.cs applies it, at
// Punchy's defaults, then returned the way Blender forms a look's result: the
// inverse inset, AgXToneMapping.cs's ApplyLuminanceCompensation and the inset.
// Like the AgX source vectors it is fed Rec.2020 through the project BT.709
// adapter coefficients and keeps their float32 tolerance. The last twelve are
// saturated darker colors that the look pushes outside Rec.2020.
constexpr std::array kPunchySourceReferences{
    SourceReference{{4, 1, 0.25}, 400, {204.96228, 126.10867, 75.5529}},
    SourceReference{{0, 1, 0}, 400, {39.73427, 92.167946, 10.3905945}},
    SourceReference{{1, 0, 0}, 400, {69.93395, 8.2016735, 0}},
    SourceReference{{0, 0, 0}, 400, {0.022533912, 0.022533908, 0.022533912}},
    SourceReference{{0.0001, 0.0001, 0.0001}, 400, {0.022533912, 0.022533908, 0.022533912}},
    SourceReference{{0.18, 0.18, 0.18}, 400, {19.85286, 19.852858, 19.85286}},
    SourceReference{{1, 1, 1}, 400, {107.30647, 107.30647, 107.30649}},
    SourceReference{{0, 0, 1}, 400, {5.842575, 9.796984, 101.86409}},
    SourceReference{{1, 1, 0}, 400, {101.72971, 98.89028, 16.76665}},
    SourceReference{{1, 0, 1}, 400, {76.38676, 23.092142, 101.17908}},
    SourceReference{{0, 1, 1}, 400, {52.007328, 100.534294, 106.2763}},
    SourceReference{{20, 0, 0}, 400, {351.7816, 197.87611, 164.34282}},
    SourceReference{{0, 32, 0}, 400, {337.7797, 400, 285.54172}},
    SourceReference{{0, 0, 64}, 400, {292.0292, 305.39395, 400}},
    SourceReference{{65504, 0, 0}, 400, {399.99982, 399.99982, 399.9998}},
    SourceReference{{32, 1, 0.25}, 400, {389.72678, 262.32404, 227.1803}},
    SourceReference{{0.1, 20, 64}, 400, {358.2855, 381.91455, 400}},
    SourceReference{{64, 32, 20}, 400, {399.99982, 399.99982, 399.9998}},
    SourceReference{{16.29174, 16.29174, 16.29174}, 400, {369.4163, 369.41623, 369.4163}},
    SourceReference{{16.27545, 1, 0.001}, 400, {335.36658, 201.7688, 153.42184}},
    SourceReference{{16.308033, 1, 0.001}, 400, {335.53992, 201.92995, 153.6124}},
    SourceReference{{4, 1, 0.25}, 430, {213.88899, 130.35852, 77.067856}},
    SourceReference{{0, 1, 0}, 430, {40.00158, 93.227104, 10.36777}},
    SourceReference{{1, 0, 0}, 430, {70.266235, 8.2085495, 0}},
    SourceReference{{0, 0, 0}, 430, {0.022696888, 0.022696888, 0.022696888}},
    SourceReference{{0.0001, 0.0001, 0.0001}, 430, {0.022696888, 0.022696888, 0.022696888}},
    SourceReference{{0.18, 0.18, 0.18}, 430, {19.85287, 19.85287, 19.85287}},
    SourceReference{{1, 1, 1}, 430, {109.26176, 109.26176, 109.261765}},
    SourceReference{{0, 0, 1}, 430, {5.8606157, 9.848441, 102.951065}},
    SourceReference{{1, 1, 0}, 430, {103.3675, 100.45627, 16.674248}},
    SourceReference{{1, 0, 1}, 430, {77.262566, 23.164696, 102.56284}},
    SourceReference{{0, 1, 1}, 430, {52.357132, 102.11722, 108.0245}},
    SourceReference{{20, 0, 0}, 430, {375.9168, 208.89531, 172.57245}},
    SourceReference{{0, 32, 0}, 430, {362.0733, 430, 304.98105}},
    SourceReference{{0, 0, 64}, 430, {312.09195, 326.7124, 430}},
    SourceReference{{65504, 0, 0}, 430, {429.9998, 429.9998, 429.99976}},
    SourceReference{{32, 1, 0.25}, 430, {418.26367, 279.39145, 241.06093}},
    SourceReference{{0.1, 20, 64}, 430, {384.44925, 410.25708, 430}},
    SourceReference{{64, 32, 20}, 430, {429.9998, 429.9998, 429.99976}},
    SourceReference{{16.29174, 16.29174, 16.29174}, 430, {395.96228, 395.96228, 395.9623}},
    SourceReference{{16.27545, 1, 0.001}, 430, {357.7022, 212.93645, 160.65137}},
    SourceReference{{16.308033, 1, 0.001}, 430, {357.89554, 213.11295, 160.85799}},
    SourceReference{{4, 1, 0.25}, 1000, {351.37036, 192.5357, 97.05149}},
    SourceReference{{0, 1, 0}, 1000, {42.79629, 104.35077, 10.122448}},
    SourceReference{{1, 0, 0}, 1000, {73.38431, 8.275553, 0}},
    SourceReference{{0, 0, 0}, 1000, {0.024949174, 0.024949174, 0.024949174}},
    SourceReference{{0.0001, 0.0001, 0.0001}, 1000, {0.024949174, 0.024949174, 0.024949174}},
    SourceReference{{0.18, 0.18, 0.18}, 1000, {19.852966, 19.852964, 19.852964}},
    SourceReference{{1, 1, 1}, 1000, {131.93097, 131.93097, 131.93097}},
    SourceReference{{0, 0, 1}, 1000, {6.046748, 10.381987, 114.243355}},
    SourceReference{{1, 1, 0}, 1000, {121.80584, 118.04468, 15.597913}},
    SourceReference{{1, 0, 1}, 1000, {86.610825, 23.947454, 117.55134}},
    SourceReference{{0, 1, 1}, 1000, {56.053814, 119.82772, 127.68561}},
    SourceReference{{20, 0, 0}, 1000, {825.14545, 403.30203, 312.74005}},
    SourceReference{{0, 32, 0}, 1000, {821.2872, 1000, 667.29315}},
    SourceReference{{0, 0, 64}, 1000, {686.5843, 726.9205, 1000}},
    SourceReference{{65504, 0, 0}, 1000, {999.9995, 999.9995, 999.9994}},
    SourceReference{{32, 1, 0.25}, 1000, {958.681, 594.1349, 491.44107}},
    SourceReference{{0.1, 20, 64}, 1000, {880.6527, 948.54095, 1000}},
    SourceReference{{64, 32, 20}, 1000, {999.9995, 999.9995, 999.9994}},
    SourceReference{{16.29174, 16.29174, 16.29174}, 1000, {896.66614, 896.66626, 896.66626}},
    SourceReference{{16.27545, 1, 0.001}, 1000, {769.3691, 409.23413, 281.33435}},
    SourceReference{{16.308033, 1, 0.001}, 1000, {769.9726, 409.70984, 281.838}},
    SourceReference{{4, 1, 0.25}, 2000, {533.10114, 269.01587, 118.500244}},
    SourceReference{{0, 1, 0}, 2000, {44.679237, 111.8102, 9.965742}},
    SourceReference{{1, 0, 0}, 2000, {75.137924, 8.318503, 0}},
    SourceReference{{0, 0, 0}, 2000, {0.027425576, 0.027425576, 0.027425583}},
    SourceReference{{0.0001, 0.0001, 0.0001}, 2000, {0.027425576, 0.027425576, 0.027425583}},
    SourceReference{{0.18, 0.18, 0.18}, 2000, {19.853043, 19.853043, 19.853045}},
    SourceReference{{1, 1, 1}, 2000, {149.94403, 149.94406, 149.94406}},
    SourceReference{{0, 0, 1}, 2000, {6.1726623, 10.737628, 121.68847}},
    SourceReference{{1, 1, 0}, 2000, {135.72444, 131.2698, 14.7811775}},
    SourceReference{{1, 0, 1}, 2000, {93.08632, 24.520111, 128.13788}},
    SourceReference{{0, 1, 1}, 2000, {58.664715, 133.04993, 142.48026}},
    SourceReference{{20, 0, 0}, 2000, {1613.8525, 724.9786, 533.9955}},
    SourceReference{{0, 32, 0}, 2000, {1631.0654, 2000, 1300.3752}},
    SourceReference{{0, 0, 64}, 2000, {1339.699, 1429.5996, 2000}},
    SourceReference{{65504, 0, 0}, 2000, {1999.999, 1999.999, 1999.9988}},
    SourceReference{{32, 1, 0.25}, 2000, {1912.8816, 1139.2085, 912.9229}},
    SourceReference{{0.1, 20, 64}, 2000, {1759.3287, 1896.9553, 2000}},
    SourceReference{{64, 32, 20}, 2000, {1999.999, 1999.999, 1999.9988}},
    SourceReference{{16.29174, 16.29174, 16.29174}, 2000, {1779.8881, 1779.8878, 1779.8878}},
    SourceReference{{16.27545, 1, 0.001}, 2000, {1485.9227, 732.94434, 467.17184}},
    SourceReference{{16.308033, 1, 0.001}, 2000, {1487.3278, 733.9789, 468.19293}},
    SourceReference{{0, 0, 0.125}, 400, {0.41451213, 0.5429288, 8.403035}},
    SourceReference{{0.05, 0, 0.1}, 400, {2.1411715, 0.47348085, 7.1967964}},
    SourceReference{{0.1, 0.01, 0}, 400, {4.5847044, 0.52491915, 0}},
    SourceReference{{0, 0, 0.125}, 430, {0.41472417, 0.5431391, 8.403133}},
    SourceReference{{0.05, 0, 0.1}, 430, {2.1413696, 0.4737005, 7.1969285}},
    SourceReference{{0.1, 0.01, 0}, 430, {4.584925, 0.52513677, 0}},
    SourceReference{{0, 0, 0.125}, 1000, {0.41759092, 0.5460065, 8.404627}},
    SourceReference{{0.05, 0, 0.1}, 1000, {2.144041, 0.47666696, 7.19881}},
    SourceReference{{0.1, 0.01, 0}, 1000, {4.587956, 0.52809364, 0}},
    SourceReference{{0, 0, 0.125}, 2000, {0.42061296, 0.5490278, 8.406193}},
    SourceReference{{0.05, 0, 0.1}, 2000, {2.1468546, 0.47979265, 7.200794}},
    SourceReference{{0.1, 0.01, 0}, 2000, {4.591146, 0.5312098, 0}},
};

// The same source at half the look's intensity, AgXLook.cs's blend, at 1000 nits.
constexpr std::array kPunchyHalfIntensityReferences{
    SourceReference{{4, 1, 0.25}, 1000, {423.7763, 248.4893, 138.4622}},
    SourceReference{{0, 1, 0}, 1000, {60.13378, 139.60637, 16.666912}},
    SourceReference{{1, 0, 0}, 1000, {98.948975, 12.607301, 0.7719211}},
    SourceReference{{0, 0, 0}, 1000, {0.004605596, 0.004605596, 0.004605596}},
    SourceReference{{0.0001, 0.0001, 0.0001}, 1000, {0.004605596, 0.004605596, 0.004605596}},
    SourceReference{{0.18, 0.18, 0.18}, 1000, {27.13829, 27.13829, 27.13829}},
    SourceReference{{1, 1, 1}, 1000, {174.40254, 174.40253, 174.40254}},
    SourceReference{{0, 0, 1}, 1000, {9.900444, 15.667797, 152.99864}},
    SourceReference{{1, 1, 0}, 1000, {161.77415, 157.09282, 25.855665}},
    SourceReference{{1, 0, 1}, 1000, {117.35392, 35.786545, 156.51074}},
    SourceReference{{0, 1, 1}, 1000, {79.08196, 159.41827, 169.11816}},
    SourceReference{{20, 0, 0}, 1000, {885.84393, 477.93604, 386.41312}},
    SourceReference{{0, 32, 0}, 1000, {863.0912, 1000, 728.1864}},
    SourceReference{{0, 0, 64}, 1000, {740.4817, 777.33594, 1000}},
    SourceReference{{65504, 0, 0}, 1000, {999.9995, 999.9995, 999.9994}},
    SourceReference{{32, 1, 0.25}, 1000, {1000, 666.8528, 568.2447}},
    SourceReference{{0.1, 20, 64}, 1000, {921.43335, 971.6469, 1000}},
    SourceReference{{64, 32, 20}, 1000, {999.9995, 999.9995, 999.9994}},
    SourceReference{{16.29174, 16.29174, 16.29174}, 1000, {949.9776, 949.97754, 949.97754}},
    SourceReference{{16.27545, 1, 0.001}, 1000, {833.8605, 482.9918, 353.08658}},
    SourceReference{{16.308033, 1, 0.001}, 1000, {834.4204, 483.479, 353.627}},
    SourceReference{{0, 0, 0.125}, 1000, {0.59777856, 0.8939414, 13.321682}},
    SourceReference{{0.05, 0, 0.1}, 1000, {3.5892756, 0.7666588, 11.281518}},
    SourceReference{{0.1, 0.01, 0}, 1000, {7.1865, 1.0726554, 0}},
};

// The single-precision oracle carries about 1e-6 relative error through 25 stops.
void TestPunchy()
{
    for (const auto& [input, output] : kOcioPunchyStage)
        FO4HDR_CHECK(std::abs(ApplyPunchyLook({input, input, input}, 1.0).green / output - 1.0) <= 2.0e-6);
    const auto hdr = CreateAgxTransform(1000.0, WithLook(AgxLook::punchy));
    const auto sdr = CreateSdrAgxTransform(WithLook(AgxLook::punchy, kDefaultSdrToneMapperParameters));
    FO4HDR_CHECK(hdr.has_value() && sdr.has_value());
    if (!hdr || !sdr) return;
    // Blender's Punchy darkens: middle gray at 1000 nits falls from 36.5 to about 19.9.
    FO4HDR_CHECK(std::abs(NeutralNits(*hdr, 0.18) / 19.85 - 1.0) <= 0.02);
    FO4HDR_CHECK(sdr->ColorReference() != nullptr && sdr->ColorReference()->Look() == AgxLook::punchy);
}

void CheckSourceReferences(std::span<const SourceReference> references, const ToneMapperParameters& parameters)
{
    for (const auto& [input, peak, output] : references)
    {
        const auto actual = MapAgxSourceToBt2020Nits(input, peak, parameters);
        const auto tolerance = peak * 1.0e-5;
        FO4HDR_CHECK(std::abs(actual.red - output.red) <= tolerance);
        FO4HDR_CHECK(std::abs(actual.green - output.green) <= tolerance);
        FO4HDR_CHECK(std::abs(actual.blue - output.blue) <= tolerance);
    }
}

// Punchy's whole HDR response at its defaults and at half intensity, against the
// pinned source.
void TestPunchySourceVectors()
{
    auto parameters = WithLook(AgxLook::punchy);
    CheckSourceReferences(kPunchySourceReferences, parameters);
    parameters.agxLooks[AgxLookSlot(AgxLook::punchy)].intensity = 0.5;
    CheckSourceReferences(kPunchyHalfIntensityReferences, parameters);
}

// At zero intensity no look applies: Punchy is the standard AgX at its settings
// and keeps the black endpoint; any intensity above zero lifts black.
void TestPunchyIntensityEnds()
{
    auto punchy = WithLook(AgxLook::punchy);
    auto& intensity = punchy.agxLooks[AgxLookSlot(AgxLook::punchy)].intensity;
    intensity = 0.0;
    const ToneMapperParameters standard{.agxContrast = kDefaultAgxLooks[0].contrast};
    for (const LinearRgb input : {LinearRgb{}, LinearRgb{0, 0, 0.125}, LinearRgb{4, 1, 0.25}})
    {
        const auto look = EvaluateAgxLutNits(input, 1000.0, punchy);
        const auto plain = EvaluateAgxLutNits(input, 1000.0, standard);
        FO4HDR_CHECK(look.red == plain.red && look.green == plain.green && look.blue == plain.blue);
    }
    FO4HDR_CHECK(!AgxLookLiftsBlack(punchy));
    intensity = 0.01;
    FO4HDR_CHECK(AgxLookLiftsBlack(punchy));
}

// Punchy reads only its own settings, and a look outside the enumeration fails closed.
void TestPunchySettings()
{
    auto punchy = WithLook(AgxLook::punchy);
    const auto reference = CreateAgxTransform(1000.0, punchy);
    punchy.agxContrast = 3.0;
    punchy.agxMiddleGrayEv = 0.5;
    const auto standardMoved = CreateAgxTransform(1000.0, punchy);
    punchy.agxLooks[AgxLookSlot(AgxLook::punchy)].contrast = 2.9;
    const auto punchyMoved = CreateAgxTransform(1000.0, punchy);
    punchy.agxLooks[AgxLookSlot(AgxLook::punchy)].contrast = kDefaultAgxLooks[0].contrast;
    punchy.agxLooks[AgxLookSlot(AgxLook::punchy)].intensity = 0.7;
    const auto intensityMoved = CreateAgxTransform(1000.0, punchy);
    const auto prepared = reference && standardMoved && punchyMoved && intensityMoved;
    FO4HDR_CHECK(prepared);
    if (!prepared) return;
    constexpr LinearRgb input{0.5, 0.3, 0.1};
    const auto base = EvaluateAgxLutNits(*reference, input);
    const auto same = EvaluateAgxLutNits(*standardMoved, input);
    const auto different = EvaluateAgxLutNits(*punchyMoved, input);
    FO4HDR_CHECK(base.red == same.red && base.green == same.green && base.blue == same.blue);
    FO4HDR_CHECK(std::abs(different.red - base.red) > 1.0e-3);
    FO4HDR_CHECK(std::abs(EvaluateAgxLutNits(*intensityMoved, input).red - base.red) > 1.0e-3);
    const auto unknown = static_cast<AgxLook>(kAgxLookCount);
    FO4HDR_CHECK(!CreateAgxTransform(1000.0, WithLook(unknown)).has_value());
    FO4HDR_CHECK(!CreateSdrAgxTransform(WithLook(unknown, kDefaultSdrToneMapperParameters)).has_value());
}

}  // namespace

void RunAgxLooksTests()
{
    TestPunchy();
    TestPunchySourceVectors();
    TestPunchyIntensityEnds();
    TestPunchySettings();
}

}  // namespace fo4hdr::tests
