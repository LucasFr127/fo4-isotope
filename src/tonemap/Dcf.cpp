// SPDX-License-Identifier: GPL-3.0-only
// SPDX-FileCopyrightText: Christian Bouhon
// Upstream: Christian-Bouhon/libre-dt-lab@8da5085f871653571ae31085672624bb909cb83f/src/iop/3dcf.c
// Modified by FO4Isotope on 2026-12-08: a C++ adaptation, in double and per pixel, of
// 3dcf.c's dt_st_pipeline_eval with process()'s highlight pre-roll-off and color look,
// at its scene-referred defaults for every setting the port does not expose, in
// darktable's linear Rec.2020 working space. Highlight detail recovery (a guided filter)
// and auto-adjust (image statistics) are not ported; the chroma contrast sigmoid, the
// identity at its default 0, is skipped. The input is 0.7 EV under upstream's. SDR sets
// the display target to sRGB. HDR is FO4Isotope's: the ACES 2 tone scale at
// twice the display peak, normalized by the peak, every later step in those units. The
// shaders evaluate the same constants through shaders/tonemap/Dcf.hlsli. libre-dt-lab is
// GPL-3.0-or-later and used here as GPL-3.0-only. Modified by FO4Isotope on 2026-12-13:
// while Preserve Color is on, Ottosson's projection toward the cusp (OklabGamutClip.cpp) in
// place of st_gamut_compress and st_output_gamut_protect, which run while it is off. The
// CommonLib exceptions do not apply to this file.

#include "FO4Isotope/tonemap/Dcf.hpp"

#include "OklabGamutClip.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <new>
#include <numbers>

namespace fo4hdr {
namespace {

using Vec3 = std::array<double, 3>;
using Matrix3 = std::array<Vec3, 3>;

const double kInputGain{std::exp2(-0.7)};
constexpr double kMaximumSceneValue{65504.0};
constexpr double kPercent{0.01};
// The tone scale's normalized white, dt_st_ssts_init's n_r, and upstream's divisor.
constexpr double kNormalizedWhiteNits{100.0};
// Upstream's curve peak at 0% is 200 nits for its 100-nit white.
constexpr double kCurvePeakRatio{2.0};
constexpr double kDegrees{180.0 / std::numbers::pi};

// dt_st_rec2020_d50_to_xyz in float, as st_compute_context copies it, and its inverse.
constexpr Matrix3 kWorkingToXyz{{{0.694583654, 0.1426889, 0.126939461}, {0.286466688, 0.668959141, 0.0445741601},
    {0.0, 0.027698433, 0.797489822}}};
constexpr Matrix3 kXyzToWorking{{{1.57423055, -0.326162815, -0.232345954},
    {-0.675692499, 1.63832307, 0.0159816071}, {0.0234681666, -0.056902267, 1.25337946}}};
// st_gamut_fwd and st_gamut_inv for the sRGB display target.
constexpr Matrix3 kWorkingToSrgb{{{1.6604910021084340, -0.58764113878854918, -0.072849863319884856},
    {-0.12455047452159060, 1.1328998971259596, -0.0083494226043694768},
    {-0.018150763354905213, -0.10057889800800739, 1.1187296613629127}}};
constexpr Matrix3 kSrgbToWorking{{{0.62740389593469914, 0.32928303837788381, 0.043313065687417218},
    {0.069097289358232006, 0.91954039507545904, 0.011362315566309176},
    {0.016391438875150231, 0.088013307877225763, 0.89559525324762390}}};
// FO4Isotope's binary32 BT.709-to-BT.2020 matrix (src/output/Hdr10Color.cpp).
constexpr Matrix3 kBt709ToBt2020{{{0.627403895934699, 0.329283038377884, 0.043313065687417},
    {0.069097289358232, 0.919540395075459, 0.011362315566309},
    {0.016391438875150, 0.088013307877226, 0.895595253247624}}};
constexpr Vec3 kRec709Luminance{0.2126, 0.7152, 0.0722};
constexpr Vec3 kRec2020Luminance{0.2627, 0.6780, 0.0593};

// color_looks, rows acting on a column of working RGB; the monochrome look has none.
constexpr std::array<Matrix3, kDcfLookCount - 1U> kLooks{{
    {{{1.000, 0.000, 0.000}, {0.000, 1.000, 0.000}, {0.000, 0.000, 1.000}}},
    {{{1.076, -0.047, -0.058}, {-0.014, 1.044, -0.052}, {-0.105, 0.049, 1.076}}},
    {{{1.029, -0.023, -0.002}, {-0.008, 1.008, 0.007}, {-0.074, 0.046, 1.010}}},
    {{{1.074, -0.054, -0.071}, {0.006, 1.009, -0.059}, {-0.103, 0.060, 1.086}}},
    {{{1.084, -0.006, -0.093}, {-0.074, 1.008, 0.060}, {-0.011, 0.005, 1.024}}},
    {{{1.218, -0.119, -0.099}, {0.007, 1.076, -0.069}, {-0.192, 0.048, 1.154}}},
    {{{1.050, 0.020, -0.010}, {-0.020, 1.020, 0.000}, {-0.010, -0.020, 1.030}}},
    {{{1.082, -0.051, -0.047}, {-0.020, 1.052, -0.045}, {0.103, 0.042, 1.073}}},
    {{{0.980, -0.010, -0.010}, {0.000, 1.050, -0.020}, {0.020, 0.010, 1.100}}},
    {{{1.020, -0.010, -0.010}, {-0.030, 1.040, -0.010}, {0.000, -0.030, 1.030}}},
    {{{1.067, -0.049, -0.031}, {-0.017, 1.033, -0.026}, {-0.088, 0.042, 1.055}}},
}};

// st_gamut_reach as compiled: its 342 listed values, then the 18 zeros C fills in.
constexpr std::array<float, 360> kGamutReach{
    215.33465F, 216.65399F, 217.88428F, 219.05153F, 220.14357F, 221.16588F,
    222.12170F, 223.01161F, 223.83662F, 224.59834F, 225.29921F, 225.93167F,
    226.51031F, 227.04002F, 227.52505F, 227.96997F, 228.37961F, 228.75839F,
    229.10887F, 229.44225F, 223.68723F, 214.16800F, 205.47426F, 197.50737F,
    190.18221F, 183.42755F, 177.40927F, 171.71423F, 166.01921F, 161.26114F,
    156.51205F, 152.09988F, 148.09119F, 144.08249F, 140.61681F, 137.19861F,
    133.96431F, 131.02483F, 128.08536F, 125.48020F, 122.93465F, 120.49192F,
    118.27464F, 116.05737F, 114.05550F, 112.11517F, 110.23206F, 108.52786F,
    106.82366F, 105.26328F, 103.76254F, 102.29211F, 100.96827F, 99.64443F,
    98.41933F, 97.25076F, 96.09600F, 95.06489F, 94.03378F, 93.07201F,
    92.16363F, 91.25852F, 90.46065F, 89.66278F, 88.91450F, 88.21698F,
    87.51945F, 86.91000F, 86.30434F, 85.73459F, 85.21377F, 84.69295F,
    84.24227F, 83.80045F, 83.38480F, 83.01721F, 82.64962F, 82.33952F,
    82.04231F, 81.76405F, 81.53416F, 81.30428F, 81.12289F, 80.95801F,
    80.83521F, 80.72168F, 80.65045F, 80.59034F, 80.57131F, 80.56710F,
    80.60517F, 80.65601F, 80.75144F, 80.85907F, 81.01254F, 81.17904F,
    81.39567F, 81.62642F, 81.90923F, 82.20887F, 82.55980F, 82.93072F,
    83.35113F, 83.79470F, 84.29233F, 84.81635F, 85.39422F, 86.00119F,
    86.66454F, 87.35604F, 88.10696F, 88.88807F, 89.72918F, 90.60318F,
    91.53980F, 92.51119F, 93.54398F, 94.61283F, 95.74192F, 96.90921F,
    98.13804F, 99.40525F, 100.73635F, 102.10578F, 103.54021F, 105.01234F,
    106.55258F, 108.13228F, 109.78187F, 111.47143F, 113.23616F, 115.04231F,
    116.92601F, 118.85246F, 120.86163F, 122.91274F, 125.04886F, 127.22766F,
    129.49422F, 131.80248F, 134.20437F, 136.64542F, 139.18477F, 141.75740F,
    144.42843F, 147.11901F, 149.91091F, 152.71301F, 155.62236F, 158.53839F,
    161.56854F, 164.59702F, 167.74177F, 170.87844F, 174.13757F, 177.38217F,
    180.75291F, 184.09992F, 187.58020F, 191.02417F, 194.61319F, 198.14956F,
    201.86339F, 205.49933F, 209.35075F, 213.10937F, 217.10868F, 220.98853F,
    225.15117F, 229.14913F, 233.51938F, 237.72111F, 242.30969F, 246.71441F,
    251.55396F, 256.19424F, 261.32180F, 266.20905F, 271.65866F, 276.83450F,
    282.62812F, 288.11413F, 294.30017F, 300.15022F, 306.75516F, 313.00060F,
    320.03412F, 326.65935F, 334.14812F, 341.20554F, 349.15821F, 356.62305F,
    365.05924F, 373.00500F, 381.98756F, 390.45261F, 400.03007F, 409.09923F,
    419.36868F, 429.09772F, 440.10982F, 450.60016F, 462.44890F, 473.75378F,
    486.51340F, 498.72287F, 512.51868F, 525.71943F, 540.63986F, 554.90985F,
    570.99998F, 586.35636F, 603.68996F, 620.20696F, 638.99757F, 656.90554F,
    677.15919F, 696.34557F, 718.06863F, 738.60920F, 761.87958F, 783.85566F,
    808.71603F, 832.03886F, 858.63238F, 883.55051F, 911.94378F, 938.53107F,
    969.00048F, 997.36899F, 1029.94947F, 1060.28584F, 1094.99923F, 1127.44384F,
    1164.36269F, 1198.98879F, 1237.19312F, 1273.05128F, 1313.63076F, 1351.65816F,
    1394.65221F, 1434.90942F, 1479.36892F, 1521.29923F, 1568.31051F, 1611.98419F,
    1660.62312F, 1705.85267F, 1756.34372F, 1803.03751F, 1855.55009F, 1903.87186F,
    1958.61575F, 2008.99678F, 2065.34081F, 2116.53174F, 2174.75144F, 2227.24046F,
    2286.71107F, 2334.72467F, 2382.30107F, 2412.86075F, 2440.19453F, 2454.06478F,
    2459.10001F, 2451.71571F, 2434.68372F, 2404.68880F, 2367.15629F, 2312.62957F,
    2255.38400F, 2181.09339F, 2107.34164F, 2016.32946F, 1927.02893F, 1817.55349F,
    1712.68006F, 1587.07577F, 1470.86887F, 1330.42737F, 1206.14536F, 1053.68427F,
    932.34317F, 788.29193F, 696.24225F, 611.53390F, 544.99676F, 492.60999F,
    450.65358F, 416.32756F, 387.83403F, 363.87664F, 343.46013F, 325.87004F,
    310.59306F, 297.22935F, 285.46049F, 275.03443F, 265.75110F, 257.45036F,
    250.00035F, 243.29181F, 237.23430F, 231.75173F, 226.77956F, 222.26262F,
    218.15373F, 214.41231F, 210.99364F, 207.86736F, 204.98974F, 202.32907F,
    199.85763F, 197.55163F, 195.39062F, 193.35700F, 191.43587F, 189.61455F,
    187.88248F, 186.23068F, 184.65166F, 183.13911F, 181.68774F, 180.29310F,
    178.95149F, 177.65981F, 176.41537F, 175.21587F, 174.05930F, 172.94393F,
    171.86825F, 170.83094F, 169.83086F, 168.86699F, 167.93843F, 167.04441F,
    166.18422F, 165.35726F, 164.56299F, 163.80093F, 163.07064F, 162.37175F,
    0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F,
    0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F,
    0.0F, 0.0F, 0.0F, 0.0F, 0.0F, 0.0F,
};
// st_spectral_locus_xy: CIE 1931 2-degree xy, 380-700 nm by 5 nm, then 780 nm.
constexpr std::array<std::array<float, 2>, 66> kSpectralLocus{{
    {0.174112F, 0.004964F}, {0.174008F, 0.004981F}, {0.173801F, 0.004915F},
    {0.173560F, 0.004923F}, {0.173337F, 0.004797F}, {0.173021F, 0.004775F},
    {0.172577F, 0.004799F}, {0.172087F, 0.004833F}, {0.171407F, 0.005102F},
    {0.170301F, 0.005789F}, {0.168878F, 0.006900F}, {0.166895F, 0.008556F},
    {0.164412F, 0.010858F}, {0.161105F, 0.013793F}, {0.156641F, 0.017705F},
    {0.150985F, 0.022740F}, {0.143960F, 0.029703F}, {0.135503F, 0.039879F},
    {0.124118F, 0.057803F}, {0.109594F, 0.086843F}, {0.091294F, 0.132702F},
    {0.068706F, 0.200723F}, {0.045391F, 0.294976F}, {0.023460F, 0.412703F},
    {0.008168F, 0.538423F}, {0.003859F, 0.654823F}, {0.013870F, 0.750186F},
    {0.038852F, 0.812016F}, {0.074302F, 0.833803F}, {0.114161F, 0.826207F},
    {0.154722F, 0.805864F}, {0.192876F, 0.781629F}, {0.229620F, 0.754329F},
    {0.265775F, 0.724324F}, {0.301604F, 0.692308F}, {0.337363F, 0.658848F},
    {0.373102F, 0.624451F}, {0.408736F, 0.589607F}, {0.444062F, 0.554714F},
    {0.478775F, 0.520202F}, {0.512486F, 0.486591F}, {0.544787F, 0.454434F},
    {0.575151F, 0.424232F}, {0.602933F, 0.396497F}, {0.627037F, 0.372491F},
    {0.648233F, 0.351395F}, {0.665764F, 0.334011F}, {0.680079F, 0.319747F},
    {0.691504F, 0.308342F}, {0.700606F, 0.299301F}, {0.707918F, 0.292027F},
    {0.714032F, 0.285929F}, {0.719033F, 0.280935F}, {0.723032F, 0.276948F},
    {0.725992F, 0.274008F}, {0.728272F, 0.271728F}, {0.729969F, 0.270031F},
    {0.731089F, 0.268911F}, {0.731993F, 0.268007F}, {0.732719F, 0.267281F},
    {0.733417F, 0.266583F}, {0.734047F, 0.265953F}, {0.734390F, 0.265610F},
    {0.734592F, 0.265408F}, {0.734690F, 0.265310F}, {0.734690F, 0.265310F},
}};

// ST_GAMUT_SHAPE_REF: the mean of reach over chroma norm, which the shape factor divides by.
constexpr double kGamutShapeReference{2.090563};
// The monochrome look's filter gains at upstream's default chroma contrast of 0, which
// its 1e-4 guard makes 0.1 x 1e-4.
constexpr double kMonochromeFilterGain{1e-5};

[[nodiscard]] Vec3 Multiply(const Matrix3& matrix, const Vec3& value) noexcept
{
    Vec3 result{};
    for (std::size_t row = 0; row < 3U; ++row)
        result[row] = matrix[row][0] * value[0] + matrix[row][1] * value[1] + matrix[row][2] * value[2];
    return result;
}

[[nodiscard]] double Dot(const Vec3& left, const Vec3& right) noexcept
{
    return left[0] * right[0] + left[1] * right[1] + left[2] * right[2];
}

[[nodiscard]] double MaximumOf(const Vec3& value) noexcept
{
    return std::max({value[0], value[1], value[2]});
}

[[nodiscard]] double MinimumOf(const Vec3& value) noexcept
{
    return std::min({value[0], value[1], value[2]});
}

// dt_st_ssts_init's ACES 2 tone scale at a peak in nits.
struct ToneScale
{
    double s2{};
    double m2{};
    double g{};
    double t1{};
};

[[nodiscard]] ToneScale InitializeToneScale(double peakLuminance) noexcept
{
    constexpr double g = 1.15;
    constexpr double c = 0.18;
    constexpr double cD = 10.013;
    constexpr double wG = 0.14;
    constexpr double t1 = 0.04;
    constexpr double rHitMinimum = 128.0;
    constexpr double rHitMaximum = 896.0;
    const double n = std::max(peakLuminance, 1.0);
    const double rHit = rHitMinimum +
        (rHitMaximum - rHitMinimum) * (std::log(n / kNormalizedWhiteNits) / std::log(10000.0 / 100.0));
    const double m0 = n / kNormalizedWhiteNits;
    const double m1 = 0.5 * (m0 + std::sqrt(m0 * (m0 + 4.0 * t1)));
    const double u = std::pow((rHit / m1) / ((rHit / m1) + 1.0), g);
    const double m = m1 / u;
    const double wI = std::log(n / 100.0) / std::log(2.0);
    const double cT = (cD / kNormalizedWhiteNits) * (1.0 + wI * wG);
    const double gIp = 0.5 * (cT + std::sqrt(cT * (cT + 4.0 * t1)));
    const double gIpp2 = -(m1 * std::pow(gIp / m, 1.0 / g)) / (std::pow(gIp / m, 1.0 / g) - 1.0);
    const double w2 = c / gIpp2;
    const double s2 = w2 * m1;
    const double u2 = std::pow((rHit / m1) / ((rHit / m1) + w2), g);
    return {s2, m1 / u2, g, t1};
}

// st_compute_context's settings, with the luminance that normalizes the tone scale.
struct Settings
{
    ToneScale toneScale;
    double normalizer{kNormalizedWhiteNits};
    double contrast{};
    double pivot{};
    double toePower{};
    double shoulderPower{};
    double gamma{};
    double gammaPower{1.0};
    double vibrance{1.0};
    double chromaticBoost{};
    double rotation{};
    double rollOff{};
    double threshold{};
    double knee{};
    double steepness{};
    bool monochrome{};
    bool look{};
    Matrix3 lookMatrix{};
    bool sdr{};
    bool preserveColor{};
    // Contrast and both powers at 1, where the S-curve is the identity.
    bool identityCurve{};
};

// SDR with its 100-nit white, or HDR at a display peak.
struct DisplayTarget
{
    bool sdr{};
    double peakNits{kNormalizedWhiteNits};
};

// The S-curve's and grade's settings. The menu shows contrast c as 50c - 112.5%, the pivot
// p as 100p - 50% and the toe, shoulder and vibrance values v as 100v - 100%.
void ResolveCurve(const DcfParameters& parameters, Settings& settings) noexcept
{
    settings.contrast = std::max((parameters.contrastPercent + 112.5) / 50.0, 0.001);
    settings.pivot = 1.0 - std::clamp((parameters.contrastPivotPercent + 50.0) * kPercent, 0.01, 0.99);
    settings.toePower = std::max((parameters.toePowerPercent + 100.0) * kPercent, 0.0);
    settings.shoulderPower = std::max((parameters.shoulderPowerPercent + 100.0) * kPercent, 0.0);
    const bool flatPowers = settings.toePower == 1.0 && settings.shoulderPower == 1.0;
    settings.identityCurve = settings.contrast == 1.0 && flatPowers;
    settings.gamma = -std::clamp(parameters.gammaPercent * kPercent, -1.0, 1.0);
    settings.gammaPower = std::exp2(settings.gamma);
    settings.vibrance = std::max((parameters.vibrancePercent + 100.0) * kPercent, 0.0);
}

// The look's matrix blended by Look Intensity, and Monochrome.
void ResolveLook(const DcfParameters& parameters, Settings& settings) noexcept
{
    settings.monochrome = parameters.look == DcfLook::monochrome;
    const auto look = static_cast<std::size_t>(parameters.look);
    settings.look = look > 0U && look < kLooks.size();
    const double intensity = parameters.lookIntensityPercent * kPercent;
    const auto& matrix = kLooks[settings.look ? look : 0U];
    for (std::size_t index = 0; index < 9U; ++index)
    {
        const std::size_t row = index / 3U;
        const std::size_t column = index % 3U;
        const double identity = row == column ? 1.0 - intensity : 0.0;
        settings.lookMatrix[row][column] = identity + matrix[row][column] * intensity;
    }
}

[[nodiscard]] Settings Resolve(const DcfParameters& parameters, const DisplayTarget& target) noexcept
{
    Settings settings;
    settings.sdr = target.sdr;
    // peak_luminance in %, 0% = 200 nits: HDR keeps its 2:1 ratio to the display peak.
    settings.normalizer = target.sdr ? kNormalizedWhiteNits : target.peakNits;
    const double curvePeak = 1.0 + parameters.curvePeakPercent * kPercent;
    settings.toneScale = InitializeToneScale(kCurvePeakRatio * settings.normalizer * curvePeak);
    ResolveCurve(parameters, settings);
    settings.chromaticBoost = std::max(parameters.chromaticBoostPercent * kPercent, 0.0);
    settings.rotation = parameters.highlightHueRotationPercent * kPercent;
    settings.rollOff = std::max(parameters.highlightRollOffPercent * kPercent, 0.0);
    settings.threshold = std::max(parameters.desaturationThresholdPercent * kPercent, 0.0);
    settings.knee = std::max(parameters.gamutKneePercent * kPercent, 0.0);
    settings.steepness = std::max(parameters.gamutSteepnessPercent * kPercent, 1e-6);
    settings.preserveColor = parameters.preserveColor;
    ResolveLook(parameters, settings);
    return settings;
}

// The white point: its chromaticity ratios from the input matrix's rows and its CIE x
// and z, in float as upstream keeps them.
struct White
{
    double x{};
    double z{};
    double cieX{};
    double cieZ{};
};

[[nodiscard]] White ComputeWhite() noexcept
{
    const double wy = kWorkingToXyz[1][0] + kWorkingToXyz[1][1] + kWorkingToXyz[1][2];
    const auto x = static_cast<float>((kWorkingToXyz[0][0] + kWorkingToXyz[0][1] + kWorkingToXyz[0][2]) / wy);
    const auto z = static_cast<float>((kWorkingToXyz[2][0] + kWorkingToXyz[2][1] + kWorkingToXyz[2][2]) / wy);
    const float sum = x + 1.0F + z;
    return {x, z, x / sum, z / sum};
}

using SpectralTable = std::array<float, 360>;
using Chromaticity = std::array<float, 2>;

// One CIE xy point's distance from white, kept if it is the largest in its whole degree.
void AddBoundaryPoint(SpectralTable& boundary, const White& white, const Chromaticity& point) noexcept
{
    const auto [x, y] = point;
    const float dx = x - static_cast<float>(white.cieX);
    const float dz = 1.0F - x - y - static_cast<float>(white.cieZ);
    const float distance = std::sqrt(dx * dx + dz * dz);
    float angle = std::atan2(dz, dx) * (180.0F / std::numbers::pi_v<float>);
    if (angle < 0.0F) angle += 360.0F;
    auto& bin = boundary[static_cast<std::size_t>(std::clamp(static_cast<int>(angle), 0, 359))];
    bin = std::max(bin, distance);
}

// The purple line between the locus's ends, 32 points along it in XYZ ratios.
void AddPurpleLine(SpectralTable& boundary, const White& white) noexcept
{
    const auto& red = kSpectralLocus.back();
    const auto& blue = kSpectralLocus.front();
    const float redX = red[0] / red[1];
    const float redZ = (1.0F - red[0] - red[1]) / red[1];
    const float blueX = blue[0] / blue[1];
    const float blueZ = (1.0F - blue[0] - blue[1]) / blue[1];
    constexpr int segments = 32;
    for (int index = 1; index <= segments; ++index)
    {
        const float t = static_cast<float>(index) / static_cast<float>(segments + 1);
        const float x = redX + t * (blueX - redX);
        const float z = redZ + t * (blueZ - redZ);
        const float sum = x + 1.0F + z;
        AddBoundaryPoint(boundary, white, {x / sum, 1.0F / sum});
    }
}

// Each empty degree takes the last filled one before it, walking one way.
template <typename Iterator>
void FillForward(Iterator first, Iterator last) noexcept
{
    float previous = 0.0F;
    for (; first != last; ++first)
    {
        if (*first > 0.0F) previous = *first;
        else if (previous > 0.0F) *first = previous;
    }
}

// Gaps filled forward and backward, and any still empty at the smallest distance, or 1.
void FillBoundaryGaps(SpectralTable& boundary) noexcept
{
    FillForward(boundary.begin(), boundary.end());
    FillForward(boundary.rbegin(), boundary.rend());
    float minimum = 1e6F;
    for (const float value : boundary)
        if (value > 0.0F) minimum = std::min(minimum, value);
    if (minimum > 1e5F) minimum = 1.0F;
    std::ranges::replace_if(boundary, [](float value) { return value <= 0.0F; }, minimum);
}

// st_compute_spectral_boundary, in float: the largest CIE xz distance from white of the
// locus and of the purple line per whole degree, then gaps filled forward and backward.
[[nodiscard]] SpectralTable ComputeSpectralBoundary(const White& white) noexcept
{
    SpectralTable boundary{};
    for (const auto& point : kSpectralLocus) AddBoundaryPoint(boundary, white, point);
    AddPurpleLine(boundary, white);
    FillBoundaryGaps(boundary);
    return boundary;
}

// A per-degree table read linearly, wrapping at 360.
[[nodiscard]] double ReadDegrees(const std::array<float, 360>& table, double degrees) noexcept
{
    const auto bin = static_cast<std::size_t>(std::clamp(static_cast<int>(degrees), 0, 359));
    const std::size_t next = (bin + 1U) % 360U;
    return table[bin] + (degrees - static_cast<double>(bin)) * (table[next] - table[bin]);
}

// CIE xz offsets from white.
struct Offset
{
    double x{};
    double z{};
};

[[nodiscard]] double AngleDegrees(const Offset& offset) noexcept
{
    double angle = std::atan2(offset.z, offset.x) * kDegrees;
    if (angle < 0.0) angle += 360.0;
    if (angle >= 360.0) angle -= 360.0;
    return angle;
}

// st_chroma_norm: the AP1 cusp's M by hue as a trigonometric polynomial.
[[nodiscard]] double ChromaNorm(double degrees) noexcept
{
    const double a = std::cos(degrees / kDegrees);
    const double b = std::sin(degrees / kDegrees);
    const double a2 = a * a - b * b;
    const double b2 = 2.0 * a * b;
    const double a3 = 4.0 * a * a * a - 3.0 * a;
    const double b3 = 3.0 * b - 4.0 * b * b * b;
    return 11.34072 * a + 16.46899 * a2 + 7.88380 * a3 + 14.66441 * b - 6.37224 * b2 + 9.19364 * b3 + 77.12896;
}

// A desaturation's strength and the level it starts above.
struct Desaturation
{
    double strength{};
    double threshold{};
};

// st_desat_weight.
[[nodiscard]] double DesaturationWeight(double level, const Desaturation& desaturation) noexcept
{
    const auto [strength, threshold] = desaturation;
    const bool above = strength > 0.0 && level > threshold;
    if (!above || !std::isfinite(level)) return 0.0;
    const double x = std::min(std::max(level - threshold, 0.0) / level * strength, 1.0);
    return x * x;
}

// Whether a mapped XYZ has chroma to carry: a positive Y and a positive sum, so its
// chromaticity ratios are defined.
[[nodiscard]] bool HasChroma(const Vec3& xyz) noexcept
{
    const double sum = xyz[0] + xyz[1] + xyz[2];
    return xyz[1] > 0.0 && sum > 0.0;
}

// The share of the way to the anchor that brings one channel into [0, 1].
[[nodiscard]] double ExcessShare(double channel, double anchor) noexcept
{
    if (channel < 0.0)
    {
        const double denominator = anchor - channel;
        return denominator > 1e-6 ? -channel / denominator : 1.0;
    }
    if (!(channel > 1.0)) return 0.0;
    const double denominator = channel - anchor;
    return denominator > 1e-6 ? (channel - 1.0) / denominator : 1.0;
}

// The hue of display RGB in degrees, by its largest channel; 0 without chroma.
[[nodiscard]] double HueDegrees(const Vec3& rgb) noexcept
{
    const double maximum = MaximumOf(rgb);
    const double span = maximum - MinimumOf(rgb);
    if (!(span > 0.0)) return 0.0;
    double hue = 60.0 * ((rgb[0] - rgb[1]) / span + 4.0);
    if (maximum == rgb[0]) hue = 60.0 * std::fmod((rgb[1] - rgb[2]) / span, 6.0);
    else if (maximum == rgb[1]) hue = 60.0 * ((rgb[2] - rgb[0]) / span + 2.0);
    return hue < 0.0 ? hue + 360.0 : hue;
}

// Chromatic boost's weight by scene exposure: full below gray, a Gaussian above.
[[nodiscard]] double MidtoneWeight(double sceneY) noexcept
{
    constexpr double sigma = 1.85;
    const double stops = std::log2(std::max(sceneY / 0.18, 1e-10));
    return stops <= 0.0 ? 1.0 : 1.328 * std::exp(-(stops * stops) / (2.0 * sigma * sigma)) - 0.328;
}

[[nodiscard]] std::array<float, 4> Lane(const std::array<double, 4>& values) noexcept
{
    return {static_cast<float>(values[0]), static_cast<float>(values[1]), static_cast<float>(values[2]),
        static_cast<float>(values[3])};
}

[[nodiscard]] bool IsValidPeak(double displayPeakNits) noexcept
{
    return displayPeakNits >= kMinimumDisplayPeakNits && displayPeakNits <= kMaximumDisplayPeakNits;
}

}  // namespace

class DcfTransform
{
public:
    void Prepare(const DcfParameters& parameters, const DisplayTarget& target) noexcept
    {
        settings_ = Resolve(parameters, target);
        white_ = ComputeWhite();
        boundary_ = ComputeSpectralBoundary(white_);
    }

    [[nodiscard]] LinearRgb Evaluate(LinearRgb sceneLinear) const noexcept
    {
        const Vec3 rgb = Look(Pipeline(Working(sceneLinear)));
        // SDR's white is 100 nits and HDR's the display peak.
        const double scale = settings_.normalizer;
        Vec3 nits{rgb[0] * scale, rgb[1] * scale, rgb[2] * scale};
        if (!settings_.sdr)
            for (auto& channel : nits) channel = std::clamp(channel, 0.0, scale);
        return {nits[0], nits[1], nits[2]};
    }

    [[nodiscard]] DcfShaderConstants Constants() const noexcept
    {
        DcfShaderConstants constants;
        const auto& [s2, m2, g, t1] = settings_.toneScale;
        constants.toneScale = Lane({s2, m2, g, t1});
        constants.output = Lane({kNormalizedWhiteNits / settings_.normalizer,
            settings_.sdr ? 1.0 : settings_.normalizer, settings_.monochrome ? 1.0 : 0.0,
            settings_.preserveColor ? 1.0 : 0.0});
        constants.curve = Lane({settings_.contrast, settings_.pivot, settings_.toePower, settings_.shoulderPower});
        constants.grade =
            Lane({settings_.gammaPower, settings_.vibrance, settings_.chromaticBoost, settings_.rotation});
        constants.rollOff = Lane({settings_.rollOff, settings_.threshold, settings_.knee, settings_.steepness});
        for (std::size_t row = 0; row < constants.look.size(); ++row)
        {
            const auto& values = settings_.lookMatrix[row];
            constants.look[row] = Lane({values[0], values[1], values[2], 0.0});
        }
        // The first row's w: 1 while a look applies, which also clamps at 0.
        constants.look[0][3] = settings_.look ? 1.0F : 0.0F;
        return constants;
    }

private:
    // The scene's working values at FO4Isotope's input gain, after process()'s safety net.
    [[nodiscard]] Vec3 Working(LinearRgb sceneLinear) const noexcept
    {
        Vec3 scene{sceneLinear.red, sceneLinear.green, sceneLinear.blue};
        for (auto& channel : scene) channel = channel > 0.0 ? std::min(channel, kMaximumSceneValue) * kInputGain : 0.0;
        return PreRollOff(Multiply(kBt709ToBt2020, scene));
    }

    // process()'s safety net: a roll-off toward the brightest channel above the threshold.
    [[nodiscard]] Vec3 PreRollOff(Vec3 rgb) const noexcept
    {
        const double brightest = MaximumOf(rgb);
        const double weight = DesaturationWeight(brightest, RollOff());
        if (!(weight > 0.0)) return rgb;
        const double t = std::min(weight, 1.0);
        const double blend = (t * t) / (t * t + (1.0 - t) * (1.0 - t) + 1e-6);
        for (auto& channel : rgb) channel = channel * (1.0 - blend) + brightest * blend;
        return rgb;
    }

    // dt_st_compute_y_tm: the tone scale on Y, encoded by 1/2.4 and clamped at 1, then
    // the S-curve about the pivot with its toe and shoulder powers.
    [[nodiscard]] double MapLuminance(double y) const noexcept
    {
        const auto& [s2, m2, g, t1] = settings_.toneScale;
        double mapped = 0.0;
        if (y > 0.0)
        {
            const double f = m2 * std::pow(y / (y + s2), g);
            mapped = (f * f) / (f + t1) * kNormalizedWhiteNits / settings_.normalizer;
        }
        mapped = std::min(std::pow(std::max(mapped, 0.0), 1.0 / 2.4), 1.0);
        const double c = settings_.contrast;
        if (settings_.identityCurve) return mapped;
        const double p = settings_.pivot;
        if (mapped <= p)
        {
            const double t = p > 0.0 ? mapped / p : 0.0;
            const double exponent = c * (settings_.toePower + (1.0 - settings_.toePower) * t);
            return p * std::pow(std::max(mapped / p, 0.0), exponent);
        }
        const double rest = 1.0 - p;
        const double t = rest > 0.0 ? (1.0 - mapped) / rest : 0.0;
        const double exponent = c * (settings_.shoulderPower + (1.0 - settings_.shoulderPower) * t);
        return 1.0 - rest * std::pow(std::max((1.0 - mapped) / rest, 0.0), exponent);
    }

    // Highlight Roll-off's desaturation.
    [[nodiscard]] Desaturation RollOff() const noexcept
    {
        return {settings_.rollOff, settings_.threshold};
    }

    [[nodiscard]] Offset ToOffset(const Vec3& xyz) const noexcept
    {
        const double sum = xyz[0] + xyz[1] + xyz[2];
        return {xyz[0] / sum - white_.cieX, xyz[2] / sum - white_.cieZ};
    }

    // Offsets from white back to X and Z at the mapped Y; false where y would not be positive.
    [[nodiscard]] bool FromOffset(const Offset& offset, Vec3& xyz) const noexcept
    {
        const double x = white_.cieX + offset.x;
        const double z = white_.cieZ + offset.z;
        const double rest = 1.0 - x - z;
        if (!(rest > 0.0)) return false;
        xyz[0] = x * xyz[1] / rest;
        xyz[2] = z * xyz[1] / rest;
        return true;
    }

    // st_hl_hue_rotate_xz: a turn about white faded in over mapped Y 0.55-0.95, capped at
    // the CIE triangle's y = 0 edge.
    void RotateHighlights(Vec3& xyz) const noexcept
    {
        constexpr double maximumAngle = 0.4;
        constexpr double low = 0.55;
        constexpr double high = 0.95;
        const bool turns = settings_.rotation != 0.0 && HasChroma(xyz);
        if (!turns) return;
        const double y = xyz[1];
        const auto [dx, dz] = ToOffset(xyz);
        const double chroma = std::sqrt(dx * dx + dz * dz);
        if (!(chroma > 1e-6)) return;
        const double t = std::clamp((y - low) / (high - low), 0.0, 1.0);
        const double weight = t * t * (3.0 - 2.0 * t);
        if (weight <= 0.0) return;
        const double angle = settings_.rotation * maximumAngle * weight;
        Offset rotated{dx * std::cos(angle) - dz * std::sin(angle), dx * std::sin(angle) + dz * std::cos(angle)};
        const double direction = (rotated.x + rotated.z) / chroma;
        if (direction > 0.0)
        {
            const double limit = 0.999 * (1.0 - white_.cieX - white_.cieZ) / direction;
            if (chroma > limit) rotated = {rotated.x * limit / chroma, rotated.z * limit / chroma};
        }
        (void)FromOffset(rotated, xyz);
    }

    // st_spectral_gamut: a knee at 92% of the spectral locus's radius, then the user knee
    // shaped by hue.
    void CompressGamut(Vec3& xyz) const noexcept
    {
        if (!HasChroma(xyz)) return;
        Offset offset = ToOffset(xyz);
        double squared = offset.x * offset.x + offset.z * offset.z;
        const double limit = ReadDegrees(boundary_, AngleDegrees(offset));
        const double target = limit * 0.92;
        if (limit > 0.0 && squared > target * target)
        {
            const double chroma = std::sqrt(squared);
            const double excess = chroma - target;
            const double scale = (chroma - excess / (excess + std::max(target * 0.05, 0.001)) * excess) / chroma;
            const Offset compressed{scale * offset.x, scale * offset.z};
            if (FromOffset(compressed, xyz))
            {
                offset = compressed;
                squared = offset.x * offset.x + offset.z * offset.z;
            }
        }
        const double degrees = AngleDegrees(offset);
        const double shape = ReadDegrees(kGamutReach, degrees) / std::max(ChromaNorm(degrees), 1e-6);
        const double knee = settings_.knee * std::sqrt(std::max(shape / kGamutShapeReference, 0.0));
        if (!(squared > knee * knee)) return;
        const double chroma = std::sqrt(squared);
        const double excess = chroma - knee;
        const double scale = (chroma - excess / (excess + settings_.steepness) * excess) / chroma;
        (void)FromOffset({scale * offset.x, scale * offset.z}, xyz);
    }

    // The monochrome look: the grey level, faded to white like the colors.
    [[nodiscard]] Vec3 Monochrome(const Vec3& xyz, double exposed) const noexcept
    {
        const double mapped = xyz[1];
        const double offset = kMonochromeFilterGain * (xyz[0] - white_.x * mapped + xyz[2] - white_.z * mapped);
        double grey = std::max(mapped + offset, 0.0);
        if (!std::isfinite(grey)) grey = 0.0;
        const double blend = std::min(DesaturationWeight(exposed, RollOff()), 1.0);
        grey = grey * (1.0 - blend) + blend;
        return {grey, grey, grey};
    }

    // Step 8: the blend toward white above the threshold, more for saturated colors.
    [[nodiscard]] Vec3 RollOffHighlights(Vec3 rgb, double exposed) const noexcept
    {
        const double weight = DesaturationWeight(exposed, RollOff());
        if (!(weight > 0.0)) return rgb;
        const double maximum = MaximumOf(rgb);
        const double saturation = maximum > 0.0 ? (maximum - MinimumOf(rgb)) / maximum : 0.0;
        const double squared = saturation * saturation;
        const double smooth = squared / (squared + (1.0 - saturation) * (1.0 - saturation) + 1e-6);
        const double vibrance = settings_.rollOff * smooth * 0.35;
        const double blend =
            std::min(weight + DesaturationWeight(exposed, {1.0, settings_.threshold}) * vibrance, 1.0);
        for (auto& channel : rgb) channel = channel * (1.0 - blend) + blend;
        return rgb;
    }

    // The output target's luma weights: BT.709 for the SDR sRGB target.
    [[nodiscard]] const Vec3& Luminance() const noexcept
    {
        return settings_.sdr ? kRec709Luminance : kRec2020Luminance;
    }

    // Vibrance: saturation about luma, sparing saturated colors when it rises.
    [[nodiscard]] Vec3 Vibrance(Vec3 rgb) const noexcept
    {
        if (settings_.vibrance == 1.0) return rgb;
        const double luma = Dot(rgb, Luminance());
        const double maximum = MaximumOf(rgb);
        const double minimum = MinimumOf(rgb);
        const double level = std::max(maximum, std::max(std::abs(minimum), std::abs(luma)));
        const double saturation = level > 0.0 ? (maximum - minimum) / level : 0.0;
        const double spare = 1.0 - std::min(saturation, 1.0);
        const double gain =
            settings_.vibrance > 1.0 ? 1.0 + (settings_.vibrance - 1.0) * spare * spare : settings_.vibrance;
        for (auto& channel : rgb) channel = luma + gain * (channel - luma);
        return rgb;
    }

    // Chromatic boost: mid-tone chroma by scene exposure, a little more for blues than
    // for yellows.
    [[nodiscard]] Vec3 BoostChroma(Vec3 rgb, double sceneY) const noexcept
    {
        if (!(settings_.chromaticBoost > 0.0)) return rgb;
        const double luma = Dot(rgb, Luminance());
        const double maximum = MaximumOf(rgb);
        const double minimum = MinimumOf(rgb);
        const double level = std::max(maximum, std::max(std::abs(minimum), std::abs(luma)));
        const double spare = 1.0 - std::min(level > 0.0 ? (maximum - minimum) / level : 0.0, 1.0);
        const double hueWeight = 1.0 + 0.1 * std::cos((HueDegrees(rgb) - 60.0) / kDegrees);
        const double gain = 1.0 + settings_.chromaticBoost * MidtoneWeight(sceneY) * spare * spare * hueWeight;
        for (auto& channel : rgb) channel = luma + gain * (channel - luma);
        return rgb;
    }

    // st_gamut_compress: toward the pixel's own luma until every channel fits [0, 1].
    [[nodiscard]] Vec3 CompressToRange(Vec3 rgb) const noexcept
    {
        const double luma = Dot(rgb, Luminance());
        const double anchor = luma > 1e-4 ? luma : 1.0;
        double t = 0.0;
        for (const double channel : rgb) t = std::max(t, ExcessShare(channel, anchor));
        if (t <= 0.0) return rgb;
        const double blend = std::min(t, 1.0);
        for (auto& channel : rgb) channel = (1.0 - blend) * channel + blend * anchor;
        return rgb;
    }

    // st_output_gamut_protect for the sRGB target: negative sRGB channels clipped.
    [[nodiscard]] Vec3 ProtectOutput(const Vec3& rgb) const noexcept
    {
        if (!settings_.sdr) return rgb;
        Vec3 srgb = Multiply(kWorkingToSrgb, rgb);
        for (auto& channel : srgb) channel = std::max(channel, 0.0);
        return Multiply(kSrgbToWorking, srgb);
    }

    // The final step: upstream's st_gamut_compress and st_output_gamut_protect, or with
    // Preserve Color FO4Isotope's Ottosson projection toward the cusp, into the sRGB target in
    // SDR and into BT.2020 at the peak in HDR.
    [[nodiscard]] Vec3 Fit(const Vec3& rgb) const noexcept
    {
        if (!settings_.preserveColor) return ProtectOutput(CompressToRange(rgb));
        if (!settings_.sdr) return oklab::ProjectToCusp(rgb, oklab::Gamut::bt2020);
        return Multiply(kSrgbToWorking, oklab::ProjectToCusp(Multiply(kWorkingToSrgb, rgb), oklab::Gamut::bt709));
    }

    // dt_st_pipeline_eval up to its gamut compression; the monochrome look's grey replaces
    // the color path.
    [[nodiscard]] Vec3 Picture(const Vec3& rgb) const noexcept
    {
        const Vec3 xyz = Multiply(kWorkingToXyz, rgb);
        if (!(xyz[1] > 1e-10) || !std::isfinite(xyz[1])) return {};
        double mapped = MapLuminance(xyz[1]);
        if (settings_.gamma != 0.0) mapped = std::pow(std::clamp(mapped, 0.0, 1.0), settings_.gammaPower);
        Vec3 mappedXyz{std::clamp(xyz[0] / xyz[1], -100.0, 100.0) * mapped, mapped,
            std::clamp(xyz[2] / xyz[1], -100.0, 100.0) * mapped};
        if (!settings_.monochrome) RotateHighlights(mappedXyz);
        CompressGamut(mappedXyz);
        if (settings_.monochrome) return Monochrome(mappedXyz, xyz[1]);
        const Vec3 display = Multiply(kXyzToWorking, mappedXyz);
        return BoostChroma(Vibrance(RollOffHighlights(display, xyz[1])), xyz[1]);
    }

    // dt_st_pipeline_eval with the final step.
    [[nodiscard]] Vec3 Pipeline(const Vec3& rgb) const noexcept
    {
        if (settings_.monochrome) return Picture(rgb);
        Vec3 display = Fit(Picture(rgb));
        for (auto& channel : display) channel = std::isfinite(channel) ? std::max(channel, 0.0) : 0.0;
        return display;
    }

    // process()'s color look after the pipeline, clamped at 0.
    [[nodiscard]] Vec3 Look(const Vec3& rgb) const noexcept
    {
        if (!settings_.look) return rgb;
        Vec3 looked = Multiply(settings_.lookMatrix, rgb);
        for (auto& channel : looked) channel = std::max(channel, 0.0);
        return looked;
    }

    Settings settings_;
    White white_;
    SpectralTable boundary_{};
};

void DcfTransformDeleter::operator()(const DcfTransform* transform) const noexcept
{
    delete transform;
}

DcfTransformHandle CreateDcfTransform(double displayPeakNits, const ToneMapperParameters& parameters) noexcept
{
    if (!IsValidPeak(displayPeakNits) || !ValidateToneMapperParameters(ProductionToneMapperAlgorithm::dcf, parameters))
        return {};
    std::unique_ptr<DcfTransform> transform(new (std::nothrow) DcfTransform());
    if (transform == nullptr) return {};
    transform->Prepare(parameters.dcf, {.sdr = false, .peakNits = displayPeakNits});
    return DcfTransformHandle(transform.release());
}

DcfTransformHandle CreateSdrDcfTransform(const ToneMapperParameters& parameters) noexcept
{
    if (!ValidateSdrToneMapperParameters(ProductionToneMapperAlgorithm::dcf, parameters)) return {};
    std::unique_ptr<DcfTransform> transform(new (std::nothrow) DcfTransform());
    if (transform == nullptr) return {};
    transform->Prepare(parameters.dcf, {.sdr = true});
    return DcfTransformHandle(transform.release());
}

LinearRgb EvaluateDcfNits(const DcfTransform& transform, LinearRgb sceneLinear) noexcept
{
    return transform.Evaluate(sceneLinear);
}

std::optional<DcfShaderConstants> ComputeDcfShaderConstants(
    double displayPeakNits, const ToneMapperParameters& parameters) noexcept
{
    const auto transform = CreateDcfTransform(displayPeakNits, parameters);
    if (!transform) return std::nullopt;
    return transform->Constants();
}

std::optional<DcfShaderConstants> ComputeSdrDcfShaderConstants(const ToneMapperParameters& parameters) noexcept
{
    const auto transform = CreateSdrDcfTransform(parameters);
    if (!transform) return std::nullopt;
    return transform->Constants();
}

}  // namespace fo4hdr
